#pragma once

// No view: at Poisson arrival times, picks a side at random and sends either
// a market order or a limit order some levels behind the touch. The volume
// that makes market making viable.

#include <cstddef>
#include <vector>

#include "si/sim/agents/agent_base.hpp"
#include "si/sim/agents/params.hpp"

namespace si::sim {

class NoiseTrader : public AgentBase {
public:
    // Resting orders per noise trader; past this the oldest is cancelled, so
    // stale orders don't pile up in the book for the whole run.
    static constexpr std::size_t kMaxResting = 8;

    NoiseTrader(std::uint32_t index,
                Rng rng,
                std::int64_t reference_price,
                const NoiseParams& params);

    std::int64_t start(std::int64_t now);
    std::int64_t on_wakeup(std::int64_t now, Commands& out);
    void on_fill(const Fill& fill);

    [[nodiscard]] std::size_t resting() const { return resting_.size(); }

private:
    std::int64_t next_arrival(std::int64_t now);

    NoiseParams params_;
    std::vector<OrderId> resting_;  // oldest first
};

}  // namespace si::sim
