#pragma once

// Simulation configuration, mirroring the POST /api/simulations request body
// described in the README. Times are nanoseconds, prices are integer ticks.

#include <cstdint>
#include <variant>
#include <vector>

namespace si::gateway {

// --- Distributions -----------------------------------------------------------

struct LognormalLatency {
    double median_ns;
    double sigma;
};
struct UniformLatency {
    double min_ns;
    double max_ns;
};
struct ConstantLatency {
    double value_ns;
};
using LatencyDistribution = std::variant<LognormalLatency, UniformLatency, ConstantLatency>;

struct LognormalSize {
    double mu;
    double sigma;
};
struct UniformSize {
    double min;
    double max;
};
struct ConstantSize {
    double value;
};
using SizeDistribution = std::variant<LognormalSize, UniformSize, ConstantSize>;

struct GeometricDepth {
    double p;
};
struct ConstantDepth {
    double value;
};
using DepthDistribution = std::variant<GeometricDepth, ConstantDepth>;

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
    double jump_size;  // ticks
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

struct NoiseParams {
    double arrival_rate_per_sec;
    double market_order_prob;
    SizeDistribution size_dist;
    DepthDistribution depth_dist;
};

struct MarketMakerParams {
    std::int64_t half_spread_ticks;
    std::int64_t quote_size;
    std::int64_t refresh_ms;
    std::int64_t inventory_limit;
    double skew_factor;
};

struct InformedParams {
    double signal_noise;
    std::int64_t signal_delay_ms;
    std::int64_t threshold_ticks;
    double aggression;
};

struct MomentumParams {
    std::int64_t lookback_ms;
    double aggression;
    SizeDistribution size_dist;
};

using StrategyParams = std::variant<NoiseParams, MarketMakerParams, InformedParams, MomentumParams>;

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
    std::int64_t horizon_ns = 0;
    std::int64_t base_interval_ns = 0;
    Instrument instrument{};
    Fundamental fundamental{};
    Rules rules{};
    std::vector<Population> populations;
    Threading threading = Threading::A;
};

}  // namespace si::gateway
