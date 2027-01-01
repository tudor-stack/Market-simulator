// engine-bench: how many commands per second the matching engine sustains, and
// how long each command takes, under several order mixes.
//
// What makes the numbers trustworthy
//   - The command stream is generated before anything is timed, against a live
//     copy of the book, so cancels aim at orders that really rest. Random
//     numbers and allocation never sit inside a timed loop.
//   - Each run starts with a fresh Engine and executes a warm-up prefix that is
//     not timed: it fills the book to its working size and warms caches, the
//     allocator, the branch predictor and the CPU clock.
//   - The first full run of every workload is a rehearsal and is thrown away.
//     The rest are timed and reported as median, min and max, so noise shows.
//   - Throughput is one timed loop (two clock reads in total). Latency is a
//     separate pass that reads the clock around every command; it never
//     shares a run with the throughput numbers, since reading the clock
//     costs time. The clock's own cost is subtracted from each sample.
//   - The thread is pinned to one core and the process gets high priority.
//   - Results are accumulated into counters that are printed, so the compiler
//     cannot drop the work.
//
// Run a Release build: a Debug build is 10-50x slower and says nothing.
//
//   engine-bench [--commands N] [--warmup W] [--reps R] [--seed S] [--only NAME]

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "si/bench/latency_histogram.hpp"
#include "si/bench/tsc_clock.hpp"
#include "si/engine/engine_imp.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

using si::bench::LatencyHistogram;
using si::bench::TscClock;
using si::engine::Command;
using si::engine::CommandType;
using si::engine::Engine;
using si::engine::Events;
using si::engine::OrderId;
using si::engine::Price;
using si::engine::Quantity;
using si::engine::Side;

namespace {

// ---------------------------------------------------------------------------
// Workloads
// ---------------------------------------------------------------------------

// Every price is measured from a fixed mid, so the book keeps refilling around
// it instead of drifting: resting orders sit 1..passive_depth ticks behind the
// mid (bids below, asks above), and aggressive orders reach 1..cross_reach ticks
// past it, into the other side.
struct Workload {
    const char* name;
    const char* what;
    int limit;  // percent of commands; the four sum to 100
    int ioc;
    int market;
    int cancel;
    int limit_cross_pct;      // percent of limit orders priced to cross
    Price passive_depth;      // ticks
    Price cross_reach;        // ticks
    std::size_t min_resting;  // below this many resting orders the next command is a passive add
    Quantity passive_qty;     // max lots of a resting order
    Quantity aggressor_qty;   // max lots of an IOC, market or crossing limit
};

constexpr Price kMid = 10'000;

const std::vector<Workload> kWorkloads = {
    {"resting-heavy",
     "90% limits that almost never trade; the book only grows",
     90,
     0,
     0,
     10,
     2,
     200,
     5,
     0,
     100,
     20},
    {"quote-churn",
     "market-maker-like: half adds, half cancels, few trades",
     50,
     0,
     0,
     50,
     5,
     50,
     5,
     20'000,
     100,
     20},
    {"balanced",
     "55% limit, 15% IOC, 10% market, 20% cancel",
     55,
     15,
     10,
     20,
     20,
     100,
     20,
     20'000,
     100,
     50},
    {"aggressor-heavy",
     "70% of commands take liquidity: IOC, market, crossing limits",
     20,
     35,
     35,
     10,
     30,
     100,
     30,
     50'000,
     100,
     50},
    {"stale-keys",
     "many cancels leave dead heap keys that market orders must skip",
     35,
     0,
     20,
     45,
     5,
     100,
     10,
     20'000,
     100,
     100},
};

template <class T>
T pick(std::mt19937_64& rng, T lo, T hi) {
    return std::uniform_int_distribution<T>(lo, hi)(rng);
}

// Builds the stream against a live book so that cancels target real orders
// (some still go stale: the order may have been filled by then, as in life).
std::vector<Command> generate(const Workload& w, std::size_t n, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    Engine book;
    Events out;
    std::vector<OrderId> live;  // ids that rested when submitted
    std::vector<Command> cmds;
    cmds.reserve(n);
    OrderId next_id = 1;

    auto random_side = [&] { return pick(rng, 0, 1) == 0 ? Side::Buy : Side::Sell; };
    auto passive_limit = [&] {
        Command c;
        c.type = CommandType::Limit;
        c.id = next_id++;
        c.side = random_side();
        const Price off = pick<Price>(rng, 1, w.passive_depth);
        c.price = c.side == Side::Buy ? kMid - off : kMid + off;
        c.qty = pick<Quantity>(rng, 1, w.passive_qty);
        return c;
    };
    auto aggressive = [&](CommandType type) {
        Command c;
        c.type = type;
        c.id = next_id++;
        c.side = random_side();
        const Price reach = pick<Price>(rng, 1, w.cross_reach);
        c.price =
            type == CommandType::Market ? 0 : (c.side == Side::Buy ? kMid + reach : kMid - reach);
        c.qty = pick<Quantity>(rng, 1, w.aggressor_qty);
        return c;
    };

    for (std::size_t i = 0; i < n; ++i) {
        const int roll = pick(rng, 0, 99);
        Command c;
        if (book.resting_orders() < w.min_resting) {
            c = passive_limit();
        } else if (roll < w.limit) {
            c = pick(rng, 0, 99) < w.limit_cross_pct ? aggressive(CommandType::Limit)
                                                     : passive_limit();
        } else if (roll < w.limit + w.ioc) {
            c = aggressive(CommandType::Ioc);
        } else if (roll < w.limit + w.ioc + w.market) {
            c = aggressive(CommandType::Market);
        } else if (live.empty()) {
            c = passive_limit();
        } else {
            const std::size_t idx = pick<std::size_t>(rng, 0, live.size() - 1);
            c = {CommandType::Cancel, live[idx], Side::Buy, 0, 0};
            live[idx] = live.back();
            live.pop_back();
        }

        out.clear();
        book.execute(c, out);
        if (c.type == CommandType::Limit && book.contains(c.id)) {
            live.push_back(c.id);
        }
        cmds.push_back(c);
    }
    return cmds;
}

// ---------------------------------------------------------------------------
// Measurement
// ---------------------------------------------------------------------------

volatile std::uint64_t g_sink = 0;  // keeps results observable, see the header comment

struct Throughput {
    double seconds = 0;
    std::uint64_t commands = 0;
    std::uint64_t fills = 0;
    std::uint64_t prints = 0;
    std::size_t resting_at_end = 0;

    [[nodiscard]] double per_second() const { return static_cast<double>(commands) / seconds; }
};

// One run: fresh engine, `warmup` untimed commands, then the rest timed as a
// single loop.
Throughput run_throughput(const TscClock& clock,
                          const std::vector<Command>& cmds,
                          std::size_t warmup) {
    Engine engine;
    Events out;
    std::size_t i = 0;
    for (; i < warmup; ++i) {
        out.clear();
        engine.execute(cmds[i], out);
    }

    std::uint64_t fills = 0;
    std::uint64_t prints = 0;
    const std::uint64_t start = TscClock::now();
    for (; i < cmds.size(); ++i) {
        out.clear();
        engine.execute(cmds[i], out);
        fills += out.fills.size();
        prints += out.prints.size();
    }
    const std::uint64_t end = TscClock::now();

    Throughput t;
    t.commands = cmds.size() - warmup;
    t.seconds = static_cast<double>(clock.elapsed_ns(start, end)) * 1e-9;
    t.fills = fills;
    t.prints = prints;
    t.resting_at_end = engine.resting_orders();
    g_sink = g_sink + fills + prints + t.resting_at_end;
    return t;
}

struct Latencies {
    LatencyHistogram all;
    LatencyHistogram rest;    // limit order that only rested
    LatencyHistogram cross;   // any command that traded
    LatencyHistogram cancel;  // cancel (hit or miss)
    LatencyHistogram noop;    // IOC/market/rejected that neither traded nor rested
};

// One run with the clock around every command. Classifying a command happens
// after its timer has stopped.
Latencies run_latency(const TscClock& clock, const std::vector<Command>& cmds, std::size_t warmup) {
    Engine engine;
    Events out;
    Latencies lat;
    std::size_t i = 0;
    for (; i < warmup; ++i) {
        out.clear();
        engine.execute(cmds[i], out);
    }

    for (; i < cmds.size(); ++i) {
        out.clear();
        const std::uint64_t start = TscClock::now();
        engine.execute(cmds[i], out);
        const std::uint64_t end = TscClock::now();

        const std::uint64_t ns = clock.elapsed_ns(start, end);
        lat.all.record(ns);
        if (cmds[i].type == CommandType::Cancel) {
            lat.cancel.record(ns);
        } else if (!out.prints.empty()) {
            lat.cross.record(ns);
        } else if (cmds[i].type == CommandType::Limit && out.fills.empty()) {
            lat.rest.record(ns);
        } else {
            lat.noop.record(ns);
        }
    }
    g_sink = g_sink + lat.all.count();
    return lat;
}

// ---------------------------------------------------------------------------
// Environment
// ---------------------------------------------------------------------------

const char* stabilize_process() {
#if defined(_WIN32)
    const DWORD cpu = GetCurrentProcessorNumber();
    const bool pinned =
        cpu < 64 && SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << cpu) != 0;
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    return pinned ? "pinned to one core, high priority" : "high priority (could not pin)";
#elif defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    const int cpu = sched_getcpu();
    if (cpu >= 0) {
        CPU_SET(cpu, &set);
        if (sched_setaffinity(0, sizeof(set), &set) == 0) {
            return "pinned to one core";
        }
    }
    return "not pinned";
#else
    return "not pinned";
#endif
}

// ---------------------------------------------------------------------------
// Reporting
// ---------------------------------------------------------------------------

struct Result {
    const Workload* workload;
    double median_cps = 0;
    double min_cps = 0;
    double max_cps = 0;
    double prints_per_cmd = 0;
    std::size_t resting_at_end = 0;
    std::uint64_t p50 = 0;
    std::uint64_t p99 = 0;
};

void print_latency_row(const char* label, const LatencyHistogram& h, std::uint64_t total) {
    if (h.count() == 0) {
        std::printf("    %-14s %6s\n", label, "-");
        return;
    }
    std::printf("    %-14s %5.1f%%  p50 %6llu  p99 %7llu  p99.9 %8llu  max %9llu  (ns)\n",
                label,
                100.0 * static_cast<double>(h.count()) / static_cast<double>(total),
                static_cast<unsigned long long>(h.percentile(0.50)),
                static_cast<unsigned long long>(h.percentile(0.99)),
                static_cast<unsigned long long>(h.percentile(0.999)),
                static_cast<unsigned long long>(h.max()));
}

Result bench_workload(const TscClock& clock,
                      const Workload& w,
                      std::size_t timed,
                      std::size_t warmup,
                      int reps,
                      std::uint64_t seed) {
    const std::vector<Command> cmds = generate(w, warmup + timed, seed);

    std::size_t counts[4] = {};  // limit, ioc, market, cancel over the timed part
    for (std::size_t i = warmup; i < cmds.size(); ++i) {
        ++counts[static_cast<int>(cmds[i].type)];
    }
    auto pct = [&](std::size_t n) {
        return 100.0 * static_cast<double>(n) / static_cast<double>(timed);
    };

    std::printf("\n%s: %s\n", w.name, w.what);
    std::printf("  stream (timed part): %.1f%% limit, %.1f%% ioc, %.1f%% market, %.1f%% cancel\n",
                pct(counts[0]),
                pct(counts[1]),
                pct(counts[2]),
                pct(counts[3]));

    // Rehearsal: one full run, discarded
    (void)run_throughput(clock, cmds, warmup);

    std::vector<Throughput> runs;
    for (int r = 0; r < reps; ++r) {
        runs.push_back(run_throughput(clock, cmds, warmup));
    }
    std::vector<double> cps;
    for (const Throughput& t : runs) {
        cps.push_back(t.per_second());
    }
    std::sort(cps.begin(), cps.end());

    Result res;
    res.workload = &w;
    res.median_cps = cps[cps.size() / 2];
    res.min_cps = cps.front();
    res.max_cps = cps.back();
    res.prints_per_cmd = static_cast<double>(runs.back().prints) / static_cast<double>(timed);
    res.resting_at_end = runs.back().resting_at_end;

    std::printf(
        "  throughput over %d runs: median %.2f M cmd/s   min %.2f   max %.2f   (spread %.1f%%)\n",
        reps,
        res.median_cps / 1e6,
        res.min_cps / 1e6,
        res.max_cps / 1e6,
        100.0 * (res.max_cps - res.min_cps) / res.median_cps);
    std::printf("  trades per command: %.3f   resting orders at end: %zu\n",
                res.prints_per_cmd,
                res.resting_at_end);

    (void)run_latency(clock, cmds, warmup);  // rehearsal for the timed-per-command loop too
    const Latencies lat = run_latency(clock, cmds, warmup);
    res.p50 = lat.all.percentile(0.50);
    res.p99 = lat.all.percentile(0.99);
    std::printf("  latency per command, by what the command did:\n");
    print_latency_row("all", lat.all, lat.all.count());
    print_latency_row("rested", lat.rest, lat.all.count());
    print_latency_row("traded", lat.cross, lat.all.count());
    print_latency_row("cancel", lat.cancel, lat.all.count());
    print_latency_row("no effect", lat.noop, lat.all.count());
    return res;
}

}  // namespace

int main(int argc, char** argv) {
    std::size_t timed = 1'000'000;
    std::size_t warmup = 300'000;
    int reps = 7;
    std::uint64_t seed = 42;
    std::string only;

    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string key = argv[i];
        const char* value = argv[i + 1];
        if (key == "--commands") {
            timed = std::strtoull(value, nullptr, 10);
        } else if (key == "--warmup") {
            warmup = std::strtoull(value, nullptr, 10);
        } else if (key == "--reps") {
            reps = std::atoi(value);
        } else if (key == "--seed") {
            seed = std::strtoull(value, nullptr, 10);
        } else if (key == "--only") {
            only = value;
        } else {
            std::fprintf(stderr, "unknown option %s\n", key.c_str());
            return 2;
        }
    }
    if (timed == 0 || reps < 1) {
        std::fprintf(stderr, "--commands and --reps must be positive\n");
        return 2;
    }

#ifndef NDEBUG
    std::printf(
        "WARNING: built without NDEBUG (Debug?). These numbers mean nothing; use Release.\n\n");
#endif

    const char* environment = stabilize_process();
    const TscClock clock;
    std::printf("engine-bench  |  %s  |  %s\n",
                TscClock::uses_tsc() ? "rdtscp clock" : "steady_clock",
                environment);
    std::printf("clock read cost: %.1f ns (subtracted from every latency sample)\n",
                clock.to_ns(clock.overhead_ticks()));
    std::printf(
        "per workload: %zu warm-up + %zu timed commands, 1 discarded rehearsal + %d timed runs, "
        "seed %llu\n",
        warmup,
        timed,
        reps,
        static_cast<unsigned long long>(seed));

    std::vector<Result> results;
    for (const Workload& w : kWorkloads) {
        if (!only.empty() && only != w.name) {
            continue;
        }
        results.push_back(bench_workload(clock, w, timed, warmup, reps, seed));
    }
    if (results.empty()) {
        std::fprintf(stderr, "no workload named '%s'\n", only.c_str());
        return 2;
    }

    std::printf("\nsummary (median of %d runs)\n", reps);
    std::printf("  %-16s %12s %10s %10s %10s %12s\n",
                "workload",
                "M cmd/s",
                "trades/cmd",
                "p50 ns",
                "p99 ns",
                "resting");
    for (const Result& r : results) {
        std::printf("  %-16s %12.2f %10.3f %10llu %10llu %12zu\n",
                    r.workload->name,
                    r.median_cps / 1e6,
                    r.prints_per_cmd,
                    static_cast<unsigned long long>(r.p50),
                    static_cast<unsigned long long>(r.p99),
                    r.resting_at_end);
    }
    std::printf("\n(checksum %llu)\n", static_cast<unsigned long long>(g_sink));
    return 0;
}
