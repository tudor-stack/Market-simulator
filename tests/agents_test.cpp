#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

#include "si/sim/agents/agent.hpp"
#include "si/sim/agents/fake_book.hpp"
#include "si/sim/event_queue.hpp"

namespace {

using namespace si::sim;

constexpr std::int64_t kMs = 1'000'000;

Command limit(OrderId id, Side side, std::int64_t price, std::int64_t qty) {
    return {CommandType::Limit, id, side, price, qty};
}

BookTop top(std::int64_t bid, std::int64_t ask) {
    return BookTop{.t = 0, .bid = bid, .bid_qty = 10, .ask = ask, .ask_qty = 10};
}

const Command* find(const Commands& out, CommandType type) {
    for (const Command& c : out) {
        if (c.type == type) {
            return &c;
        }
    }
    return nullptr;
}

// --- FakeBook ------------------------------------------------------------------

TEST(FakeBook, MatchesPriceThenTime) {
    FakeBook book;
    FakeBook::Events ev;
    book.execute(0, limit(1, Side::Sell, 101, 10), ev);
    book.execute(0, limit(2, Side::Sell, 101, 10), ev);
    book.execute(0, limit(3, Side::Sell, 100, 5), ev);
    ev.clear();

    book.execute(1, limit(4, Side::Buy, 101, 15), ev);
    ASSERT_EQ(ev.prints.size(), 2U);
    EXPECT_EQ(ev.prints[0].price, 100);
    EXPECT_EQ(ev.prints[0].qty, 5);
    EXPECT_EQ(ev.prints[1].price, 101);
    EXPECT_EQ(ev.prints[1].qty, 10);
    EXPECT_EQ(ev.prints[1].aggressor, Side::Buy);

    // Order 1 was first at 101 and is filled; order 2 is untouched
    EXPECT_FALSE(book.contains(1));
    EXPECT_TRUE(book.contains(2));
    EXPECT_EQ(book.resting_qty(Side::Sell, 101), 10);
    EXPECT_TRUE(ev.fills.back().done);
    EXPECT_EQ(ev.fills.back().id, 4U);
}

TEST(FakeBook, LimitRestsTheRemainder) {
    FakeBook book;
    FakeBook::Events ev;
    book.execute(0, limit(1, Side::Sell, 101, 5), ev);
    book.execute(0, limit(2, Side::Buy, 102, 20), ev);
    const BookTop t = book.top(0);
    EXPECT_EQ(t.bid, 102);
    EXPECT_EQ(t.bid_qty, 15);
    EXPECT_EQ(t.ask, 0);
    EXPECT_FALSE(ev.fills.back().done);
}

TEST(FakeBook, IocAndMarketDoNotRest) {
    FakeBook book;
    FakeBook::Events ev;
    book.execute(0, limit(1, Side::Sell, 101, 5), ev);
    book.execute(0, limit(2, Side::Sell, 103, 5), ev);
    book.execute(0, {CommandType::Ioc, 3, Side::Buy, 101, 20}, ev);
    EXPECT_TRUE(ev.fills.back().done);
    EXPECT_EQ(book.top(0).bid, 0);
    EXPECT_EQ(book.top(0).ask, 103);

    ev.clear();
    book.execute(0, {CommandType::Market, 4, Side::Buy, 0, 20}, ev);
    EXPECT_EQ(ev.prints.size(), 1U);
    EXPECT_EQ(book.top(0).ask, 0);
    EXPECT_EQ(book.top(0).bid, 0);

    // Nothing to trade against: one final empty report
    ev.clear();
    book.execute(0, {CommandType::Market, 5, Side::Sell, 0, 3}, ev);
    ASSERT_EQ(ev.fills.size(), 1U);
    EXPECT_EQ(ev.fills[0].qty, 0);
    EXPECT_TRUE(ev.fills[0].done);
}

TEST(FakeBook, CancelRemovesAndReports) {
    FakeBook book;
    FakeBook::Events ev;
    book.execute(0, limit(1, Side::Buy, 99, 5), ev);
    book.execute(0, {.type = CommandType::Cancel, .id = 1}, ev);
    EXPECT_FALSE(book.contains(1));
    EXPECT_EQ(book.top(0).bid, 0);
    EXPECT_TRUE(ev.fills.back().done);

    ev.clear();
    book.execute(0, {.type = CommandType::Cancel, .id = 42}, ev);
    EXPECT_TRUE(ev.fills.empty());
}

// --- Order ids -----------------------------------------------------------------

TEST(Agents, OrderIdsCarryTheAgent) {
    EXPECT_EQ(agent_of(make_order_id(7, 123)), 7U);
    EXPECT_NE(make_order_id(1, 0), make_order_id(0, 1));
}

TEST(Agents, MakeAgentPicksTheType) {
    const Rng rng(1, 1);
    const StrategyParams mm = MarketMakerParams{2, 100, 50, 1000, 0.0};
    const StrategyParams mom = MomentumParams{500, 0.3, Constant{1}};
    EXPECT_TRUE(std::holds_alternative<MarketMaker>(make_agent(mm, 0, rng, 100)));
    EXPECT_TRUE(std::holds_alternative<MomentumTrader>(make_agent(mom, 0, rng, 100)));
}

// --- NoiseTrader ---------------------------------------------------------------

NoiseParams noise_params(double market_prob, double depth) {
    return {.arrival_rate_per_sec = 10.0,
            .market_order_prob = market_prob,
            .size_dist = Constant{3},
            .depth_dist = Constant{depth}};
}

TEST(NoiseTrader, MarketOrdersWhenProbabilityIsOne) {
    NoiseTrader trader(0, Rng(1, 1), 100, noise_params(1.0, 0));
    Commands out;
    for (int i = 0; i < 50; ++i) {
        (void)trader.on_wakeup(i, out);
    }
    ASSERT_EQ(out.size(), 50U);
    for (const Command& c : out) {
        EXPECT_EQ(c.type, CommandType::Market);
        EXPECT_EQ(c.qty, 3);
    }
}

TEST(NoiseTrader, LimitOrdersBehindTheTouch) {
    NoiseTrader trader(0, Rng(2, 1), 100, noise_params(0.0, 2));
    Commands ignored;
    trader.on_book(top(99, 101), ignored);

    Commands out;
    for (int i = 0; i < 6; ++i) {
        (void)trader.on_wakeup(i, out);
    }
    for (const Command& c : out) {
        ASSERT_EQ(c.type, CommandType::Limit);
        EXPECT_EQ(c.price, c.side == Side::Buy ? 97 : 103);
    }
}

TEST(NoiseTrader, CancelsOldestPastTheLimit) {
    NoiseTrader trader(0, Rng(3, 1), 100, noise_params(0.0, 0));
    Commands out;
    for (std::size_t i = 0; i < NoiseTrader::kMaxResting; ++i) {
        (void)trader.on_wakeup(0, out);
    }
    const OrderId oldest = out.front().id;
    out.clear();
    (void)trader.on_wakeup(0, out);

    const Command* cancel = find(out, CommandType::Cancel);
    ASSERT_NE(cancel, nullptr);
    EXPECT_EQ(cancel->id, oldest);
    EXPECT_EQ(trader.resting(), NoiseTrader::kMaxResting);
}

TEST(NoiseTrader, ArrivalsArePoissonAtTheRate) {
    NoiseTrader trader(0, Rng(4, 1), 100, noise_params(1.0, 0));
    Commands out;
    std::int64_t t = trader.start(0);
    const int n = 20'000;
    for (int i = 0; i < n; ++i) {
        t = trader.on_wakeup(t, out);
    }
    const double mean_gap_sec = static_cast<double>(t) / 1e9 / n;
    EXPECT_NEAR(mean_gap_sec, 0.1, 0.003);
}

TEST(NoiseTrader, SameStreamSameOrders) {
    auto run = [](std::uint64_t stream) {
        NoiseParams p = noise_params(0.3, 0);
        p.size_dist = Lognormal{2.0, 0.5};
        p.depth_dist = Geometric{0.4};
        NoiseTrader trader(0, Rng(9, stream), 100, p);
        Commands out;
        std::int64_t t = trader.start(0);
        for (int i = 0; i < 200; ++i) {
            t = trader.on_wakeup(t, out);
        }
        std::vector<std::int64_t> flat;
        for (const Command& c : out) {
            flat.insert(flat.end(), {static_cast<std::int64_t>(c.type), c.price, c.qty});
        }
        flat.push_back(t);
        return flat;
    };
    EXPECT_EQ(run(1), run(1));
    EXPECT_NE(run(1), run(2));
}

// --- MarketMaker ---------------------------------------------------------------

MarketMakerParams mm_params(std::int64_t limit, double skew) {
    return {.half_spread_ticks = 2,
            .quote_size = 100,
            .refresh_ms = 50,
            .inventory_limit = limit,
            .skew_factor = skew};
}

TEST(MarketMaker, QuotesBothSidesAroundTheMid) {
    MarketMaker mm(0, Rng(1, 1), 100, mm_params(1000, 0.0));
    Commands out;
    EXPECT_EQ(mm.on_wakeup(0, out), 50 * kMs);
    ASSERT_EQ(out.size(), 2U);
    EXPECT_EQ(out[0].side, Side::Buy);
    EXPECT_EQ(out[0].price, 98);
    EXPECT_EQ(out[0].qty, 100);
    EXPECT_EQ(out[1].side, Side::Sell);
    EXPECT_EQ(out[1].price, 102);

    // Same mid, same prices: orders keep their queue position
    out.clear();
    mm.on_book(top(99, 101), out);
    (void)mm.on_wakeup(50 * kMs, out);
    EXPECT_TRUE(out.empty());
}

TEST(MarketMaker, RequotesWhenTheMidMoves) {
    MarketMaker mm(0, Rng(1, 1), 100, mm_params(1000, 0.0));
    Commands out;
    (void)mm.on_wakeup(0, out);
    const OrderId old_bid = mm.bid().id;
    out.clear();

    mm.on_book(top(100, 102), out);  // mid +1: below half spread
    EXPECT_TRUE(out.empty());

    mm.on_book(top(103, 105), out);  // mid +4
    ASSERT_EQ(out.size(), 4U);
    EXPECT_EQ(out[0].type, CommandType::Cancel);
    EXPECT_EQ(out[0].id, old_bid);
    EXPECT_EQ(mm.bid().price, 102);
    EXPECT_EQ(mm.ask().price, 106);
}

TEST(MarketMaker, SkewsAgainstInventory) {
    MarketMaker mm(0, Rng(1, 1), 100, mm_params(1000, 0.01));
    Commands out;
    (void)mm.on_wakeup(0, out);
    mm.on_fill({mm.bid().id, Side::Buy, 98, 100, true});  // long 100
    EXPECT_EQ(mm.inventory(), 100);

    out.clear();
    (void)mm.on_wakeup(50 * kMs, out);
    // center = 100 - 0.01 * 100 = 99
    EXPECT_EQ(mm.bid().price, 97);
    EXPECT_EQ(mm.ask().price, 101);
}

TEST(MarketMaker, StopsAddingPastTheInventoryLimit) {
    MarketMaker mm(0, Rng(1, 1), 100, mm_params(100, 0.0));
    Commands out;
    (void)mm.on_wakeup(0, out);
    mm.on_fill({mm.bid().id, Side::Buy, 98, 100, true});

    out.clear();
    (void)mm.on_wakeup(50 * kMs, out);
    EXPECT_EQ(mm.bid().id, 0U);
    EXPECT_NE(mm.ask().id, 0U);
    EXPECT_EQ(find(out, CommandType::Limit), nullptr);  // the ask was kept
}

// At a mid of 10,000 ticks, 1 bps is 1 tick
std::pair<std::int64_t, std::int64_t> quotes(double passthrough,
                                             double fee_bps,
                                             std::int64_t bid,
                                             std::int64_t ask) {
    MarketMakerParams params = mm_params(1000, 0.0);
    params.fee_passthrough = passthrough;
    MarketMaker mm(0, Rng(1, 1), 10'000, params, fee_bps);
    Commands out;
    mm.on_book(top(bid, ask), out);
    out.clear();
    (void)mm.on_wakeup(0, out);
    return {mm.bid().price, mm.ask().price};
}

TEST(MarketMaker, PassesTheMakerFeeOnToItsQuotes) {
    using Quotes = std::pair<std::int64_t, std::int64_t>;
    EXPECT_EQ(quotes(1, 0, 9'999, 10'001), Quotes(9'998, 10'002));
    EXPECT_EQ(quotes(1, -1, 9'999, 10'001), Quotes(9'999, 10'001));    // rebate: closer
    EXPECT_EQ(quotes(1, 3, 9'999, 10'001), Quotes(9'995, 10'005));     // fee: further
    EXPECT_EQ(quotes(0.5, 2, 9'999, 10'001), Quotes(9'997, 10'003));   // half of it
    EXPECT_EQ(quotes(0, 3, 9'999, 10'001), Quotes(9'998, 10'002));     // ignored
    EXPECT_EQ(quotes(1, 0.4, 9'999, 10'001), Quotes(9'997, 10'003));   // both rounded away
    EXPECT_EQ(quotes(1, -0.4, 9'999, 10'001), Quotes(9'998, 10'002));  // from the center
}

TEST(MarketMaker, QuotesNeverMeetHoweverLargeTheRebate) {
    using Quotes = std::pair<std::int64_t, std::int64_t>;
    EXPECT_EQ(quotes(1, -10, 9'999, 10'001), Quotes(9'999, 10'001));
    EXPECT_EQ(quotes(1, -10, 10'000, 10'001), Quotes(10'000, 10'001));  // mid between two ticks
}

// --- InformedTrader ------------------------------------------------------------

InformedParams informed_params(double aggression) {
    return {.signal_noise = 0.0,
            .signal_delay_ms = 100,
            .threshold_ticks = 3,
            .aggression = aggression};
}

TEST(InformedTrader, CrossesWhenTheEdgeIsLargeEnough) {
    InformedTrader trader(0, Rng(1, 1), 100, informed_params(1.0));
    EXPECT_EQ(trader.signal_delay_ns(), 100 * kMs);
    Commands out;
    trader.on_book(top(99, 101), out);
    trader.on_signal(103.0, out);  // edge 2 < 3
    EXPECT_TRUE(out.empty());

    trader.on_signal(105.0, out);  // edge 4
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].type, CommandType::Ioc);
    EXPECT_EQ(out[0].side, Side::Buy);
    EXPECT_EQ(out[0].price, 101);
    EXPECT_EQ(out[0].qty, 4);

    // One IOC in flight at a time
    trader.on_book(top(99, 101), out);
    EXPECT_EQ(out.size(), 1U);

    trader.on_fill({out[0].id, Side::Buy, 101, 4, true});
    trader.on_book(top(99, 101), out);
    EXPECT_EQ(out.size(), 2U);
}

TEST(InformedTrader, SellsWhenValueIsBelowTheBid) {
    InformedTrader trader(0, Rng(1, 1), 100, informed_params(1.0));
    Commands out;
    trader.on_book(top(99, 101), out);
    trader.on_signal(95.0, out);
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].side, Side::Sell);
    EXPECT_EQ(out[0].price, 99);
    EXPECT_EQ(out[0].qty, 4);
}

TEST(InformedTrader, RestsInsideTheSpreadAndCancelsWhenTheEdgeIsGone) {
    InformedTrader trader(0, Rng(1, 1), 100, informed_params(0.0));
    Commands out;
    trader.on_book(top(99, 103), out);
    trader.on_signal(107.0, out);  // edge 4 over the ask
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].type, CommandType::Limit);
    EXPECT_EQ(out[0].price, 100);

    // Its own order is now the bid: no repricing against itself
    trader.on_book(top(100, 103), out);
    EXPECT_EQ(out.size(), 1U);

    trader.on_signal(101.0, out);
    ASSERT_EQ(out.size(), 2U);
    EXPECT_EQ(out[1].type, CommandType::Cancel);
    EXPECT_EQ(out[1].id, out[0].id);
}

InformedTrader limited_trader(double aggression, std::int64_t limit) {
    InformedParams params = informed_params(aggression);
    params.inventory_limit = limit;
    return {0, Rng(1, 1), 100, params};
}

TEST(InformedTrader, StopsAtTheInventoryLimitButTradesBack) {
    InformedTrader trader = limited_trader(1.0, 6);
    Commands out;
    trader.on_book(top(99, 101), out);
    trader.on_signal(105.0, out);  // edge 4
    ASSERT_EQ(out.size(), 1U);
    trader.on_fill({out[0].id, Side::Buy, 101, 4, true});

    trader.on_signal(105.0, out);  // room for 2 of 4
    ASSERT_EQ(out.size(), 2U);
    EXPECT_EQ(out[1].qty, 2);
    trader.on_fill({out[1].id, Side::Buy, 101, 2, true});

    trader.on_signal(105.0, out);  // long 6: nothing more
    EXPECT_EQ(out.size(), 2U);

    trader.on_signal(90.0, out);  // edge 9 the other way, from +6 to -3
    ASSERT_EQ(out.size(), 3U);
    EXPECT_EQ(out[2].side, Side::Sell);
    EXPECT_EQ(out[2].qty, 9);
}

TEST(InformedTrader, CountsOrdersThatMayStillFill) {
    InformedTrader trader = limited_trader(0.0, 5);
    Commands out;
    trader.on_book(top(99, 103), out);
    trader.on_signal(107.0, out);  // edge 4: rests 4 at 100
    ASSERT_EQ(out.size(), 1U);

    // The bid moves past it: cancel and requote. Until the book confirms the
    // cancel those 4 can still fill, so only 1 more fits
    trader.on_book(top(101, 103), out);
    ASSERT_EQ(out.size(), 3U);
    EXPECT_EQ(out[1].type, CommandType::Cancel);
    EXPECT_EQ(out[2].qty, 1);

    // Both end, the first after 1 lot was filled: long 1, room for 4 again
    trader.on_fill({out[0].id, Side::Buy, 100, 1, false});
    trader.on_fill({out[0].id, Side::Buy, 0, 0, true});
    trader.on_fill({out[2].id, Side::Buy, 0, 0, true});
    trader.on_book(top(101, 103), out);
    ASSERT_EQ(out.size(), 4U);
    EXPECT_EQ(out[3].qty, 4);
    EXPECT_EQ(trader.inventory(), 1);
}

TEST(InformedTrader, NoiseMovesTheEstimate) {
    InformedParams p = informed_params(1.0);
    p.signal_noise = 2.0;
    InformedTrader trader(0, Rng(5, 1), 100, p);
    Commands out;
    double sum = 0.0;
    double sum_sq = 0.0;
    const int n = 20'000;
    for (int i = 0; i < n; ++i) {
        trader.on_signal(100.0, out);
        sum += trader.estimate() - 100.0;
        sum_sq += (trader.estimate() - 100.0) * (trader.estimate() - 100.0);
    }
    EXPECT_NEAR(sum / n, 0.0, 0.05);
    EXPECT_NEAR(std::sqrt(sum_sq / n), 2.0, 0.05);
}

// --- MomentumTrader ------------------------------------------------------------

TEST(MomentumTrader, FollowsSignedFlowInTheWindow) {
    MomentumTrader trader(0, Rng(1, 1), 100, {500, 1.0, Constant{2}});
    EXPECT_EQ(trader.start(0), 500 * kMs);

    trader.on_print({100 * kMs, 101, 10, Side::Buy});
    trader.on_print({200 * kMs, 100, 3, Side::Sell});
    Commands out;
    EXPECT_EQ(trader.on_wakeup(500 * kMs, out), 1000 * kMs);
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].type, CommandType::Market);
    EXPECT_EQ(out[0].side, Side::Buy);
    EXPECT_EQ(out[0].qty, 2);

    // Both prints are now older than the lookback
    out.clear();
    (void)trader.on_wakeup(1000 * kMs, out);
    EXPECT_TRUE(out.empty());

    trader.on_print({1200 * kMs, 99, 8, Side::Sell});
    (void)trader.on_wakeup(1500 * kMs, out);
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].side, Side::Sell);
}

TEST(MomentumTrader, NoOrderWithoutAggression) {
    MomentumTrader trader(0, Rng(1, 1), 100, {500, 0.0, Constant{2}});
    trader.on_print({100 * kMs, 101, 10, Side::Buy});
    Commands out;
    (void)trader.on_wakeup(500 * kMs, out);
    EXPECT_TRUE(out.empty());
}

// --- All four on the fake book -------------------------------------------------

// A zero-latency loop: commands hit the book when they are sent, and every
// agent sees every book update. Enough to check the agents interact sanely.
struct Market {
    struct Wake {
        std::uint32_t agent;
        bool signal;
    };

    std::vector<Agent> agents;
    FakeBook book;
    EventQueue<Wake> queue;
    double value;
    std::int64_t trades = 0;

    void send(std::int64_t now, Commands& pending) {
        FakeBook::Events ev;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            ASSERT_LT(pending.size(), 100'000U) << "agents keep reacting to each other";
            ev.clear();
            book.execute(now, pending[i], ev);
            for (const Fill& f : ev.fills) {
                on_fill(agents[agent_of(f.id)], f);
            }
            for (const Print& p : ev.prints) {
                ++trades;
                for (Agent& a : agents) {
                    on_print(a, p);
                }
            }
            const BookTop t = book.top(now);
            for (Agent& a : agents) {
                on_book(a, t, pending);
            }
        }
        pending.clear();
    }

    void run(std::int64_t horizon) {
        for (std::uint32_t i = 0; i < agents.size(); ++i) {
            if (const std::int64_t t = start(agents[i], 0); t != kNever) {
                queue.push(t, {i, false});
            }
            if (std::holds_alternative<InformedTrader>(agents[i])) {
                queue.push(0, {i, true});
            }
        }
        Commands pending;
        while (!queue.empty() && queue.next_time() <= horizon) {
            const auto ev = queue.pop();
            Agent& a = agents[ev.payload.agent];
            if (ev.payload.signal) {
                on_signal(a, value, pending);
                queue.push(ev.time_ns + 100 * kMs, ev.payload);
            } else if (const std::int64_t next = on_wakeup(a, ev.time_ns, pending);
                       next != kNever) {
                queue.push(next, ev.payload);
            }
            send(ev.time_ns, pending);
        }
    }
};

Market make_market(std::uint64_t seed, double value, int informed = 2) {
    Market m{.value = value};
    std::uint32_t index = 0;
    auto add = [&](std::uint64_t population, int count, const StrategyParams& p) {
        for (int i = 0; i < count; ++i) {
            m.agents.push_back(make_agent(p, index++, Rng(seed, agent_stream(population, i)), 100));
        }
    };
    add(0,
        10,
        NoiseParams{.arrival_rate_per_sec = 5.0,
                    .market_order_prob = 0.3,
                    .size_dist = Lognormal{2.0, 0.5},
                    .depth_dist = Geometric{0.4}});
    add(1, 2, MarketMakerParams{1, 20, 50, 500, 0.01});
    add(2,
        informed,
        InformedParams{
            .signal_noise = 0.5, .signal_delay_ms = 100, .threshold_ticks = 1, .aggression = 0.5});
    add(3, 2, MomentumParams{500, 0.3, Constant{3}});
    return m;
}

TEST(AgentsOnFakeBook, InformedFlowPullsPriceToValue) {
    // Price starts at 100, V is 110
    Market with = make_market(42, 110.0);
    with.run(60'000 * kMs);
    const BookTop t = with.book.top(0);
    ASSERT_TRUE(t.two_sided());
    EXPECT_GT(with.trades, 1000);
    EXPECT_NEAR(t.mid(), 110.0, 3.0);

    // Without informed traders nothing knows V: price wanders around 100
    Market without = make_market(42, 110.0, 0);
    without.run(60'000 * kMs);
    EXPECT_GT(std::abs(without.book.top(0).mid() - 110.0), 5.0);
}

TEST(AgentsOnFakeBook, SameSeedSameRun) {
    Market a = make_market(7, 105.0);
    Market b = make_market(7, 105.0);
    a.run(10'000 * kMs);
    b.run(10'000 * kMs);
    EXPECT_EQ(a.trades, b.trades);
    EXPECT_EQ(a.book.top(0).bid, b.book.top(0).bid);
    EXPECT_EQ(a.book.top(0).ask, b.book.top(0).ask);
    for (std::size_t i = 0; i < a.agents.size(); ++i) {
        EXPECT_EQ(inventory(a.agents[i]), inventory(b.agents[i]));
    }
}

}  // namespace
