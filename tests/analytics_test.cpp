#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <vector>

#include "si/analytics/bucket_aggregator.hpp"
#include "si/analytics/market_quality.hpp"
#include "si/analytics/markout.hpp"

namespace {

using namespace si::analytics;

constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kSec = 1'000 * kMs;

BookSnapshot book(std::int64_t t,
                  std::int64_t bid,
                  std::int64_t ask,
                  std::int64_t bid_qty = 0,
                  std::int64_t ask_qty = 0) {
    BookSnapshot b{.t = t, .bid = bid, .ask = ask};
    b.bid_qty[0] = bid_qty;
    b.ask_qty[0] = ask_qty;
    return b;
}

Trade trade(std::int64_t t, std::int64_t price, std::int64_t qty, Side aggressor) {
    return Trade{.t = t, .price = price, .qty = qty, .aggressor = aggressor};
}

// --- BucketAggregator ----------------------------------------------------------

TEST(BucketAggregator, CandleFromTrades) {
    BucketAggregator agg(100);
    agg.on_trade(trade(10, 101, 5, Side::Buy));
    agg.on_trade(trade(20, 98, 2, Side::Sell));
    agg.on_trade(trade(30, 103, 1, Side::Buy));
    agg.on_trade(trade(40, 100, 4, Side::Sell));

    const BucketMetrics b = agg.close(0);
    EXPECT_EQ(b.t, 0);
    EXPECT_EQ(b.open, 101);
    EXPECT_EQ(b.high, 103);
    EXPECT_EQ(b.low, 98);
    EXPECT_EQ(b.close, 100);
    EXPECT_EQ(b.volume, 12);
    EXPECT_EQ(b.trades, 4);
}

TEST(BucketAggregator, EmptyBucketCarriesLastClose) {
    BucketAggregator agg(100);
    const BucketMetrics first = agg.close(0);
    EXPECT_EQ(first.open, 100);
    EXPECT_EQ(first.close, 100);
    EXPECT_EQ(first.mid, 100);

    agg.on_trade(trade(150 * kMs, 104, 3, Side::Buy));
    (void)agg.close(100 * kMs);

    const BucketMetrics empty = agg.close(200 * kMs);
    EXPECT_EQ(empty.t, 200 * kMs);
    EXPECT_EQ(empty.open, 104);
    EXPECT_EQ(empty.high, 104);
    EXPECT_EQ(empty.low, 104);
    EXPECT_EQ(empty.close, 104);
    EXPECT_EQ(empty.volume, 0);
    EXPECT_EQ(empty.trades, 0);
}

TEST(BucketAggregator, SeriesFromLatestBook) {
    BucketAggregator agg(100);
    agg.on_book(book(10, 99, 101, 50, 10));
    agg.on_book(book(20, 100, 103, 30, 10));

    BookSnapshot deep = book(30, 100, 104);
    deep.bid_qty = {10, 20, 30, 40, 50};
    deep.ask_qty = {5, 5, 5, 0, 0};
    agg.on_book(deep);

    const BucketMetrics b = agg.close(0);
    EXPECT_EQ(b.mid, 102);
    EXPECT_EQ(b.spread_ticks, 4);
    EXPECT_EQ(b.depth_bid, 150);
    EXPECT_EQ(b.depth_ask, 15);
    EXPECT_DOUBLE_EQ(b.imbalance, 135.0 / 165.0);
}

TEST(BucketAggregator, MidRoundsToNearestTick) {
    BucketAggregator agg(100);
    agg.on_book(book(0, 100, 103));  // 101.5
    EXPECT_EQ(agg.close(0).mid, 102);
}

TEST(BucketAggregator, OneSidedBookKeepsMidAndSpread) {
    BucketAggregator agg(100);
    agg.on_book(book(0, 99, 101, 20, 20));
    agg.on_book(book(10, 99, 0, 20, 0));  // asks swept

    const BucketMetrics b = agg.close(0);
    EXPECT_EQ(b.mid, 100);
    EXPECT_EQ(b.spread_ticks, 2);
    EXPECT_EQ(b.depth_ask, 0);
    EXPECT_DOUBLE_EQ(b.imbalance, 1.0);
}

TEST(BucketAggregator, EmptyBookHasZeroImbalance) {
    BucketAggregator agg(100);
    agg.on_book(book(0, 0, 0));
    EXPECT_DOUBLE_EQ(agg.close(0).imbalance, 0.0);
}

// --- MarkoutTracker ------------------------------------------------------------

TEST(Markout, UsesMidAtTheHorizon) {
    MarkoutTracker tracker(kSec);
    std::vector<ResolvedTrade> resolved;
    auto collect = [&](const ResolvedTrade& r) { resolved.push_back(r); };

    tracker.on_book(book(0, 99, 101), collect);
    tracker.on_trade(trade(500 * kMs, 101, 10, Side::Buy));
    tracker.on_book(book(1'000 * kMs, 101, 103), collect);
    tracker.on_book(book(1'500 * kMs, 101, 105), collect);  // exactly t + 1 s
    EXPECT_TRUE(resolved.empty());

    tracker.on_book(book(1'600 * kMs, 90, 92), collect);
    ASSERT_EQ(resolved.size(), 1U);
    EXPECT_DOUBLE_EQ(resolved[0].mid_before, 100.0);
    EXPECT_DOUBLE_EQ(resolved[0].mid_after, 103.0);
    EXPECT_DOUBLE_EQ(markout_ticks(resolved[0], Side::Buy), 2.0);
    EXPECT_DOUBLE_EQ(markout_ticks(resolved[0], Side::Sell), -2.0);
}

TEST(Markout, OneSidedBookKeepsPreviousMid) {
    MarkoutTracker tracker(kSec);
    std::vector<ResolvedTrade> resolved;
    auto collect = [&](const ResolvedTrade& r) { resolved.push_back(r); };

    tracker.on_book(book(0, 99, 101), collect);
    tracker.on_trade(trade(0, 101, 1, Side::Buy));
    tracker.on_book(book(500 * kMs, 0, 101), collect);
    tracker.finish(2 * kSec, collect);
    ASSERT_EQ(resolved.size(), 1U);
    EXPECT_DOUBLE_EQ(resolved[0].mid_after, 100.0);
}

TEST(Markout, SkipsTradesWithoutMidOrFullHorizon) {
    MarkoutTracker tracker(kSec);
    std::vector<ResolvedTrade> resolved;
    auto collect = [&](const ResolvedTrade& r) { resolved.push_back(r); };

    tracker.on_trade(trade(0, 100, 1, Side::Buy));  // no book yet
    tracker.on_book(book(10, 99, 101), collect);
    tracker.on_trade(trade(1'000 * kMs, 101, 1, Side::Buy));  // horizon ends exactly at t_end
    tracker.on_trade(trade(1'500 * kMs, 101, 1, Side::Buy));  // horizon past t_end
    EXPECT_EQ(tracker.pending(), 2U);

    tracker.finish(2 * kSec, collect);
    EXPECT_EQ(resolved.size(), 1U);
    EXPECT_EQ(tracker.skipped(), 2U);
    EXPECT_EQ(tracker.pending(), 0U);
}

// --- MarketQualityAccumulator --------------------------------------------------

TEST(MarketQuality, SpreadsAreQuantityWeighted) {
    MarketQualityAccumulator mq(kSec);
    mq.on_book(book(0, 99, 101));                        // mid 100
    mq.on_trade(trade(200 * kMs, 99, 30, Side::Sell));   // mid 1 s later: 102
    mq.on_trade(trade(500 * kMs, 101, 10, Side::Buy));   // mid 1 s later: 103
    mq.on_book(book(1'000 * kMs, 101, 103));             // mid 102
    mq.on_book(book(1'500 * kMs, 101, 105));             // mid 103
    mq.on_book(book(2'000 * kMs, 102, 104));             // mid 103
    mq.on_trade(trade(2'500 * kMs, 104, 5, Side::Buy));  // cut off by the end

    const MarketQualityStats s = mq.finish(3 * kSec);
    EXPECT_EQ(s.trades_measured, 2);
    // Both trades 1 tick from mid 100: 2 * 1 / 100
    EXPECT_NEAR(s.effective_spread_bps, 200.0, 1e-9);
    // Sell: 2 * -1 * (99 - 102) / 100 = 600 bps; buy: 2 * (101 - 103) / 100 = -400 bps
    EXPECT_NEAR(s.realized_spread_bps, (30.0 * 600.0 + 10.0 * -400.0) / 40.0, 1e-9);
    // Spread 2 on [0, 1.5), 4 on [1.5, 2), 2 on [2, 3)
    EXPECT_NEAR(s.time_weighted_spread_ticks, (2.0 * 1.5 + 4.0 * 0.5 + 2.0 * 1.0) / 3.0, 1e-12);
}

TEST(MarketQuality, OneSidedTimeIsLeftOutOfSpread) {
    MarketQualityAccumulator mq(kSec);
    mq.on_book(book(0, 99, 101));
    mq.on_book(book(1 * kSec, 0, 101));
    mq.on_book(book(2 * kSec, 99, 103));
    const MarketQualityStats s = mq.finish(3 * kSec);
    EXPECT_NEAR(s.time_weighted_spread_ticks, (2.0 + 4.0) / 2.0, 1e-12);
}

TEST(MarketQuality, EfficiencyAndVolatilityFromSamples) {
    MarketQualityAccumulator mq(kSec);
    mq.on_sample(100.0, 100.0);
    mq.on_sample(110.0, 105.0);
    mq.on_sample(99.0, 100.0);
    const MarketQualityStats s = mq.finish(0);

    EXPECT_NEAR(s.price_efficiency_rmse, std::sqrt((0.0 + 25.0 + 1.0) / 3.0), 1e-12);

    const double r1 = std::log(110.0 / 100.0);
    const double r2 = std::log(99.0 / 110.0);
    EXPECT_NEAR(s.realized_volatility, std::abs(r1 - r2) / std::sqrt(2.0), 1e-12);
}

TEST(MarketQuality, EmptyRunIsAllZero) {
    MarketQualityAccumulator mq;
    const MarketQualityStats s = mq.finish(60 * kSec);
    EXPECT_EQ(s.trades_measured, 0);
    EXPECT_DOUBLE_EQ(s.time_weighted_spread_ticks, 0.0);
    EXPECT_DOUBLE_EQ(s.effective_spread_bps, 0.0);
    EXPECT_DOUBLE_EQ(s.realized_spread_bps, 0.0);
    EXPECT_DOUBLE_EQ(s.price_efficiency_rmse, 0.0);
    EXPECT_DOUBLE_EQ(s.realized_volatility, 0.0);
}

}  // namespace
