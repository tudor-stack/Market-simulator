#pragma once

// One agent of any type, and the calls the simulation loop makes on it.
// std::visit picks each type's own handler; types that don't use a handler
// inherit AgentBase's.

#include <cstdint>
#include <type_traits>
#include <variant>

#include "si/sim/agents/informed_trader.hpp"
#include "si/sim/agents/market_maker.hpp"
#include "si/sim/agents/momentum_trader.hpp"
#include "si/sim/agents/noise_trader.hpp"
#include "si/sim/agents/params.hpp"

namespace si::sim {

using Agent = std::variant<NoiseTrader, MarketMaker, InformedTrader, MomentumTrader>;

// `index` is the agent's place in the run (it goes into its order ids); give
// each agent its own stream: Rng(seed, agent_stream(population, i)). Only market
// makers look at the maker fee (negative = rebate).
Agent make_agent(const StrategyParams& params,
                 std::uint32_t index,
                 Rng rng,
                 std::int64_t reference_price,
                 double maker_fee_bps = 0);

inline std::int64_t start(Agent& agent, std::int64_t now) {
    return std::visit([&](auto& a) { return a.start(now); }, agent);
}

inline std::int64_t on_wakeup(Agent& agent, std::int64_t now, Commands& out) {
    return std::visit([&](auto& a) { return a.on_wakeup(now, out); }, agent);
}

inline void on_book(Agent& agent, const BookTop& book, Commands& out) {
    std::visit([&](auto& a) { a.on_book(book, out); }, agent);
}

inline void on_print(Agent& agent, const Print& print) {
    std::visit([&](auto& a) { a.on_print(print); }, agent);
}

inline void on_fill(Agent& agent, const Fill& fill) {
    std::visit([&](auto& a) { a.on_fill(fill); }, agent);
}

// Only informed traders take a signal; for the others this does nothing.
inline void on_signal(Agent& agent, double fundamental, Commands& out) {
    if (auto* informed = std::get_if<InformedTrader>(&agent)) {
        informed->on_signal(fundamental, out);
    }
}

inline std::int64_t inventory(const Agent& agent) {
    return std::visit([](const auto& a) { return a.inventory(); }, agent);
}

}  // namespace si::sim
