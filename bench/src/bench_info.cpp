// bench-info: prints what the benchmark tools measure on this machine:
// timestamp source, its calibration and overhead, and the cost of recording
// into the histogram.

#include <cstdint>
#include <iostream>

#include "si/bench/latency_histogram.hpp"
#include "si/bench/tsc_clock.hpp"

int main() {
    const si::bench::TscClock clock;
    std::cout << "timestamp source:   "
              << (si::bench::TscClock::uses_tsc() ? "rdtscp" : "steady_clock") << "\n"
              << "ns per tick:        " << clock.ns_per_tick() << "\n"
              << "clock read cost:    " << clock.overhead_ticks() << " ticks ("
              << clock.to_ns(clock.overhead_ticks()) << " ns)\n";

    // Time a batch of record() calls to get the per-call cost
    constexpr std::uint64_t kSamples = 10'000'000;
    si::bench::LatencyHistogram hist;
    const std::uint64_t start = si::bench::TscClock::now();
    for (std::uint64_t i = 0; i < kSamples; ++i) {
        hist.record((i * 2654435761U) % 100'000);
    }
    const std::uint64_t end = si::bench::TscClock::now();

    std::cout << "histogram record(): " << clock.to_ns(end - start) / static_cast<double>(kSamples)
              << " ns per call\n"
              << "histogram buckets:  " << si::bench::LatencyHistogram::bucket_count() << "\n"
              << "(check: " << hist.count() << " samples, p50 " << hist.percentile(0.5) << ")\n";
    return 0;
}
