#include "si/analytics/bucket_aggregator.hpp"

#include <algorithm>
#include <cmath>

namespace si::analytics {

BucketAggregator::BucketAggregator(std::int64_t initial_price)
    : last_close_(initial_price), mid_(initial_price) {}

void BucketAggregator::on_trade(const Trade& trade) {
    if (trades_ == 0) {
        open_ = trade.price;
        high_ = trade.price;
        low_ = trade.price;
    } else {
        high_ = std::max(high_, trade.price);
        low_ = std::min(low_, trade.price);
    }
    last_close_ = trade.price;
    volume_ += trade.qty;
    ++trades_;
}

void BucketAggregator::on_book(const BookSnapshot& book) {
    if (book.two_sided()) {
        mid_ = std::llround(book.mid());
        spread_ = book.spread_ticks();
    }
    depth_bid_ = book.depth_bid();
    depth_ask_ = book.depth_ask();
}

BucketMetrics BucketAggregator::close(std::int64_t t) {
    if (trades_ == 0) {
        open_ = last_close_;
        high_ = last_close_;
        low_ = last_close_;
    }

    const std::int64_t depth = depth_bid_ + depth_ask_;
    const BucketMetrics bucket{
        .t = t,
        .open = open_,
        .high = high_,
        .low = low_,
        .close = last_close_,
        .volume = volume_,
        .trades = trades_,
        .mid = mid_,
        .spread_ticks = spread_,
        .depth_bid = depth_bid_,
        .depth_ask = depth_ask_,
        .imbalance =
            depth == 0 ? 0.0
                       : static_cast<double>(depth_bid_ - depth_ask_) / static_cast<double>(depth),
    };

    volume_ = 0;
    trades_ = 0;
    return bucket;
}

}  // namespace si::analytics
