#pragma once

// Replays an order-flow tape against a book, with no agents involved.
//
// Open loop: every command has a due time, fixed before the replay starts
// (its arrival on the tape, divided by `speed`). The replay waits for it, but
// never moves it: when the book falls behind, the next commands start late and
// that wait counts. Two times are recorded for each command:
//   service   start of execute() -> end
//   response  due time -> end, so it includes waiting for earlier commands
// A closed loop, sending the next command when the last one is done, would
// only see the first and hide every queue (coordinated omission).

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "si/bench/command_latencies.hpp"
#include "si/bench/flow_tape.hpp"
#include "si/bench/tsc_clock.hpp"
#include "si/sim/agents/types.hpp"

namespace si::bench {

// Every command is due at once: a warmup, not a measurement of response times
inline constexpr double kNoWaiting = std::numeric_limits<double>::infinity();

// Depends on every field of every fill, and on their order
class FillChecksum {
public:
    void add(const sim::Fill& fill) noexcept {
        mix(fill.id);
        mix(static_cast<std::uint64_t>(fill.price));
        mix(static_cast<std::uint64_t>(fill.qty));
        mix(static_cast<std::uint64_t>(fill.side) | (fill.done ? 2U : 0U) | (fill.maker ? 4U : 0U));
    }
    [[nodiscard]] std::uint64_t value() const noexcept { return hash_; }

private:
    // FNV-1a over 64-bit words, plus a shift so high bits reach the low ones
    void mix(std::uint64_t word) noexcept {
        hash_ = (hash_ ^ word) * 1099511628211ULL;
        hash_ ^= hash_ >> 32U;
    }
    std::uint64_t hash_ = 14695981039346656037ULL;
};

struct ReplayResult {
    CommandLatencies service;
    CommandLatencies response;
    std::uint64_t commands = 0;
    std::uint64_t trades = 0;
    std::uint64_t checksum = 0;    // of all fills
    std::uint64_t service_ns = 0;  // time inside the book, all commands
    std::uint64_t elapsed_ns = 0;  // whole replay, waiting included

    // What the book could do with no waiting
    [[nodiscard]] double commands_per_sec() const {
        return service_ns == 0
                   ? 0.0
                   : static_cast<double>(commands) * 1e9 / static_cast<double>(service_ns);
    }
};

// `Book` needs a default constructor, an `Events` type with `fills`, `prints`
// and clear(), and execute(t, command, events): sim::FakeBook today, the
// engine (#50) later.
template <class Book>
ReplayResult replay(const FlowTape& tape, const TscClock& clock, double speed) {
    // The loop only keeps timestamps, in memory allocated up front. Everything
    // else waits until the end, so it doesn't delay the commands that follow.
    struct Sample {
        std::uint64_t due;
        std::uint64_t begin;
        std::uint64_t end;
        bool traded;
    };
    std::vector<Sample> samples(tape.records.size());

    ReplayResult result;
    FillChecksum checksum;
    Book book;
    typename Book::Events events;

    const double ticks_per_tape_ns = 1.0 / (clock.ns_per_tick() * speed);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto offset = static_cast<double>(tape.records[i].t - tape.records.front().t);
        samples[i].due = static_cast<std::uint64_t>(offset * ticks_per_tape_ns);
    }

    const std::uint64_t start = TscClock::now();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const FlowRecord& record = tape.records[i];
        Sample& sample = samples[i];
        events.clear();
        sample.due += start;
        sample.begin = TscClock::now();
        while (sample.begin < sample.due) {
            sample.begin = TscClock::now();
        }
        book.execute(record.t, record.command, events);
        sample.end = TscClock::now();

        sample.traded = !events.prints.empty();
        result.trades += events.prints.size();
        for (const sim::Fill& fill : events.fills) {
            checksum.add(fill);
        }
    }
    result.elapsed_ns = clock.elapsed_ns(start, TscClock::now());

    for (std::size_t i = 0; i < samples.size(); ++i) {
        const Sample& s = samples[i];
        const sim::CommandType type = tape.records[i].command.type;
        const std::uint64_t service = clock.elapsed_ns(s.begin, s.end);
        result.service.record(type, s.traded, service);
        result.response.record(type, s.traded, clock.elapsed_ns(s.due, s.end));
        result.service_ns += service;
    }
    result.commands = samples.size();
    result.checksum = checksum.value();
    return result;
}

}  // namespace si::bench
