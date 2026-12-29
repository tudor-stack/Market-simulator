#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

#include "si/bench/flow_tape.hpp"
#include "si/bench/replay.hpp"
#include "si/gateway/market_simulation.hpp"
#include "si/sim/agents/fake_book.hpp"
#include "si/sim/fundamental.hpp"
#include "si/sim/rng.hpp"

namespace {

using namespace si::gateway;
namespace sim = si::sim;

constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kSec = 1'000 * kMs;

sim::Distribution latency_ns(double median) {
    return sim::Lognormal::from_median(median, 0.5);
}

Population population(AgentType type, std::int64_t count, const sim::StrategyParams& params) {
    return Population{type, count, latency_ns(200'000), latency_ns(100'000), params};
}

SimConfig make_config(std::uint64_t seed, std::int64_t horizon_sec = 20) {
    SimConfig c;
    c.seed = seed;
    c.horizon_ns = horizon_sec * kSec;
    c.base_interval_ns = 100 * kMs;
    c.instrument = {1, 10'000, 1, 5'000};
    c.fundamental = {0.0002, 0.2, 10.0};
    c.rules = {Allocation::PriceTime, -0.2, 0.5, true, 50, SelfTradePrevention::None};
    c.populations = {
        population(AgentType::Noise,
                   20,
                   sim::NoiseParams{5.0, 0.3, sim::Lognormal{3.0, 0.8}, sim::Geometric{0.4}}),
        population(AgentType::MarketMaker, 2, sim::MarketMakerParams{2, 50, 50, 1'000, 0.002}),
        population(AgentType::Informed, 2, sim::InformedParams{0.3, 100, 3, 0.5}),
        population(AgentType::Momentum, 2, sim::MomentumParams{500, 0.3, sim::Lognormal{2.0, 0.5}}),
    };
    return c;
}

struct RunResult {
    std::vector<Bucket> buckets;
    std::vector<EngineCounters> counters;
    SimSummary summary;
};

RunResult run(const SimConfig& config) {
    MarketSimulation simulation(config);
    RunResult r;
    while (!simulation.done()) {
        r.buckets.push_back(simulation.next_bucket());
        r.counters.push_back(simulation.counters());
    }
    r.summary = simulation.summary();
    return r;
}

bool same_buckets(const std::vector<Bucket>& a, const std::vector<Bucket>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Bucket& x, const Bucket& y) {
        return x.t == y.t && x.open == y.open && x.high == y.high && x.low == y.low &&
               x.close == y.close && x.volume == y.volume && x.trades == y.trades &&
               x.mid == y.mid && x.fundamental == y.fundamental &&
               x.spread_ticks == y.spread_ticks && x.depth_bid == y.depth_bid &&
               x.depth_ask == y.depth_ask && x.imbalance == y.imbalance;
    });
}

// --- Building blocks -----------------------------------------------------------

TEST(OrderedChannel, MessagesNeverOvertake) {
    OrderedChannel channel;
    EXPECT_EQ(channel.arrival(0, 500), 500);
    EXPECT_EQ(channel.arrival(10, 100), 500);  // would arrive at 110: waits for the first
    EXPECT_EQ(channel.arrival(600, 50), 650);
}

TEST(Inbox, FirstInFirstOutWhateverTheMix) {
    Inbox<int> inbox;
    sim::Rng rng(3);
    int pushed = 0;
    int popped = 0;
    EXPECT_TRUE(inbox.empty());
    for (int i = 0; i < 10'000; ++i) {
        // Fills up in the first half, empties in the second
        if (rng.bernoulli(i < 5'000 ? 0.6 : 0.4)) {
            inbox.push(pushed++);
        } else if (!inbox.empty()) {
            ASSERT_EQ(inbox.front(), popped++);
            inbox.pop();
        }
        ASSERT_EQ(inbox.empty(), pushed == popped);
    }
    EXPECT_GT(popped, 3'000);
}

TEST(FundamentalTape, LooksBackWithinTheWindow) {
    const sim::FundamentalParams params{.initial_ticks = 10'000,
                                        .volatility_per_sec = 0.001,
                                        .jump_rate_per_sec = 1.0,
                                        .jump_size_ticks = 5};
    FundamentalTape tape(params, 7, 100 * kMs);
    sim::FundamentalProcess reference(params, 7);

    tape.advance(2 * kSec);
    for (std::int64_t back = 0; back <= 100 * kMs; back += 7 * kMs) {
        const std::int64_t t = 2 * kSec - 100 * kMs + back;
        sim::FundamentalProcess fresh(params, 7);
        EXPECT_DOUBLE_EQ(tape.at(t), fresh.value_at(t)) << t;
    }
    // Before the window: the oldest value kept
    EXPECT_DOUBLE_EQ(tape.at(0), tape.at(2 * kSec - 100 * kMs));
    EXPECT_DOUBLE_EQ(tape.at(2 * kSec), reference.value_at(2 * kSec));
}

// --- The loop ------------------------------------------------------------------

TEST(MarketSimulation, SameSeedSameRun) {
    const RunResult a = run(make_config(3));
    const RunResult b = run(make_config(3));
    ASSERT_EQ(a.buckets.size(), 200U);
    EXPECT_TRUE(same_buckets(a.buckets, b.buckets));
    EXPECT_EQ(a.counters.back().total(), b.counters.back().total());
    EXPECT_EQ(a.summary.market_quality.median_time_to_fill_ns,
              b.summary.market_quality.median_time_to_fill_ns);
    for (std::size_t p = 0; p < a.summary.agents.size(); ++p) {
        EXPECT_EQ(a.summary.agents[p].pnl_total, b.summary.agents[p].pnl_total);
    }

    const RunResult c = run(make_config(4));
    EXPECT_FALSE(same_buckets(a.buckets, c.buckets));
}

TEST(MarketSimulation, MakerFeeMovesTheSpreadOnlyWhenPassedOn) {
    const auto with = [](double passthrough, double maker_fee_bps) {
        SimConfig config = make_config(42, 60);
        config.fundamental.jump_rate_per_sec = 0;
        config.rules.maker_fee_bps = maker_fee_bps;
        config.rules.taker_fee_bps = 5;
        std::get<sim::MarketMakerParams>(config.populations[1].params).fee_passthrough =
            passthrough;
        return run(config);
    };
    const auto spread = [&](double fee) {
        return with(1, fee).summary.market_quality.time_weighted_spread_ticks;
    };
    const double rebate = spread(-1);
    const double free = spread(0);
    const double fee = spread(2);
    EXPECT_LT(rebate, free - 0.2);
    EXPECT_GT(fee, free + 0.2);

    // Not passed on, the fee changes who pays whom but not the market
    EXPECT_TRUE(same_buckets(with(0, -1).buckets, with(0, 2).buckets));
}

TEST(MarketSimulation, OrdersReachTheBookAfterTheOrderLatency) {
    SimConfig config = make_config(1, 60);
    // Only market makers; they quote at t = 0
    config.populations = {Population{AgentType::MarketMaker,
                                     1,
                                     sim::Constant{0},
                                     sim::Constant{250.0 * kMs},
                                     sim::MarketMakerParams{2, 50, 10'000, 1'000, 0.0}}};
    MarketSimulation simulation(config);
    (void)simulation.next_bucket();  // [0, 100 ms)
    (void)simulation.next_bucket();  // [100, 200 ms)
    EXPECT_EQ(simulation.counters().orders, 0);
    const Bucket third = simulation.next_bucket();  // [200, 300 ms)
    EXPECT_EQ(simulation.counters().orders, 2);
    EXPECT_EQ(third.spread_ticks, 4);
}

TEST(MarketSimulation, StopsInsideABucket) {
    MarketSimulation simulation(make_config(1));
    int asked = 0;
    EXPECT_FALSE(simulation.next_bucket([&] { return ++asked == 50; }).has_value());
    EXPECT_EQ(asked, 50);
    EXPECT_FALSE(simulation.done());
}

// Every market maker hears about every quote of all the others
TEST(MarketSimulation, ThrowsBeforeMemoryRunsOut) {
    SimConfig config = make_config(1);
    config.populations[1].count = 20'000;
    MarketSimulation simulation(config);
    EXPECT_THROW(
        {
            while (!simulation.done()) {
                (void)simulation.next_bucket();
            }
        },
        std::runtime_error);
}

TEST(MarketSimulation, ResultsAreConsistent) {
    const RunResult r = run(make_config(11, 60));
    ASSERT_EQ(r.buckets.size(), 600U);

    std::int64_t trades = 0;
    std::int64_t volume = 0;
    double squared_error = 0.0;
    for (const Bucket& b : r.buckets) {
        EXPECT_LE(b.low, std::min(b.open, b.close));
        EXPECT_GE(b.high, std::max(b.open, b.close));
        EXPECT_GE(b.spread_ticks, 0);
        EXPECT_GE(b.imbalance, -1.0);
        EXPECT_LE(b.imbalance, 1.0);
        trades += b.trades;
        volume += b.volume;
        const auto error = static_cast<double>(b.mid - b.fundamental);
        squared_error += error * error;
    }
    EXPECT_GT(trades, 1'000);
    EXPECT_EQ(r.counters.back().trades, trades);

    const MarketQuality& q = r.summary.market_quality;
    // Same samples; the buckets carry V rounded to a tick
    EXPECT_NEAR(q.price_efficiency_rmse, std::sqrt(squared_error / 600.0), 0.5);
    EXPECT_LT(q.price_efficiency_rmse, 10.0);  // informed traders keep price near V
    EXPECT_GT(q.time_weighted_spread_ticks, 0.0);
    EXPECT_GE(q.fill_ratio, 0.0);
    EXPECT_LE(q.fill_ratio, 1.0);
    EXPECT_GT(q.median_time_to_fill_ns, 0);

    // Every trade has a buyer and a seller
    std::int64_t agent_volume = 0;
    double pnl = 0.0;
    double fees = 0.0;
    ASSERT_EQ(r.summary.agents.size(), 4U);
    for (const AgentStats& a : r.summary.agents) {
        agent_volume += a.volume;
        pnl += a.pnl_total;
        fees += a.fees_paid;
        EXPECT_LE(a.pnl_p5, a.pnl_p95);
    }
    EXPECT_EQ(agent_volume, 2 * volume);

    // Trading is zero-sum before fees: what one side gains the other loses
    EXPECT_NEAR(pnl + fees, 0.0, 1e-6 * static_cast<double>(volume) * 10'000.0);

    // Market makers earn the spread net of adverse selection; their rebate is negative fees
    EXPECT_LT(r.summary.agents[1].fees_paid, 0.0);
}

std::int64_t samples(const LatencyHistogram& h) {
    std::int64_t n = 0;
    for (const std::int64_t c : h.buckets) {
        n += c;
    }
    return n;
}

// --- Burn-in ---------------------------------------------------------------------

// Nothing may change in the market itself: 10 s of burn-in and 20 s of run are
// the last 20 s of a 30 s run
TEST(BurnIn, GivesTheRestOfALongerRun) {
    constexpr std::int64_t kBurnIn = 10 * kSec;
    SimConfig config = make_config(9, 20);
    config.burn_in_ns = kBurnIn;
    const RunResult burned = run(config);
    const RunResult whole = run(make_config(9, 30));

    const auto skipped = static_cast<std::ptrdiff_t>(kBurnIn / config.base_interval_ns);
    ASSERT_EQ(burned.buckets.size(), 200U);
    std::vector<Bucket> rest(whole.buckets.begin() + skipped, whole.buckets.end());
    for (Bucket& b : rest) {
        b.t -= kBurnIn;  // times start at 0 after the burn-in
    }
    EXPECT_EQ(burned.buckets.front().t, 0);
    EXPECT_TRUE(same_buckets(burned.buckets, rest));

    const EngineCounters& before = whole.counters[static_cast<std::size_t>(skipped) - 1];
    const EngineCounters& all = whole.counters.back();
    const EngineCounters& counted = burned.counters.back();
    EXPECT_GT(before.total(), 0);
    EXPECT_EQ(counted.orders, all.orders - before.orders);
    EXPECT_EQ(counted.cancels, all.cancels - before.cancels);
    EXPECT_EQ(counted.trades, all.trades - before.trades);
    EXPECT_EQ(samples(burned.summary.latency.overall), counted.total());
}

// The point of it: without one the book starts empty
TEST(BurnIn, FirstBucketHasATwoSidedBook) {
    SimConfig config = make_config(10);
    // Slow enough that nobody has quoted by the end of the first bucket
    for (Population& p : config.populations) {
        p.order_latency = sim::Constant{150'000'000.0};
    }
    const Bucket cold = run(config).buckets.front();
    EXPECT_EQ(cold.depth_bid, 0);
    EXPECT_EQ(cold.depth_ask, 0);

    config.burn_in_ns = 5 * kSec;
    const Bucket warm = run(config).buckets.front();
    EXPECT_GT(warm.depth_bid, 0);
    EXPECT_GT(warm.depth_ask, 0);
    EXPECT_GT(warm.spread_ticks, 0);
}

TEST(BurnIn, AgentStatsCountOnlyWhatFollows) {
    SimConfig config = make_config(11);
    config.burn_in_ns = 10 * kSec;
    const RunResult r = run(config);

    std::int64_t market_volume = 0;
    std::int64_t trades = 0;
    for (const Bucket& b : r.buckets) {
        market_volume += b.volume;
        trades += b.trades;
    }
    EXPECT_EQ(r.counters.back().trades, trades);

    std::int64_t volume = 0;
    double pnl = 0.0;
    double fees = 0.0;
    double largest = 0.0;
    for (const AgentStats& a : r.summary.agents) {
        volume += a.volume;
        pnl += a.pnl_total;
        fees += a.fees_paid;
        largest = std::max(largest, std::abs(a.pnl_total));
        EXPECT_LE(a.fill_ratio, 1.0);
    }
    EXPECT_EQ(volume, 2 * market_volume);
    // Positions from the burn-in would break this: one side's cash is gone
    EXPECT_NEAR(pnl + fees, 0.0, 1e-9 * std::max(1.0, largest) + 1e-3);
}

TEST(BurnIn, MarketQualityStartsAfterIt) {
    SimConfig config = make_config(14);
    config.burn_in_ns = 10 * kSec;
    const RunResult r = run(config);

    double sum = 0.0;
    double squares = 0.0;
    for (std::size_t i = 1; i < r.buckets.size(); ++i) {
        const double x = std::log(static_cast<double>(r.buckets[i].mid) /
                                  static_cast<double>(r.buckets[i - 1].mid));
        sum += x;
        squares += x * x;
    }
    const auto n = static_cast<double>(r.buckets.size() - 1);
    const double variance = (squares - sum * sum / n) / (n - 1.0);
    EXPECT_NEAR(r.summary.market_quality.realized_volatility, std::sqrt(variance), 1e-9);
}

// Works out the order statistics again from the recorded commands
TEST(BurnIn, OrderStatsMatchTheTape) {
    SimConfig config = make_config(15);
    config.burn_in_ns = 10 * kSec;
    const std::int64_t end = config.burn_in_ns + config.horizon_ns;
    const auto path = std::filesystem::temp_directory_path() / "si_burn_in_test.tape";
    MarketSimulation simulation(config);
    si::bench::FlowTapeWriter writer(path, config.seed, 0);
    simulation.record_to(&writer);
    while (!simulation.done()) {
        simulation.next_bucket();
    }
    writer.finish();
    const SimSummary summary = simulation.summary();
    const si::bench::FlowTape tape = si::bench::read_flow_tape(path);
    std::filesystem::remove(path);

    struct Measured {
        std::int64_t t;
        sim::Fill fill;
    };
    std::vector<std::pair<std::int64_t, double>> mids;  // every two-sided book
    std::vector<Measured> fills;                        // after the burn-in
    std::map<sim::OrderId, std::int64_t> open;          // unfilled limits sent after it
    std::vector<std::int64_t> times_to_fill;
    std::int64_t sent = 0;
    sim::FakeBook book;
    sim::FakeBook::Events events;
    for (const auto& [t, command] : tape.records) {
        const bool measured = t >= config.burn_in_ns;
        if (measured && command.type == sim::CommandType::Limit) {
            ++sent;
            open[command.id] = t;
        }
        events.clear();
        book.execute(t, command, events);
        for (const sim::Fill& fill : events.fills) {
            if (measured && fill.qty > 0) {
                fills.push_back({t, fill});
                if (const auto it = open.find(fill.id); it != open.end()) {
                    times_to_fill.push_back(t - it->second);
                    open.erase(it);
                }
            }
        }
        if (const sim::BookTop top = book.top(t); top.two_sided()) {
            mids.emplace_back(t, top.mid());
        }
    }

    ASSERT_FALSE(times_to_fill.empty());
    EXPECT_DOUBLE_EQ(summary.market_quality.fill_ratio,
                     static_cast<double>(times_to_fill.size()) / static_cast<double>(sent));
    std::ranges::sort(times_to_fill);
    EXPECT_EQ(summary.market_quality.median_time_to_fill_ns,
              times_to_fill[times_to_fill.size() / 2]);

    std::uint32_t first = 0;  // index of the population's first agent
    for (const AgentStats& stats : summary.agents) {
        const auto last = first + static_cast<std::uint32_t>(stats.count);
        double sum = 0.0;
        double qty = 0.0;
        for (const auto& [t, fill] : fills) {
            const std::uint32_t owner = sim::agent_of(fill.id);
            if (owner < first || owner >= last || t + kSec > end) {
                continue;
            }
            const auto after = std::ranges::upper_bound(
                mids, t + kSec, {}, &std::pair<std::int64_t, double>::first);
            const auto q = static_cast<double>(fill.qty);
            sum += q * sim::sign(fill.side) *
                   (std::prev(after)->second - static_cast<double>(fill.price));
            qty += q;
        }
        ASSERT_GT(qty, 0.0);
        EXPECT_NEAR(stats.markout_1s_ticks, sum / qty, 1e-9);
        first = last;
    }
}

// Shorter than a bucket, and not a multiple of one
TEST(BurnIn, CanHaveAnyLength) {
    for (const std::int64_t length : {std::int64_t{1}, 30 * kMs, 1'234 * kMs + 567}) {
        SimConfig config = make_config(12, 5);
        config.burn_in_ns = length;
        const RunResult r = run(config);
        ASSERT_EQ(r.buckets.size(), 50U);
        EXPECT_EQ(r.buckets.front().t, 0);
        EXPECT_EQ(r.buckets.back().t, 4'900 * kMs);
    }
}

TEST(BurnIn, StopsWhenAskedAndReportsProgress) {
    SimConfig config = make_config(13);
    config.burn_in_ns = 10 * kSec;
    MarketSimulation simulation(config);
    const auto go_on = [] { return false; };
    EXPECT_TRUE(simulation.in_burn_in());
    EXPECT_EQ(simulation.burn_in_done(), 0.0);
    for (int i = 0; i < 50; ++i) {
        ASSERT_TRUE(simulation.burn_in_step(go_on));
    }
    EXPECT_DOUBLE_EQ(simulation.burn_in_done(), 0.5);
    EXPECT_FALSE(simulation.burn_in_step([] { return true; }));

    MarketSimulation other(config);
    EXPECT_FALSE(other.next_bucket([] { return true; }).has_value());
    EXPECT_TRUE(other.in_burn_in());
}

TEST(MarketSimulation, MeasuresEveryBookCommand) {
    const RunResult r = run(make_config(5));
    const EngineLatency& l = r.summary.latency;
    const EngineCounters& c = r.counters.back();

    // Every command is in the overall histogram and in exactly one per-type one
    EXPECT_EQ(samples(l.overall), c.total());
    EXPECT_EQ(samples(l.cancel), c.cancels);
    EXPECT_EQ(samples(l.limit_resting) + samples(l.limit_crossing), c.orders);
    EXPECT_GT(samples(l.limit_resting), 0);
    EXPECT_GT(samples(l.limit_crossing), 0);

    for (const LatencyHistogram* h : {&l.overall, &l.limit_resting, &l.limit_crossing, &l.cancel}) {
        EXPECT_EQ(h->buckets.size(), 40U);
        EXPECT_GT(h->bucket_width_ns, 0);
        EXPECT_LE(h->p50, h->p90);
        EXPECT_LE(h->p90, h->p99);
        EXPECT_LE(h->p99, h->p999);
        EXPECT_LE(h->p999, h->max);
        // The chart reaches past p99
        EXPECT_GE(h->bucket_width_ns * 40, h->p99);
    }

    // No modifies yet: nothing measured
    EXPECT_TRUE(l.modify.buckets.empty());
    EXPECT_EQ(l.modify.p50, 0);
    EXPECT_GT(r.summary.engine_ns, 0);
}

// The tape is the whole input of the book: replayed on an empty one, without
// agents, it gives the trades of the run
// Positions as the book sees them, fill by fill, so orders and fills that are
// still on their way to or from the trader count
TEST(MarketSimulation, InformedTradersStayWithinTheirInventoryLimit) {
    const auto largest_position = [](std::int64_t limit) {
        SimConfig config = make_config(8);
        constexpr std::size_t kInformed = 2;
        std::get<sim::InformedParams>(config.populations[kInformed].params).inventory_limit = limit;
        std::uint32_t first = 0;
        for (std::size_t p = 0; p < kInformed; ++p) {
            first += static_cast<std::uint32_t>(config.populations[p].count);
        }
        const auto end = first + static_cast<std::uint32_t>(config.populations[kInformed].count);

        const auto path = std::filesystem::temp_directory_path() / "si_inventory_test.tape";
        MarketSimulation simulation(config);
        si::bench::FlowTapeWriter writer(path, config.seed, 1);
        simulation.record_to(&writer);
        while (!simulation.done()) {
            (void)simulation.next_bucket();
        }
        writer.finish();
        const si::bench::FlowTape tape = si::bench::read_flow_tape(path);
        std::filesystem::remove(path);

        sim::FakeBook book;
        sim::FakeBook::Events events;
        std::map<std::uint32_t, std::int64_t> positions;
        std::int64_t largest = 0;
        for (const auto& record : tape.records) {
            events.clear();
            book.execute(record.t, record.command, events);
            for (const sim::Fill& fill : events.fills) {
                const std::uint32_t agent = sim::agent_of(fill.id);
                if (agent >= first && agent < end) {
                    positions[agent] += sim::sign(fill.side) * fill.qty;
                    largest = std::max(largest, std::abs(positions[agent]));
                }
            }
        }
        return largest;
    };
    EXPECT_GT(largest_position(0), 200);
    EXPECT_EQ(largest_position(200), 200);  // reached, never passed
    EXPECT_EQ(largest_position(7), 7);
}

TEST(MarketSimulation, RecordsATapeThatReplaysTheRun) {
    const SimConfig config = make_config(8);
    const auto path = std::filesystem::temp_directory_path() / "si_simulation_test.tape";

    MarketSimulation simulation(config);
    si::bench::FlowTapeWriter writer(path, config.seed, 123);
    simulation.record_to(&writer);
    std::vector<Bucket> buckets;
    while (!simulation.done()) {
        buckets.push_back(simulation.next_bucket());
    }
    writer.finish();
    const si::bench::FlowTape tape = si::bench::read_flow_tape(path);
    std::filesystem::remove(path);

    // Recording doesn't change the run
    EXPECT_TRUE(same_buckets(buckets, run(config).buckets));

    const EngineCounters& counters = simulation.counters();
    EXPECT_EQ(tape.seed, config.seed);
    EXPECT_EQ(tape.config_hash, 123U);
    EXPECT_EQ(static_cast<std::int64_t>(tape.records.size()), counters.total());
    EXPECT_LT(tape.records.back().t, config.horizon_ns);

    const auto replayed =
        si::bench::replay<sim::FakeBook>(tape, si::bench::TscClock(), si::bench::kNoWaiting);
    ASSERT_GT(counters.trades, 0);
    EXPECT_EQ(static_cast<std::int64_t>(replayed.trades), counters.trades);
    EXPECT_EQ(static_cast<std::int64_t>(replayed.service.cancel.count()), counters.cancels);
}

}  // namespace
