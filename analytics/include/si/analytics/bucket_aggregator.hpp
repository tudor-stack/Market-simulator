#pragma once

// Builds one base-interval bucket at a time: the candle from the trades since
// the last close, and the series (mid, spread, depth, imbalance) from the book
// as it stands at the bucket boundary.

#include <cstdint>

#include "si/analytics/events.hpp"

namespace si::analytics {

struct BucketMetrics {
    std::int64_t t;  // bucket start
    std::int64_t open;
    std::int64_t high;
    std::int64_t low;
    std::int64_t close;
    std::int64_t volume;
    std::int64_t trades;
    std::int64_t mid;  // rounded to the nearest tick
    std::int64_t spread_ticks;
    std::int64_t depth_bid;  // top kDepthLevels levels
    std::int64_t depth_ask;
    double imbalance;  // (bid - ask) / (bid + ask), 0 when both are empty
};

class BucketAggregator {
public:
    // Until the first trade the candle sits at `initial_price`; until the first
    // two-sided book, so does the mid (spread 0).
    explicit BucketAggregator(std::int64_t initial_price);

    void on_trade(const Trade& trade);

    // A one-sided book updates depth but keeps the last mid and spread.
    void on_book(const BookSnapshot& book);

    // Closes the bucket that started at `t` and starts the next one. A bucket
    // without trades has volume 0 and open = high = low = close = last close.
    [[nodiscard]] BucketMetrics close(std::int64_t t);

private:
    std::int64_t last_close_;
    std::int64_t open_ = 0;
    std::int64_t high_ = 0;
    std::int64_t low_ = 0;
    std::int64_t volume_ = 0;
    std::int64_t trades_ = 0;

    std::int64_t mid_;
    std::int64_t spread_ = 0;
    std::int64_t depth_bid_ = 0;
    std::int64_t depth_ask_ = 0;
};

}  // namespace si::analytics
