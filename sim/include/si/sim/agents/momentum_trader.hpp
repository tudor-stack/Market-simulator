#pragma once

// Follows recent signed trade flow. Every lookback_ms it sums the trades it
// saw in the last lookback_ms (+qty for buyer-initiated, -qty for
// seller-initiated) and, with probability `aggression`, sends a market order
// in the direction of the flow. Zero flow: no order.

#include <deque>

#include "si/sim/agents/agent_base.hpp"
#include "si/sim/agents/params.hpp"

namespace si::sim {

class MomentumTrader : public AgentBase {
public:
    MomentumTrader(std::uint32_t index,
                   Rng rng,
                   std::int64_t reference_price,
                   const MomentumParams& params);

    std::int64_t start(std::int64_t now) { return now + lookback_ns(); }
    std::int64_t on_wakeup(std::int64_t now, Commands& out);
    void on_print(const Print& print);

    // Signed volume of the prints in (now - lookback, now]
    [[nodiscard]] std::int64_t flow(std::int64_t now);

private:
    [[nodiscard]] std::int64_t lookback_ns() const { return params_.lookback_ms * 1'000'000; }

    MomentumParams params_;
    std::deque<Print> window_;
};

}  // namespace si::sim
