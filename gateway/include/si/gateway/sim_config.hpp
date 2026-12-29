#pragma once

// Simulation configuration, mirroring the POST /api/simulations request body
// described in the README. Times are nanoseconds, prices are integer ticks.

#include <cstdint>
#include <vector>

#include "si/sim/agents/params.hpp"
#include "si/sim/distribution.hpp"

namespace si::gateway {

// --- Distributions -----------------------------------------------------------
// The config's distributions are sim::Distribution values; the API layer
// converts each JSON kind on parse (latency lognormal is given by its median).

using LatencyDistribution = sim::Distribution;  // ns
using SizeDistribution = sim::Distribution;     // lots
using DepthDistribution = sim::Distribution;    // levels from the touch

// --- Market ------------------------------------------------------------------

struct Instrument {
    std::int64_t tick_size;
    std::int64_t initial_price;  // ticks
    std::int64_t lot_size;
    std::int64_t price_band_ticks;
};

struct Fundamental {
    double volatility_per_sec;
    double jump_rate_per_sec;
    double jump_size;                 // ticks
    double volatility_variation = 0;  // see sim::FundamentalParams
    double volatility_memory_sec = 60;
};

enum class Allocation : std::uint8_t { PriceTime, ProRata };
enum class SelfTradePrevention : std::uint8_t { None, CancelOldest, CancelNewest, CancelBoth };

struct Rules {
    Allocation allocation;
    double maker_fee_bps;  // negative = rebate
    double taker_fee_bps;
    bool post_only_enabled;
    std::int64_t market_order_protection_ticks;
    SelfTradePrevention self_trade_prevention;
};

// --- Agents ------------------------------------------------------------------

enum class AgentType : std::uint8_t { Noise, MarketMaker, Informed, Momentum };

// Strategy parameters live with the agents in sim
using NoiseParams = sim::NoiseParams;
using MarketMakerParams = sim::MarketMakerParams;
using InformedParams = sim::InformedParams;
using MomentumParams = sim::MomentumParams;
using StrategyParams = sim::StrategyParams;

struct Population {
    AgentType type;
    std::int64_t count;
    LatencyDistribution feed_latency;
    LatencyDistribution order_latency;
    StrategyParams params;
};

// --- Run ---------------------------------------------------------------------

enum class Threading : std::uint8_t { A, B, C, D };

struct SimConfig {
    std::uint64_t seed = 0;
    std::int64_t burn_in_ns = 0;  // simulated before the horizon, not measured
    std::int64_t horizon_ns = 0;  // measured time
    std::int64_t base_interval_ns = 0;
    Instrument instrument{};
    Fundamental fundamental{};
    Rules rules{};
    std::vector<Population> populations;
    Threading threading = Threading::A;
};

}  // namespace si::gateway
