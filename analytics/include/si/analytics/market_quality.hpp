#pragma once

// End-of-run market quality from trades, books and the per-bucket samples of
// mid and V(t). Fill ratio and time to fill need order lifecycles, which this
// does not see; they come from the simulation loop.

#include <cstdint>

#include "si/analytics/events.hpp"
#include "si/analytics/markout.hpp"

namespace si::analytics {

struct MarketQualityStats {
    double time_weighted_spread_ticks;  // over time with a two-sided book
    double effective_spread_bps;        // 2 |price - mid| / mid, quantity-weighted
    double realized_spread_bps;         // 2 s (price - mid 1 s later) / mid, quantity-weighted
    double price_efficiency_rmse;       // RMSE of mid - V at the samples, ticks
    double realized_volatility;         // std dev of log mid returns between samples
    std::int64_t trades_measured;       // trades in the two spreads
};

class MarketQualityAccumulator {
public:
    explicit MarketQualityAccumulator(std::int64_t markout_horizon_ns = 1'000'000'000);

    void on_trade(const Trade& trade);
    void on_book(const BookSnapshot& book);

    // Once per bucket boundary, with the mid and V(t) reported for it.
    void on_sample(double mid, double fundamental);

    [[nodiscard]] MarketQualityStats finish(std::int64_t t_end);

private:
    void add_resolved(const ResolvedTrade& r);

    MarkoutTracker markout_;

    // Time-weighted spread
    bool has_spread_ = false;
    std::int64_t spread_ = 0;
    std::int64_t spread_since_ = 0;
    double spread_area_ = 0.0;
    double spread_time_ = 0.0;

    // Effective and realized spread, quantity-weighted
    double effective_sum_ = 0.0;
    double realized_sum_ = 0.0;
    double qty_sum_ = 0.0;
    std::int64_t measured_ = 0;

    // Samples: efficiency and volatility
    double squared_error_sum_ = 0.0;
    std::int64_t samples_ = 0;
    double last_mid_ = 0.0;
    double return_sum_ = 0.0;
    double return_squared_sum_ = 0.0;
    std::int64_t returns_ = 0;
};

}  // namespace si::analytics
