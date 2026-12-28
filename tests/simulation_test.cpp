#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <vector>

#include "si/bench/flow_tape.hpp"
#include "si/bench/replay.hpp"
#include "si/gateway/market_simulation.hpp"
#include "si/sim/agents/fake_book.hpp"
#include "si/sim/fundamental.hpp"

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
