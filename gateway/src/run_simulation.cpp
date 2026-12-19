#include "si/gateway/run_simulation.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <thread>
#include <vector>

namespace si::gateway {
namespace {

// std::mt19937_64 produces the same sequence on every standard library; the
// std:: distributions do not, so uniform and normal are derived by hand to
// keep results identical per seed on every platform.
class Rng {
public:
    explicit Rng(std::uint64_t seed) : engine_(seed) {}

    double uniform() {  // [0, 1)
        constexpr double scale = 1.0 / static_cast<double>(std::uint64_t{1} << 53U);
        return static_cast<double>(engine_() >> 11U) * scale;
    }

    double normal() {  // Box-Muller
        const double u = std::max(uniform(), 1e-300);
        return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * uniform());
    }

    std::int64_t integer(std::int64_t min, std::int64_t max) {  // inclusive
        return min + static_cast<std::int64_t>(uniform() * static_cast<double>(max - min + 1));
    }

private:
    std::mt19937_64 engine_;
};

LatencyHistogram fake_histogram(std::int64_t p50) {
    constexpr std::int64_t width = 10;
    constexpr int bucket_count = 40;
    LatencyHistogram h{};
    h.p50 = p50;
    h.p90 = p50 * 16 / 10;
    h.p99 = p50 * 3;
    h.p999 = p50 * 6;
    h.max = p50 * 40;
    h.bucket_width_ns = width;
    h.buckets.reserve(bucket_count);
    for (int i = 0; i < bucket_count; ++i) {
        const double x = (static_cast<double>(i * width) - static_cast<double>(p50)) /
                         (static_cast<double>(p50) * 0.5);
        h.buckets.push_back(std::llround(10'000.0 * std::exp(-0.5 * x * x)));
    }
    return h;
}

// Running sums for the end-of-run summary.
struct Accumulator {
    double spread_sum = 0;
    double squared_error_sum = 0;
    std::int64_t volume = 0;
    std::int64_t buckets = 0;

    void add(const Bucket& b) {
        spread_sum += static_cast<double>(b.spread_ticks);
        const auto error = static_cast<double>(b.mid - b.fundamental);
        squared_error_sum += error * error;
        volume += b.volume;
        ++buckets;
    }
};

SimSummary make_summary(const SimConfig& config, const Accumulator& acc, Rng& rng) {
    const double n = std::max<double>(1.0, static_cast<double>(acc.buckets));
    const double avg_spread = acc.spread_sum / n;

    SimSummary summary{};
    summary.market_quality = MarketQuality{
        .time_weighted_spread_ticks = avg_spread,
        .effective_spread_bps = avg_spread * 0.8,
        .realized_spread_bps = avg_spread * 0.3,
        .price_efficiency_rmse = std::sqrt(acc.squared_error_sum / n),
        .realized_volatility = config.fundamental.volatility_per_sec,
        .fill_ratio = 0.42,
        .median_time_to_fill_ns = 85'000'000,
    };

    const auto population_count = static_cast<std::int64_t>(config.populations.size());
    for (const Population& pop : config.populations) {
        const double pnl_mean = std::round(rng.normal() * 500.0);
        const bool maker = pop.type == AgentType::MarketMaker;
        summary.agents.push_back(AgentStats{
            .type = pop.type,
            .count = pop.count,
            .pnl_total = pnl_mean * static_cast<double>(pop.count),
            .pnl_mean = pnl_mean,
            .pnl_std = 250.0,
            .pnl_p5 = pnl_mean - 400.0,
            .pnl_p95 = pnl_mean + 400.0,
            .volume = acc.volume / std::max<std::int64_t>(1, population_count),
            .fill_ratio = 0.4,
            .fees_paid = maker ? -120.0 : 80.0,
            .markout_1s_ticks = maker ? -0.4 : 0.2,
        });
    }

    summary.latency = EngineLatency{
        .overall = fake_histogram(60),
        .limit_resting = fake_histogram(45),
        .limit_crossing = fake_histogram(110),
        .cancel = fake_histogram(30),
        .modify = fake_histogram(40),
    };
    return summary;
}

}  // namespace

std::optional<SimSummary> run_simulation(const SimConfig& config,
                                         RunSink& sink,
                                         const RunPace& pace) {
    using Clock = std::chrono::steady_clock;

    Rng rng(config.seed);
    const std::int64_t total = config.horizon_ns / config.base_interval_ns;
    const double dt_sec = static_cast<double>(config.base_interval_ns) / 1e9;
    const auto initial = static_cast<double>(config.instrument.initial_price);
    const double vol_ticks = initial * config.fundamental.volatility_per_sec * std::sqrt(dt_sec);

    const double horizon_sec = static_cast<double>(config.horizon_ns) / 1e9;
    const double run_ms =
        std::clamp(horizon_sec * pace.wall_ms_per_sim_second, pace.min_wall_ms, pace.max_wall_ms);
    const auto started = Clock::now();

    double value = initial;  // V(t), fractional ticks
    double mid = initial;
    auto last_close = static_cast<std::int64_t>(initial);
    EngineCounters counters;
    Accumulator acc;

    std::int64_t i = 0;
    while (i < total) {
        if (sink.cancelled()) {
            return std::nullopt;
        }

        // Produce as many buckets as the elapsed wall time allows, then wait
        const double elapsed_ms =
            std::chrono::duration<double, std::milli>(Clock::now() - started).count();
        const std::int64_t target =
            run_ms <= 0
                ? total
                : std::min(
                      total,
                      static_cast<std::int64_t>(static_cast<double>(total) * elapsed_ms / run_ms));

        for (; i < target; ++i) {
            if (sink.cancelled()) {
                return std::nullopt;
            }

            // V(t): random walk plus occasional jumps
            value += vol_ticks * rng.normal();
            if (rng.uniform() < config.fundamental.jump_rate_per_sec * dt_sec) {
                value += (rng.uniform() < 0.5 ? -1.0 : 1.0) * config.fundamental.jump_size;
            }

            // Mid chases V with noise; trades print around the mid
            const std::int64_t trades = rng.integer(0, 6);
            Bucket b{};
            b.t = i * config.base_interval_ns;
            b.open = last_close;
            b.high = last_close;
            b.low = last_close;
            std::int64_t price = last_close;
            for (std::int64_t k = 0; k < trades; ++k) {
                mid += 0.3 * (value - mid) + 0.8 * vol_ticks * rng.normal();
                price = std::llround(mid);
                b.high = std::max(b.high, price);
                b.low = std::min(b.low, price);
                b.volume += rng.integer(1, 200);
            }
            if (trades == 0) {
                mid += 0.1 * (value - mid);
            }

            b.close = price;
            b.trades = trades;
            b.mid = std::llround(mid);
            b.fundamental = std::llround(value);
            b.spread_ticks = rng.integer(1, 4);
            b.depth_bid = rng.integer(200, 2'000);
            b.depth_ask = rng.integer(200, 2'000);
            b.imbalance = static_cast<double>(b.depth_bid - b.depth_ask) /
                          static_cast<double>(b.depth_bid + b.depth_ask);
            last_close = price;

            counters.trades += trades;
            counters.orders += trades * 3;
            counters.cancels += trades * 2;
            counters.modifies += trades;
            acc.add(b);

            sink.append(b, counters, static_cast<double>(i + 1) / static_cast<double>(total));
        }

        if (i < total) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    return make_summary(config, acc, rng);
}

}  // namespace si::gateway
