#include <gtest/gtest.h>

#include <cstdint>
#include <random>

#include "si/engine/engine_imp.hpp"
#include "si/engine/order_schema.hpp"
#include "si/sim/agents/fake_book.hpp"

using namespace si::engine;

namespace {

Command limit(OrderId id, Side side, Price price, Quantity qty) {
    return {CommandType::Limit, id, side, price, qty};
}
Command ioc(OrderId id, Side side, Price price, Quantity qty) {
    return {CommandType::Ioc, id, side, price, qty};
}
Command market(OrderId id, Side side, Quantity qty) {
    return {CommandType::Market, id, side, 0, qty};
}
Command cancel(OrderId id) {
    return {CommandType::Cancel, id, Side::Buy, 0, 0};
}

// Runs one command on a fresh event buffer
Events run(Engine& engine, const Command& command) {
    Events out;
    engine.execute(command, out);
    return out;
}

// The book used by most tests:
//   asks: 102 x4 (id 3), 101 x3 (id 2)     bids: 99 x5 (id 10), 98 x2 (id 11)
Engine sample_book() {
    Engine engine;
    run(engine, limit(2, Side::Sell, 101, 3));
    run(engine, limit(3, Side::Sell, 102, 4));
    run(engine, limit(10, Side::Buy, 99, 5));
    run(engine, limit(11, Side::Buy, 98, 2));
    return engine;
}

}  // namespace

// --- Types -------------------------------------------------------------------

TEST(OrderSchema, OrderStoresItsFields) {
    Order o{7, Side::Buy, 100, 5, 1};

    EXPECT_EQ(o.id, 7U);
    EXPECT_EQ(o.side, Side::Buy);
    EXPECT_EQ(o.price, 100);
    EXPECT_EQ(o.qty, 5);
    EXPECT_EQ(o.seq, 1U);
}

// --- Resting -----------------------------------------------------------------

TEST(Engine, EmptyBookHasNoBestPrices) {
    Engine engine;
    EXPECT_FALSE(engine.best_bid());
    EXPECT_FALSE(engine.best_ask());
}

TEST(Engine, LimitOnEmptyBookRestsWithoutTrading) {
    Engine engine;
    const Events out = run(engine, limit(1, Side::Buy, 100, 5));

    EXPECT_TRUE(out.fills.empty());
    EXPECT_TRUE(out.prints.empty());
    EXPECT_EQ(engine.best_bid(), 100);
    EXPECT_FALSE(engine.best_ask());
    EXPECT_EQ(engine.resting_qty(Side::Buy, 100), 5);
    EXPECT_TRUE(engine.contains(1));
}

TEST(Engine, LimitThatDoesNotCrossRests) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(20, Side::Buy, 100, 2));  // best ask is 101

    EXPECT_TRUE(out.prints.empty());
    EXPECT_EQ(engine.best_bid(), 100);
    EXPECT_EQ(engine.best_ask(), 101);
}

TEST(Engine, SellSideMirrorsBuySide) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(20, Side::Sell, 99, 2));  // hits bid 99

    ASSERT_EQ(out.prints.size(), 1U);
    EXPECT_EQ(out.prints[0].price, 99);
    EXPECT_EQ(out.prints[0].qty, 2);
    EXPECT_EQ(out.prints[0].aggressor, Side::Sell);
    EXPECT_EQ(engine.resting_qty(Side::Buy, 99), 3);
}

// --- Matching ----------------------------------------------------------------

TEST(Engine, TradesAtTheRestingPriceNotTheIncomingOne) {
    Engine engine = sample_book();
    // Willing to pay up to 105, but the resting order asks 101
    const Events out = run(engine, limit(20, Side::Buy, 105, 1));

    ASSERT_EQ(out.prints.size(), 1U);
    EXPECT_EQ(out.prints[0].price, 101);
    EXPECT_EQ(out.prints[0].aggressor, Side::Buy);
}

TEST(Engine, FullFillAcrossTwoLevelsLeavesNothingResting) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(20, Side::Buy, 102, 5));  // 3 @ 101, then 2 @ 102

    ASSERT_EQ(out.prints.size(), 2U);
    EXPECT_EQ(out.prints[0].price, 101);
    EXPECT_EQ(out.prints[0].qty, 3);
    EXPECT_EQ(out.prints[1].price, 102);
    EXPECT_EQ(out.prints[1].qty, 2);

    EXPECT_FALSE(engine.contains(20));
    EXPECT_FALSE(engine.contains(2));  // fully filled
    EXPECT_TRUE(engine.contains(3));   // 2 of 4 left
    EXPECT_EQ(engine.best_ask(), 102);
    EXPECT_EQ(engine.resting_qty(Side::Sell, 102), 2);
}

TEST(Engine, PartialFillRestsTheRemainderAtTheLimit) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(20, Side::Buy, 101, 10));  // only 3 available at 101

    ASSERT_EQ(out.prints.size(), 1U);
    EXPECT_EQ(out.prints[0].qty, 3);
    EXPECT_TRUE(engine.contains(20));
    EXPECT_EQ(engine.best_bid(), 101);
    EXPECT_EQ(engine.resting_qty(Side::Buy, 101), 7);
    EXPECT_EQ(engine.best_ask(), 102);
}

TEST(Engine, FillsAreReportedToBothSides) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(20, Side::Buy, 101, 5));  // takes all 3 of id 2, rests 2

    ASSERT_EQ(out.fills.size(), 2U);
    // The resting order first: it was the maker and is now done
    EXPECT_EQ(out.fills[0].id, 2U);
    EXPECT_EQ(out.fills[0].side, Side::Sell);
    EXPECT_EQ(out.fills[0].price, 101);
    EXPECT_EQ(out.fills[0].qty, 3);
    EXPECT_TRUE(out.fills[0].done);
    EXPECT_TRUE(out.fills[0].maker);
    // Then the incoming one: not done (2 left resting), not a maker
    EXPECT_EQ(out.fills[1].id, 20U);
    EXPECT_EQ(out.fills[1].qty, 3);
    EXPECT_FALSE(out.fills[1].done);
    EXPECT_FALSE(out.fills[1].maker);
}

TEST(Engine, IncomingOrderIsDoneWhenFullyFilled) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(20, Side::Buy, 101, 3));

    ASSERT_EQ(out.fills.size(), 2U);
    EXPECT_TRUE(out.fills[1].done);
}

TEST(Engine, MakerFillIsNotDoneWhilePartOfItRemains) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(20, Side::Buy, 101, 1));

    ASSERT_EQ(out.fills.size(), 2U);
    EXPECT_EQ(out.fills[0].id, 2U);
    EXPECT_FALSE(out.fills[0].done);
    EXPECT_EQ(engine.resting_qty(Side::Sell, 101), 2);
}

// --- Priority ----------------------------------------------------------------

TEST(Engine, BetterPriceIsMatchedFirst) {
    Engine engine;
    run(engine, limit(1, Side::Sell, 103, 1));
    run(engine, limit(2, Side::Sell, 101, 1));
    run(engine, limit(3, Side::Sell, 102, 1));

    const Events out = run(engine, market(9, Side::Buy, 1));
    ASSERT_EQ(out.prints.size(), 1U);
    EXPECT_EQ(out.prints[0].price, 101);
    EXPECT_FALSE(engine.contains(2));
}

TEST(Engine, EarlierOrderAtTheSamePriceIsMatchedFirst) {
    Engine engine;
    run(engine, limit(5, Side::Sell, 101, 2));  // first
    run(engine, limit(4, Side::Sell, 101, 2));  // second, although its id is lower

    const Events out = run(engine, limit(9, Side::Buy, 101, 2));
    ASSERT_GE(out.fills.size(), 1U);
    EXPECT_EQ(out.fills[0].id, 5U);
    EXPECT_FALSE(engine.contains(5));
    EXPECT_TRUE(engine.contains(4));
}

TEST(Engine, HigherBidIsMatchedFirst) {
    Engine engine;
    run(engine, limit(1, Side::Buy, 98, 1));
    run(engine, limit(2, Side::Buy, 100, 1));
    run(engine, limit(3, Side::Buy, 99, 1));

    const Events out = run(engine, market(9, Side::Sell, 1));
    ASSERT_EQ(out.prints.size(), 1U);
    EXPECT_EQ(out.prints[0].price, 100);
}

// --- Cancel ------------------------------------------------------------------

TEST(Engine, CancelRemovesARestingOrder) {
    Engine engine = sample_book();
    const Events out = run(engine, cancel(10));

    ASSERT_EQ(out.fills.size(), 1U);
    EXPECT_EQ(out.fills[0].id, 10U);
    EXPECT_EQ(out.fills[0].qty, 0);
    EXPECT_TRUE(out.fills[0].done);
    EXPECT_FALSE(engine.contains(10));
    EXPECT_EQ(engine.best_bid(), 98);  // the stale key for 99 is skipped
}

TEST(Engine, CancelledOrderDoesNotTrade) {
    Engine engine;
    run(engine, limit(1, Side::Buy, 100, 5));
    run(engine, cancel(1));

    const Events out = run(engine, limit(2, Side::Sell, 100, 5));
    EXPECT_TRUE(out.prints.empty());
    EXPECT_EQ(engine.best_ask(), 100);
    EXPECT_FALSE(engine.best_bid());
}

TEST(Engine, CancelOfUnknownOrFilledOrderIsIgnored) {
    Engine engine = sample_book();

    EXPECT_TRUE(run(engine, cancel(999)).fills.empty());

    run(engine, limit(20, Side::Buy, 101, 3));  // fills id 2 completely
    EXPECT_TRUE(run(engine, cancel(2)).fills.empty());

    run(engine, cancel(10));
    EXPECT_TRUE(run(engine, cancel(10)).fills.empty());  // twice
}

TEST(Engine, CancelKeepsTheRestOfTheLevel) {
    Engine engine;
    run(engine, limit(1, Side::Sell, 101, 2));
    run(engine, limit(2, Side::Sell, 101, 3));
    run(engine, cancel(1));

    EXPECT_EQ(engine.resting_qty(Side::Sell, 101), 3);
    const Events out = run(engine, market(9, Side::Buy, 3));
    ASSERT_GE(out.fills.size(), 1U);
    EXPECT_EQ(out.fills[0].id, 2U);
}

// --- IOC and market ----------------------------------------------------------

TEST(Engine, IocTakesWhatItCanAndDropsTheRest) {
    Engine engine = sample_book();
    const Events out = run(engine, ioc(20, Side::Buy, 101, 10));

    ASSERT_EQ(out.prints.size(), 1U);
    EXPECT_EQ(out.prints[0].qty, 3);
    EXPECT_FALSE(engine.contains(20));
    EXPECT_FALSE(engine.best_bid() == 101);
    ASSERT_EQ(out.fills.size(), 2U);
    EXPECT_TRUE(out.fills[1].done);  // the incoming order is finished
}

TEST(Engine, IocThatCannotTradeIsReportedDone) {
    Engine engine = sample_book();
    const Events out = run(engine, ioc(20, Side::Buy, 100, 5));

    EXPECT_TRUE(out.prints.empty());
    ASSERT_EQ(out.fills.size(), 1U);
    EXPECT_EQ(out.fills[0].id, 20U);
    EXPECT_EQ(out.fills[0].qty, 0);
    EXPECT_TRUE(out.fills[0].done);
    EXPECT_EQ(engine.best_bid(), 99);
}

TEST(Engine, MarketSweepsSeveralLevels) {
    Engine engine = sample_book();
    const Events out = run(engine, market(20, Side::Buy, 6));  // 3 @ 101, 3 @ 102

    ASSERT_EQ(out.prints.size(), 2U);
    EXPECT_EQ(out.prints[0].price, 101);
    EXPECT_EQ(out.prints[1].price, 102);
    EXPECT_EQ(engine.resting_qty(Side::Sell, 102), 1);
}

TEST(Engine, MarketRemainderIsDroppedWhenTheBookRunsOut) {
    Engine engine = sample_book();
    const Events out = run(engine, market(20, Side::Buy, 100));  // only 7 on offer

    Quantity traded = 0;
    for (const Print& p : out.prints) {
        traded += p.qty;
    }
    EXPECT_EQ(traded, 7);
    EXPECT_FALSE(engine.contains(20));
    EXPECT_FALSE(engine.best_ask());
    EXPECT_EQ(engine.best_bid(), 99);  // nothing rested on the bid side
}

TEST(Engine, MarketOnEmptyBookTradesNothing) {
    Engine engine;
    const Events out = run(engine, market(1, Side::Sell, 5));

    EXPECT_TRUE(out.prints.empty());
    ASSERT_EQ(out.fills.size(), 1U);
    EXPECT_TRUE(out.fills[0].done);
    EXPECT_FALSE(engine.contains(1));
}

// --- Rejections --------------------------------------------------------------

TEST(Engine, ZeroOrNegativeQuantityIsRejected) {
    Engine engine;
    for (const Quantity qty : {Quantity{0}, Quantity{-3}}) {
        const Events out = run(engine, limit(1, Side::Buy, 100, qty));
        ASSERT_EQ(out.fills.size(), 1U);
        EXPECT_TRUE(out.fills[0].done);
        EXPECT_EQ(out.fills[0].qty, 0);
    }
    EXPECT_FALSE(engine.best_bid());
}

TEST(Engine, NonPositiveLimitPriceIsRejected) {
    Engine engine;
    const Events out = run(engine, limit(1, Side::Buy, 0, 5));

    ASSERT_EQ(out.fills.size(), 1U);
    EXPECT_TRUE(out.fills[0].done);
    EXPECT_FALSE(engine.contains(1));
}

TEST(Engine, IdOfARestingOrderCannotBeReused) {
    Engine engine = sample_book();
    const Events out = run(engine, limit(10, Side::Sell, 90, 5));  // 10 is a resting bid

    ASSERT_EQ(out.fills.size(), 1U);
    EXPECT_TRUE(out.prints.empty());
    EXPECT_EQ(engine.resting_qty(Side::Buy, 99), 5);  // untouched
}

TEST(Engine, IdCanBeReusedOnceTheOrderIsGone) {
    Engine engine;
    run(engine, limit(1, Side::Buy, 100, 1));
    run(engine, cancel(1));
    const Events out = run(engine, limit(1, Side::Buy, 101, 2));

    EXPECT_TRUE(out.fills.empty());
    EXPECT_EQ(engine.best_bid(), 101);  // not the stale key of the first order
}

// --- Against the reference book ----------------------------------------------
// Feeds the same random command stream to the engine and to sim::FakeBook, the
// plain reference, and compares what each reports and what rests afterwards.

namespace {

si::sim::Side to_sim(Side side) {
    return side == Side::Buy ? si::sim::Side::Buy : si::sim::Side::Sell;
}

si::sim::Command to_sim(const Command& c) {
    si::sim::CommandType type{};
    switch (c.type) {
        case CommandType::Limit:
            type = si::sim::CommandType::Limit;
            break;
        case CommandType::Ioc:
            type = si::sim::CommandType::Ioc;
            break;
        case CommandType::Market:
            type = si::sim::CommandType::Market;
            break;
        case CommandType::Cancel:
            type = si::sim::CommandType::Cancel;
            break;
    }
    return {type, c.id, to_sim(c.side), c.price, c.qty};
}

}  // namespace

TEST(EngineVsReference, RandomCommandStreamsAgree) {
    constexpr int kSeeds = 20;
    constexpr int kCommands = 2000;
    constexpr Price kLow = 95;
    constexpr Price kHigh = 105;

    for (int seed = 1; seed <= kSeeds; ++seed) {
        std::mt19937_64 rng(seed);
        auto pick = [&](std::int64_t lo, std::int64_t hi) {
            return std::uniform_int_distribution<std::int64_t>(lo, hi)(rng);
        };

        Engine engine;
        si::sim::FakeBook reference;
        OrderId next_id = 1;

        for (int i = 0; i < kCommands; ++i) {
            Command c;
            const int roll = static_cast<int>(pick(0, 99));
            c.side = pick(0, 1) == 0 ? Side::Buy : Side::Sell;
            c.qty = pick(1, 10);
            c.price = pick(kLow, kHigh);
            if (roll < 55) {
                c.type = CommandType::Limit;
                c.id = next_id++;
            } else if (roll < 70) {
                c.type = CommandType::Ioc;
                c.id = next_id++;
            } else if (roll < 80) {
                c.type = CommandType::Market;
                c.id = next_id++;
            } else {
                c.type = CommandType::Cancel;
                c.id = static_cast<OrderId>(pick(1, next_id));  // often already gone
            }

            Events got;
            engine.execute(c, got);
            si::sim::FakeBook::Events want;
            reference.execute(0, to_sim(c), want);

            ASSERT_EQ(got.fills.size(), want.fills.size()) << "seed " << seed << " command " << i;
            for (std::size_t k = 0; k < got.fills.size(); ++k) {
                const Fill& a = got.fills[k];
                const si::sim::Fill& b = want.fills[k];
                EXPECT_EQ(a.id, b.id) << "seed " << seed << " command " << i << " fill " << k;
                EXPECT_EQ(to_sim(a.side), b.side);
                EXPECT_EQ(a.price, b.price);
                EXPECT_EQ(a.qty, b.qty);
                EXPECT_EQ(a.done, b.done);
                EXPECT_EQ(a.maker, b.maker);
            }
            ASSERT_EQ(got.prints.size(), want.prints.size());
            for (std::size_t k = 0; k < got.prints.size(); ++k) {
                EXPECT_EQ(got.prints[k].price, want.prints[k].price);
                EXPECT_EQ(got.prints[k].qty, want.prints[k].qty);
                EXPECT_EQ(to_sim(got.prints[k].aggressor), want.prints[k].aggressor);
            }

            const si::sim::BookTop top = reference.top(0);
            EXPECT_EQ(engine.best_bid().value_or(0), top.bid) << "seed " << seed << " cmd " << i;
            EXPECT_EQ(engine.best_ask().value_or(0), top.ask) << "seed " << seed << " cmd " << i;
        }

        for (Price p = kLow; p <= kHigh; ++p) {
            EXPECT_EQ(engine.resting_qty(Side::Buy, p),
                      reference.resting_qty(si::sim::Side::Buy, p));
            EXPECT_EQ(engine.resting_qty(Side::Sell, p),
                      reference.resting_qty(si::sim::Side::Sell, p));
        }
    }
}
