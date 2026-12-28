// bench-replay: measures the book on a recorded order flow, without agents.
//
// Usage: bench-replay <tape> [--speed X] [--runs N]
//   --speed  how much faster than the simulation commands arrive (default 20)
//   --runs   measured replays, after one discarded warmup (default 5)
//
// Make a tape with flowgen. See replay.hpp for what is measured.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "si/bench/flow_tape.hpp"
#include "si/bench/replay.hpp"
#include "si/bench/tsc_clock.hpp"
#include "si/sim/agents/fake_book.hpp"

namespace {

using si::bench::CommandLatencies;
using si::bench::LatencyHistogram;
using si::bench::ReplayResult;

constexpr std::string_view kUsage = "usage: bench-replay <tape> [--speed X] [--runs N]\n";

struct Options {
    std::string tape;
    double speed = 20.0;
    int runs = 5;
};

double number(const std::string& name, const std::string& text, double min, double max) {
    std::size_t used = 0;
    double value = 0;
    try {
        value = std::stod(text, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (used == 0 || used != text.size() || std::isnan(value) || value < min || value > max) {
        throw std::invalid_argument(name + " must be a number between " +
                                    std::to_string(static_cast<int>(min)) + " and " +
                                    std::to_string(static_cast<int>(max)));
    }
    return value;
}

Options parse(const std::vector<std::string>& args) {
    Options options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--speed" || arg == "--runs") {
            if (i + 1 == args.size()) {
                throw std::invalid_argument(arg + " needs a value");
            }
            const std::string& value = args[++i];
            if (arg == "--speed") {
                options.speed = number(arg, value, 1, 1'000'000);
            } else {
                options.runs = static_cast<int>(number(arg, value, 1, 1'000));
            }
        } else if (options.tape.empty() && !arg.starts_with("--")) {
            options.tape = arg;
        } else {
            throw std::invalid_argument("unknown argument " + arg);
        }
    }
    if (options.tape.empty()) {
        throw std::invalid_argument("no tape given");
    }
    return options;
}

// How much time the machine itself takes away: a loop that only reads the
// clock should never see more than a few tens of ns between two reads. The
// rest is interrupts and other programs, and it ends up in the tail of the
// response times.
void print_stalls(const si::bench::TscClock& clock) {
    constexpr std::uint64_t kStallNs = 1'000;
    constexpr std::uint64_t kWindowNs = 500'000'000;
    std::uint64_t lost = 0;
    std::uint64_t longest = 0;
    const std::uint64_t start = si::bench::TscClock::now();
    std::uint64_t last = start;
    while (clock.elapsed_ns(start, last) < kWindowNs) {
        const std::uint64_t now = si::bench::TscClock::now();
        const std::uint64_t gap = clock.elapsed_ns(last, now);
        if (gap > kStallNs) {
            lost += gap;
            longest = std::max(longest, gap);
        }
        last = now;
    }
    std::cout << "machine idle loop loses " << std::setprecision(2)
              << 100.0 * static_cast<double>(lost) / static_cast<double>(kWindowNs)
              << "% of its time to stalls over 1 us, longest " << longest << " ns\n"
              << std::flush;
}

void print_row(std::string_view name, const LatencyHistogram& h) {
    if (h.count() == 0) {
        return;
    }
    const auto s = h.summary();
    std::cout << "  " << std::left << std::setw(18) << name << std::right;
    for (const std::uint64_t value : {s.count, s.p50, s.p90, s.p99, s.p999, s.max}) {
        std::cout << std::setw(11) << value;
    }
    std::cout << "\n";
}

void print_table(std::string_view title, const CommandLatencies& latencies) {
    std::cout << "\n" << std::left << std::setw(20) << title << std::right;
    for (const std::string_view column : {"count", "p50", "p90", "p99", "p99.9", "max"}) {
        std::cout << std::setw(11) << column;
    }
    std::cout << "\n";
    print_row("all", latencies.overall);
    print_row("limit, resting", latencies.limit_resting);
    print_row("limit, crossing", latencies.limit_crossing);
    print_row("cancel", latencies.cancel);
}

// "median (lowest - highest)" over the runs
template <class Get>
void print_spread(std::string_view name,
                  int decimals,
                  const std::vector<ReplayResult>& runs,
                  Get get) {
    std::vector<double> values;
    values.reserve(runs.size());
    for (const ReplayResult& run : runs) {
        values.push_back(get(run));
    }
    std::ranges::sort(values);
    std::cout << "  " << std::left << std::setw(26) << name << std::right
              << std::setprecision(decimals) << values[values.size() / 2] << "  (" << values.front()
              << " - " << values.back() << ")\n";
}

int run(const Options& options) {
    using Book = si::sim::FakeBook;

    const si::bench::FlowTape tape = si::bench::read_flow_tape(options.tape);
    if (tape.records.empty()) {
        throw std::runtime_error(options.tape + ": the tape has no commands");
    }
    const double tape_sec = static_cast<double>(tape.duration_ns()) / 1e9;
    std::cout << std::fixed << std::setprecision(1);
    std::cout << "tape    " << tape.records.size() << " commands over " << tape_sec << " s, seed "
              << tape.seed << ", config fnv64-" << std::hex << std::setfill('0') << std::setw(16)
              << tape.config_hash << std::dec << std::setfill(' ') << "\n"
              << "replay  " << options.speed << "x speed, " << options.runs
              << " runs after a warmup, book sim::FakeBook\n"
              << std::flush;

    // A longer calibration than the default: due times are up to minutes away
    const si::bench::TscClock clock(std::chrono::milliseconds(200));
    print_stalls(clock);
    const std::uint64_t expected =
        si::bench::replay<Book>(tape, clock, si::bench::kNoWaiting).checksum;

    std::vector<ReplayResult> runs;
    ReplayResult total;
    bool same_fills = true;
    for (int i = 0; i < options.runs; ++i) {
        runs.push_back(si::bench::replay<Book>(tape, clock, options.speed));
        total.service.merge(runs.back().service);
        total.response.merge(runs.back().response);
        same_fills = same_fills && runs.back().checksum == expected;
    }

    print_table("service time, ns", total.service);
    print_table("response time, ns", total.response);

    std::cout << "\nper run, median (lowest - highest)\n";
    print_spread("service p99, ns", 0, runs, [](const ReplayResult& r) {
        return static_cast<double>(r.service.overall.percentile(0.99));
    });
    print_spread("response p99, ns", 0, runs, [](const ReplayResult& r) {
        return static_cast<double>(r.response.overall.percentile(0.99));
    });
    print_spread("offered, commands/s", 0, runs, [&](const ReplayResult& r) {
        return tape_sec > 0 ? static_cast<double>(r.commands) * options.speed / tape_sec : 0.0;
    });
    print_spread("book alone, commands/s", 0, runs, [](const ReplayResult& r) {
        return r.commands_per_sec();
    });
    print_spread("time in the book, %", 1, runs, [](const ReplayResult& r) {
        return 100.0 * static_cast<double>(r.service_ns) / static_cast<double>(r.elapsed_ns);
    });

    std::cout << "\ntrades  " << runs.front().trades << "\nfills   checksum " << std::hex
              << std::setfill('0') << std::setw(16) << expected << std::dec
              << (same_fills ? ", the same in every replay\n" : ", DIFFERENT between replays\n");
    return same_fills ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(parse(std::vector<std::string>(argv + 1, argv + argc)));
    } catch (const std::invalid_argument& e) {
        std::cerr << "bench-replay: " << e.what() << "\n" << kUsage;
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "bench-replay: " << e.what() << "\n";
        return 1;
    }
}
