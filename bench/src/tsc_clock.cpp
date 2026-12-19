#include "si/bench/tsc_clock.hpp"

#include <algorithm>
#include <limits>
#include <thread>

namespace si::bench {
namespace {

// Cheapest of many back-to-back reads: the cost of the read itself, without
// interrupts or cache misses that hit some of the samples.
std::uint64_t measure_overhead() {
    constexpr int kSamples = 10'000;
    std::uint64_t best = std::numeric_limits<std::uint64_t>::max();
    for (int i = 0; i < kSamples; ++i) {
        const std::uint64_t a = TscClock::now();
        const std::uint64_t b = TscClock::now();
        if (b >= a) {
            best = std::min(best, b - a);
        }
    }
    return best == std::numeric_limits<std::uint64_t>::max() ? 0 : best;
}

}  // namespace

TscClock::TscClock(std::chrono::milliseconds window) {
    using Steady = std::chrono::steady_clock;

    if constexpr (uses_tsc()) {
        // Count ticks across a known wall-clock interval
        const auto wall_start = Steady::now();
        const std::uint64_t tsc_start = now();
        std::this_thread::sleep_for(window);
        const std::uint64_t tsc_end = now();
        const auto wall_end = Steady::now();

        const auto wall_ns =
            std::chrono::duration<double, std::nano>(wall_end - wall_start).count();
        const auto ticks = static_cast<double>(tsc_end - tsc_start);
        ns_per_tick_ = ticks > 0 ? wall_ns / ticks : 1.0;
    } else {
        ns_per_tick_ = std::chrono::duration<double, std::nano>(Steady::duration(1)).count();
    }

    overhead_ticks_ = measure_overhead();
}

}  // namespace si::bench
