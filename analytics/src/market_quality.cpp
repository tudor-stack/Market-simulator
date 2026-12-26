#include "si/analytics/market_quality.hpp"

#include <algorithm>
#include <cmath>

namespace si::analytics {

namespace {

constexpr double kBps = 10'000.0;

double ratio(double num, double den) {
    return den > 0.0 ? num / den : 0.0;
}

}  // namespace

MarketQualityAccumulator::MarketQualityAccumulator(std::int64_t markout_horizon_ns)
    : markout_(markout_horizon_ns) {}

void MarketQualityAccumulator::on_trade(const Trade& trade) {
    markout_.on_trade(trade);
}

void MarketQualityAccumulator::on_book(const BookSnapshot& book) {
    markout_.on_book(book, [this](const ResolvedTrade& r) { add_resolved(r); });

    if (has_spread_) {
        const auto dt = static_cast<double>(book.t - spread_since_);
        spread_area_ += static_cast<double>(spread_) * dt;
        spread_time_ += dt;
    }
    // A one-sided book has no spread: that time is left out of the average
    has_spread_ = book.two_sided();
    spread_ = book.spread_ticks();
    spread_since_ = book.t;
}

void MarketQualityAccumulator::on_sample(double mid, double fundamental) {
    const double error = mid - fundamental;
    squared_error_sum_ += error * error;

    if (samples_ > 0 && last_mid_ > 0.0 && mid > 0.0) {
        const double r = std::log(mid / last_mid_);
        return_sum_ += r;
        return_squared_sum_ += r * r;
        ++returns_;
    }
    last_mid_ = mid;
    ++samples_;
}

void MarketQualityAccumulator::add_resolved(const ResolvedTrade& r) {
    const auto price = static_cast<double>(r.trade.price);
    const auto qty = static_cast<double>(r.trade.qty);
    const double s = sign(r.trade.aggressor);

    effective_sum_ += qty * 2.0 * std::abs(price - r.mid_before) / r.mid_before;
    realized_sum_ += qty * 2.0 * s * (price - r.mid_after) / r.mid_before;
    qty_sum_ += qty;
    ++measured_;
}

MarketQualityStats MarketQualityAccumulator::finish(std::int64_t t_end) {
    markout_.finish(t_end, [this](const ResolvedTrade& r) { add_resolved(r); });

    if (has_spread_ && t_end > spread_since_) {
        const auto dt = static_cast<double>(t_end - spread_since_);
        spread_area_ += static_cast<double>(spread_) * dt;
        spread_time_ += dt;
        spread_since_ = t_end;
    }

    double volatility = 0.0;
    if (returns_ > 1) {
        const auto n = static_cast<double>(returns_);
        const double mean = return_sum_ / n;
        // Sample variance; clamp tiny negatives from rounding
        const double variance = (return_squared_sum_ - n * mean * mean) / (n - 1.0);
        volatility = std::sqrt(std::max(variance, 0.0));
    }

    return MarketQualityStats{
        .time_weighted_spread_ticks = ratio(spread_area_, spread_time_),
        .effective_spread_bps = kBps * ratio(effective_sum_, qty_sum_),
        .realized_spread_bps = kBps * ratio(realized_sum_, qty_sum_),
        .price_efficiency_rmse =
            samples_ > 0 ? std::sqrt(squared_error_sum_ / static_cast<double>(samples_)) : 0.0,
        .realized_volatility = volatility,
        .trades_measured = measured_,
    };
}

}  // namespace si::analytics
