#pragma once

// The latent "true value" V(t) that informed traders observe with noise and
// that price efficiency is measured against.
//
// V follows a geometric random walk (volatility as a fraction of price per
// sqrt(second)) plus jumps of a fixed size in ticks arriving as a Poisson
// process.
//
// The volatility itself can change over time: its logarithm is a random walk
// pulled back to the mean (Ornstein-Uhlenbeck), so quiet and busy periods
// alternate. That is what gives returns fat tails and clustered volatility. It
// has its own RNG stream too, so with volatility_variation = 0 V is exactly the
// one with constant volatility.
//
// The path is generated on a fixed time grid from its own RNG stream,
// so it depends only on the seed and these parameters: changing the agents, or
// when they look at V, never changes V.

#include <cstdint>

#include "si/sim/rng.hpp"

namespace si::sim {

struct FundamentalParams {
    double initial_ticks;
    double volatility_per_sec;         // e.g. 0.0005; the root mean square when it varies
    double jump_rate_per_sec;          // average jumps per second
    double jump_size_ticks;            // each jump moves V up or down by this much
    double volatility_variation = 0;   // standard deviation of log volatility; 0: constant
    double volatility_memory_sec = 0;  // how long a busy period lasts, on average
    std::int64_t step_ns = 1'000'000;  // grid resolution, 1 ms
};

class FundamentalProcess {
public:
    FundamentalProcess(const FundamentalParams& params, std::uint64_t seed);

    // V at time t (ns since start), held constant between grid points.
    // Times must not decrease between calls.
    double value_at(std::int64_t t_ns);

    // Jumps that have happened up to the last value_at() call.
    [[nodiscard]] std::int64_t jump_count() const { return jumps_; }

private:
    void step();

    FundamentalParams params_;
    Rng rng_;
    Rng vol_rng_;
    double drift_per_step_;
    double vol_per_step_;
    double log_vol_ = 0;  // deviation from log_vol_mean_
    double log_vol_mean_ = 0;
    double log_vol_keep_ = 0;
    double log_vol_noise_ = 0;
    double value_;
    std::int64_t grid_time_ = 0;  // time of the current value
    std::int64_t last_query_ = 0;
    double next_jump_ns_;
    std::int64_t jumps_ = 0;
};

}  // namespace si::sim
