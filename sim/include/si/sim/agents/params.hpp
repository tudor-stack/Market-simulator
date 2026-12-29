#pragma once

// Strategy parameters per agent type, as in the config (and api/schema.json).
// gateway::SimConfig uses these types directly.

#include <cstdint>
#include <variant>

#include "si/sim/distribution.hpp"

namespace si::sim {

struct NoiseParams {
    double arrival_rate_per_sec;  // Poisson arrivals
    double market_order_prob;     // otherwise a limit order
    Distribution size_dist;       // lots, rounded, at least 1
    Distribution depth_dist;      // levels behind the touch for limit orders
};

struct MarketMakerParams {
    std::int64_t half_spread_ticks;  // quotes at center -/+ this
    std::int64_t quote_size;         // lots per side
    std::int64_t refresh_ms;         // requote timer
    std::int64_t inventory_limit;    // stop quoting the side that adds to it
    double skew_factor;              // center moves by -skew_factor * inventory ticks
    double fee_passthrough = 0;      // share of the maker fee that moves the quotes, 0..1
};

struct InformedParams {
    double signal_noise;               // std dev of the estimate's error, ticks
    std::int64_t signal_delay_ms;      // the estimate is of V this long ago
    std::int64_t threshold_ticks;      // minimum edge to trade
    double aggression;                 // probability of crossing; otherwise join the touch
    std::int64_t inventory_limit = 0;  // most lots held, long or short; 0 = no limit
};

struct MomentumParams {
    std::int64_t lookback_ms;  // window of signed trade flow, also the decision period
    double aggression;         // probability of acting on a non-zero flow
    Distribution size_dist;    // lots, rounded, at least 1
};

using StrategyParams = std::variant<NoiseParams, MarketMakerParams, InformedParams, MomentumParams>;

}  // namespace si::sim
