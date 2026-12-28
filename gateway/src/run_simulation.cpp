#include "si/gateway/run_simulation.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <thread>

#include "si/gateway/market_simulation.hpp"

namespace si::gateway {

std::optional<SimSummary> run_simulation(const SimConfig& config,
                                         RunSink& sink,
                                         const RunPace& pace) {
    using Clock = std::chrono::steady_clock;

    MarketSimulation simulation(config);
    const std::int64_t total = simulation.bucket_count();

    const double horizon_sec = static_cast<double>(config.horizon_ns) / 1e9;
    const double run_ms =
        std::clamp(horizon_sec * pace.wall_ms_per_sim_second, pace.min_wall_ms, pace.max_wall_ms);
    const auto stop = [&] { return sink.cancelled(); };
    Clock::duration computing{};

    // Share of the simulated time that is burn-in
    const auto burn_in = static_cast<double>(config.burn_in_ns);
    const double burn_in_share = burn_in / (burn_in + static_cast<double>(config.horizon_ns));
    while (simulation.in_burn_in()) {
        const auto step_started = Clock::now();
        const bool finished = simulation.burn_in_step(stop);
        computing += Clock::now() - step_started;
        if (!finished) {
            return std::nullopt;
        }
        sink.burn_in_progress(burn_in_share * simulation.burn_in_done());
    }

    const auto started = Clock::now();
    std::int64_t i = 0;
    while (i < total) {
        // Produce as many buckets as the elapsed wall time allows, then wait.
        // A run slower than the pace simply never waits.
        const double elapsed_ms =
            std::chrono::duration<double, std::milli>(Clock::now() - started).count();
        const std::int64_t target =
            run_ms <= 0 ? total
                        : std::min(total,
                                   std::max<std::int64_t>(
                                       i + 1,
                                       static_cast<std::int64_t>(static_cast<double>(total) *
                                                                 elapsed_ms / run_ms)));

        for (; i < target; ++i) {
            const auto bucket_started = Clock::now();
            const auto bucket = simulation.next_bucket(stop);
            computing += Clock::now() - bucket_started;
            if (!bucket || sink.cancelled()) {
                return std::nullopt;
            }
            sink.append(*bucket,
                        simulation.counters(),
                        burn_in_share + (1.0 - burn_in_share) * static_cast<double>(i + 1) /
                                            static_cast<double>(total));
        }

        if (i < total && run_ms > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    SimSummary summary = simulation.summary();
    summary.compute_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(computing).count();
    return summary;
}

}  // namespace si::gateway
