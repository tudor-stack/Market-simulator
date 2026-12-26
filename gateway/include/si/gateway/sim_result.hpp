#pragma once

// Output of a simulation run: one record per base-interval bucket, streamed
// while the run progresses, plus a summary computed at the end.

#include <cstdint>
#include <vector>

#include "si/gateway/sim_config.hpp"

namespace si::gateway {

// One base-interval bucket: the candle plus the series sampled at its end.
struct Bucket {
    std::int64_t t;  // bucket start, ns since sim start
    std::int64_t open;
    std::int64_t high;
    std::int64_t low;
    std::int64_t close;
    std::int64_t volume;
    std::int64_t trades;
    std::int64_t mid;
    std::int64_t fundamental;  // V(t)
    std::int64_t spread_ticks;
    std::int64_t depth_bid;  // top 5 levels
    std::int64_t depth_ask;
    double imbalance;  // -1..1
};

// Cumulative engine command counts; reported while the run is in progress.
struct EngineCounters {
    std::int64_t orders = 0;
    std::int64_t cancels = 0;
    std::int64_t modifies = 0;
    std::int64_t trades = 0;

    [[nodiscard]] std::int64_t total() const { return orders + cancels + modifies; }
};

struct MarketQuality {
    double time_weighted_spread_ticks;
    double effective_spread_bps;
    double realized_spread_bps;
    double price_efficiency_rmse;
    double realized_volatility;
    double fill_ratio;
    std::int64_t median_time_to_fill_ns;
};

struct AgentStats {
    AgentType type;
    std::int64_t count;
    double pnl_total;
    double pnl_mean;
    double pnl_std;
    double pnl_p5;
    double pnl_p95;
    std::int64_t volume;
    double fill_ratio;
    double fees_paid;  // negative = rebate received
    double markout_1s_ticks;
};

// Empty (all zero, no buckets) when nothing was measured
struct LatencyHistogram {
    std::int64_t p50 = 0;
    std::int64_t p90 = 0;
    std::int64_t p99 = 0;
    std::int64_t p999 = 0;
    std::int64_t max = 0;
    std::int64_t bucket_width_ns = 0;
    std::vector<std::int64_t> buckets;
};

struct EngineLatency {
    LatencyHistogram overall;
    LatencyHistogram limit_resting;
    LatencyHistogram limit_crossing;
    LatencyHistogram cancel;
    LatencyHistogram modify;
};

// Available once the run completes.
struct SimSummary {
    MarketQuality market_quality;
    std::vector<AgentStats> agents;
    EngineLatency latency;
    std::int64_t compute_ns = 0;  // time spent simulating, without pacing waits
    std::int64_t engine_ns = 0;   // time spent inside the book, all commands
};

}  // namespace si::gateway
