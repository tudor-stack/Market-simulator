#pragma once

// Trades on a noisy, delayed estimate of V(t). The loop delivers V as it was
// signal_delay_ms ago through on_signal(); the trader adds N(0, signal_noise)
// ticks to it. On every signal and book update it compares the estimate with
// the touch:
//   edge = estimate - ask (buy)  or  bid - estimate (sell)
// and trades when edge > 0 and edge >= threshold_ticks, for round(edge) lots
// (at least 1). With probability `aggression` it crosses with an IOC at the
// opposite touch; otherwise it rests one tick inside the spread (or joins its
// own touch when the spread is one tick), and keeps that order while it is
// still at the touch. It has at most one IOC in flight and one resting order,
// which it cancels once the edge is gone.
//
// With an inventory_limit it never goes past that many lots, long or short: an
// order is made smaller, or not sent, if filling everything still open on its
// side would. Orders count as open until the book reports their end, so one
// whose cancel is still on its way counts too.

#include <vector>

#include "si/sim/agents/agent_base.hpp"
#include "si/sim/agents/params.hpp"

namespace si::sim {

class InformedTrader : public AgentBase {
public:
    InformedTrader(std::uint32_t index,
                   Rng rng,
                   std::int64_t reference_price,
                   const InformedParams& params);

    [[nodiscard]] std::int64_t signal_delay_ns() const {
        return params_.signal_delay_ms * 1'000'000;
    }

    void on_signal(double fundamental, Commands& out);
    void on_book(const BookTop& book, Commands& out);
    void on_fill(const Fill& fill);

    [[nodiscard]] double estimate() const { return estimate_; }

private:
    void decide(Commands& out);
    void cancel_resting(Commands& out);
    void send(const Command& order, Commands& out);
    // Lots it may still order on this side
    [[nodiscard]] std::int64_t room(Side side) const;

    InformedParams params_;
    double estimate_ = 0.0;
    bool has_estimate_ = false;

    OrderId ioc_ = 0;  // in flight
    OrderId resting_ = 0;
    Side resting_side_ = Side::Buy;
    std::int64_t resting_price_ = 0;

    struct Open {
        OrderId id;
        Side side;
        std::int64_t qty;  // not filled yet, as far as it knows
    };
    std::vector<Open> open_;  // only kept with an inventory limit
};

}  // namespace si::sim
