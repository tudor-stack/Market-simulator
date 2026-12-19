#pragma once

// Low-overhead timestamps for latency measurement.
//
// On x86-64 this reads the CPU timestamp counter with rdtscp (tens of cycles,
// no system call). Modern CPUs run the counter at a fixed rate on every core
// ("invariant TSC"), so differences convert to nanoseconds with one factor,
// measured once at startup against std::chrono::steady_clock.
// On other architectures it falls back to steady_clock, so the code still
// builds and runs, just with a more expensive read.

#include <chrono>
#include <cmath>
#include <cstdint>

// NOLINTBEGIN(cppcoreguidelines-macro-usage): needed to pick the intrinsic header
#if defined(__x86_64__) || defined(_M_X64)
#define SI_BENCH_HAS_TSC 1
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#else
#define SI_BENCH_HAS_TSC 0
#endif
// NOLINTEND(cppcoreguidelines-macro-usage)

namespace si::bench {

class TscClock {
public:
    // Measures ticks per nanosecond over `window` and the cost of one read.
    explicit TscClock(std::chrono::milliseconds window = std::chrono::milliseconds(20));

    // Raw timestamp in ticks. Only differences between two reads mean anything.
    static std::uint64_t now() noexcept {
#if SI_BENCH_HAS_TSC
        unsigned int aux = 0;
        return __rdtscp(&aux);
#else
        return static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
#endif
    }

    [[nodiscard]] double ns_per_tick() const noexcept { return ns_per_tick_; }

    // Cost of one now() call in ticks, subtracted by elapsed_ns().
    [[nodiscard]] std::uint64_t overhead_ticks() const noexcept { return overhead_ticks_; }

    [[nodiscard]] double to_ns(std::uint64_t ticks) const noexcept {
        return static_cast<double>(ticks) * ns_per_tick_;
    }

    // Time between two reads in ns, minus the cost of reading the clock;
    // never negative.
    [[nodiscard]] std::uint64_t elapsed_ns(std::uint64_t start, std::uint64_t end) const noexcept {
        const std::uint64_t ticks =
            end > start + overhead_ticks_ ? end - start - overhead_ticks_ : 0;
        return static_cast<std::uint64_t>(std::llround(to_ns(ticks)));
    }

    [[nodiscard]] static constexpr bool uses_tsc() noexcept { return SI_BENCH_HAS_TSC != 0; }

private:
    double ns_per_tick_ = 1.0;
    std::uint64_t overhead_ticks_ = 0;
};

}  // namespace si::bench
