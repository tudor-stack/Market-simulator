#pragma once

// The simulation loop: agents, the book and the metrics, driven by one event
// queue in virtual time.
//
// Latencies
//   - An agent's commands reach the book after its order latency.
//   - Book updates, trades and the agent's own fills reach it after its feed
//     latency.
//   Each message draws its own latency, but messages on one agent's channel
//   never overtake each other (a cancel can't arrive before its order).
//   Market makers and informed traders get every book update pushed; momentum
//   traders get every trade. Noise traders only look at the book when they
//   act, so at each wakeup they are shown the book as it was one feed latency
//   ago (kept for kBookHistoryNs; older views see the oldest one kept).
//   Informed traders get V as it was signal_delay_ms ago, every
//   signal_delay_ms (at least every 1 ms).
//
// Determinism: every agent has its own RNG stream for decisions and another
// for its latencies, ties in the queue go by insertion order, and agents are
// visited by index, so a seed always gives the same run.
//
// Burn-in: the first burn_in_ns only let the book fill and the agents settle.
// Then every metric starts from zero, while the book, the agents and V(t) go on
// as they are. The queue's clock runs from 0 to burn_in_ns + horizon_ns; bucket
// times start at 0 after the burn-in.
//
// Until the engine (#50) exists, the book is sim::FakeBook.

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <unordered_map>
#include <variant>
#include <vector>

#include "si/analytics/bucket_aggregator.hpp"
#include "si/analytics/market_quality.hpp"
#include "si/analytics/markout.hpp"
#include "si/bench/command_latencies.hpp"
#include "si/bench/flow_tape.hpp"
#include "si/gateway/sim_config.hpp"
#include "si/gateway/sim_result.hpp"
#include "si/sim/agents/agent.hpp"
#include "si/sim/agents/fake_book.hpp"
#include "si/sim/event_queue.hpp"
#include "si/sim/fundamental.hpp"

namespace si::gateway {

// Arrival time of the next message on a channel: sent + latency, but never
// before the previous message on the same channel.
class OrderedChannel {
public:
    std::int64_t arrival(std::int64_t sent, std::int64_t latency) {
        last_ = std::max(last_, sent + latency);
        return last_;
    }

private:
    std::int64_t last_ = 0;
};

// V(t) on its 1 ms grid, kept for a window behind the current time so agents
// can look at it with a delay. FundamentalProcess only moves forward.
class FundamentalTape {
public:
    FundamentalTape(const sim::FundamentalParams& params,
                    std::uint64_t seed,
                    std::int64_t window_ns);

    // Samples every grid point up to `now`
    void advance(std::int64_t now);

    // V at time t (the last grid point at or before it); t must be within the
    // window behind the last advance(); earlier times return the oldest kept.
    [[nodiscard]] double at(std::int64_t t) const;

private:
    struct Point {
        std::int64_t t;
        double value;
    };
    sim::FundamentalProcess process_;
    std::int64_t step_ns_;
    std::int64_t window_ns_;
    std::int64_t next_ = 0;
    std::deque<Point> points_;
};

class MarketSimulation {
public:
    static constexpr std::int64_t kBookHistoryNs = 1'000'000'000;

    // Messages under way plus the last second of book states and fills. The
    // default config needs a few thousand; past this (a few hundred MB) the run
    // throws, instead of growing until the system kills the server.
    static constexpr std::size_t kMaxHeld = 5'000'000;

    explicit MarketSimulation(const SimConfig& config);

    // Writes every command to `tape` as it reaches the book, for bench-replay.
    // Call before the first bucket; the tape must outlive the run, and the
    // caller finishes it. Not part of the measured time.
    void record_to(bench::FlowTapeWriter* tape) { tape_ = tape; }

    // Runs at most one base interval of the burn-in. false if `stop` said yes;
    // the simulation can't go on then. Only for reporting progress: the first
    // next_bucket() runs whatever is left of the burn-in.
    bool burn_in_step(const std::function<bool()>& stop);
    [[nodiscard]] bool in_burn_in() const { return burned_in_ns_ < config_.burn_in_ns; }
    // How much of it has run, 0..1
    [[nodiscard]] double burn_in_done() const {
        return in_burn_in()
                   ? static_cast<double>(burned_in_ns_) / static_cast<double>(config_.burn_in_ns)
                   : 1.0;
    }

    // Runs the next base-interval bucket and returns it
    Bucket next_bucket();

    // Same, but asks `stop` before every event: with many agents one bucket can
    // take minutes. nullopt if it said yes; the simulation can't go on then.
    std::optional<Bucket> next_bucket(const std::function<bool()>& stop);

    [[nodiscard]] bool done() const { return bucket_ >= bucket_count_; }
    [[nodiscard]] std::int64_t bucket_count() const { return bucket_count_; }
    // Without the burn-in, like every other metric
    [[nodiscard]] const EngineCounters& counters() const { return counters_; }

    // Time spent inside the book so far, summed over the commands counted
    [[nodiscard]] std::int64_t engine_ns() const { return engine_ns_; }

    // End-of-run summary; call once done()
    [[nodiscard]] SimSummary summary();

private:
    // --- Events -------------------------------------------------------------

    struct Wakeup {};
    struct Signal {};
    struct Arrive {
        sim::Command command;
    };
    struct BookUpdate {
        sim::BookTop book;
    };
    struct TradeUpdate {
        sim::Print print;
    };
    struct FillUpdate {
        sim::Fill fill;
    };
    using Message = std::variant<Wakeup, Signal, Arrive, BookUpdate, TradeUpdate, FillUpdate>;
    struct Event {
        std::uint32_t agent;
        Message what;
    };

    // --- Per agent ----------------------------------------------------------

    struct AgentSlot {
        sim::Agent agent;
        std::uint32_t population;
        sim::Rng latency_rng;
        OrderedChannel to_book;
        OrderedChannel to_agent;
        bool push_book = false;    // market makers, informed
        bool push_trades = false;  // momentum
        bool pull_book = false;    // noise
        std::int64_t signal_period_ns = 0;
        std::int64_t signal_delay_ns = 0;
    };

    struct Ledger {
        double cash = 0.0;
        std::int64_t position = 0;
        std::int64_t volume = 0;
        double fees = 0.0;
        std::int64_t limits_sent = 0;
        std::int64_t limits_filled = 0;
    };

    struct LiveLimit {
        std::int64_t arrived;
        bool filled;
    };

    struct PopulationMarkout {
        analytics::MarkoutTracker tracker;
        double sum = 0.0;
        double qty = 0.0;
    };

    // Handles every event before `end`; false if `stop` said yes
    bool run_until(std::int64_t end, const std::function<bool()>& stop);
    void start_measuring();  // end of the burn-in
    void handle(std::int64_t now, Event& event);
    void send(std::int64_t now, std::uint32_t agent);
    void execute(std::int64_t now, const sim::Command& command);
    void on_book_changed(std::int64_t now);
    void record_fill(std::int64_t now, const sim::Fill& fill);
    // Sends a message to an agent over its feed (after its feed latency)
    void deliver(std::int64_t now, std::uint32_t agent, Message what);
    void check_size() const;  // throws past kMaxHeld
    [[nodiscard]] sim::BookTop book_seen_at(std::int64_t t) const;
    [[nodiscard]] double final_mid() const;

    SimConfig config_;
    std::int64_t end_ns_;  // burn-in + horizon
    std::int64_t burned_in_ns_ = 0;
    std::int64_t bucket_count_;
    std::int64_t bucket_ = 0;

    std::vector<AgentSlot> agents_;
    std::vector<Ledger> ledgers_;
    sim::Commands pending_;  // commands from the handler being run
    sim::EventQueue<Event> queue_;
    sim::FakeBook book_;
    sim::FakeBook::Events book_events_;
    std::deque<sim::BookTop> book_history_;
    FundamentalTape fundamental_;

    analytics::BucketAggregator buckets_;
    analytics::MarketQualityAccumulator quality_;
    std::vector<PopulationMarkout> markouts_;
    std::unordered_map<sim::OrderId, LiveLimit> live_limits_;
    std::vector<std::int64_t> times_to_fill_;
    EngineCounters counters_;
    std::int64_t last_trade_price_;

    // Book processing time per command type, measured around execute()
    bench::CommandLatencies latency_;
    std::int64_t engine_ns_ = 0;

    bench::FlowTapeWriter* tape_ = nullptr;
};

}  // namespace si::gateway
