#include "si/sim/fundamental.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace si::sim {
namespace {

constexpr double kNsPerSec = 1e9;
constexpr double kMinValueTicks = 1.0;

double next_jump_after(double now_ns, double rate_per_sec, Rng& rng) {
    if (rate_per_sec <= 0) {
        return std::numeric_limits<double>::infinity();
    }
    return now_ns + rng.exponential(rate_per_sec) * kNsPerSec;
}

}  // namespace

FundamentalProcess::FundamentalProcess(const FundamentalParams& params, std::uint64_t seed)
    : params_(params),
      rng_(seed, kFundamentalStream),
      vol_rng_(seed, kVolatilityStream),
      value_(params.initial_ticks),
      next_jump_ns_(next_jump_after(0, params.jump_rate_per_sec, rng_)) {
    if (params.step_ns <= 0) {
        throw std::invalid_argument("step_ns must be positive");
    }
    const double dt = static_cast<double>(params.step_ns) / kNsPerSec;
    const double sigma = params.volatility_per_sec;
    vol_per_step_ = sigma * std::sqrt(dt);
    drift_per_step_ = -0.5 * sigma * sigma * dt;  // keeps E[V] constant

    if (params.volatility_variation > 0) {
        if (params.volatility_memory_sec <= 0) {
            throw std::invalid_argument("volatility_memory_sec must be positive");
        }
        // Exact for any step, and already in its long-run distribution at t = 0
        const double s = params.volatility_variation;
        log_vol_keep_ = std::exp(-dt / params.volatility_memory_sec);
        log_vol_noise_ = s * std::sqrt(1 - log_vol_keep_ * log_vol_keep_);
        log_vol_ = s * vol_rng_.normal();
        // E[exp(2x)] = exp(2 s^2) for x ~ N(0, s^2): this keeps the mean variance
        log_vol_mean_ = -s * s;
    }
}

double FundamentalProcess::value_at(std::int64_t t_ns) {
    if (t_ns < last_query_) {
        throw std::invalid_argument("FundamentalProcess: time went backwards");
    }
    last_query_ = t_ns;
    while (grid_time_ + params_.step_ns <= t_ns) {
        step();
    }
    return value_;
}

void FundamentalProcess::step() {
    grid_time_ += params_.step_ns;

    if (vol_per_step_ > 0) {
        double scale = 1;
        if (log_vol_noise_ > 0) {
            scale = std::exp(log_vol_mean_ + log_vol_);
            log_vol_ = log_vol_keep_ * log_vol_ + log_vol_noise_ * vol_rng_.normal();
        }
        value_ *= std::exp(drift_per_step_ * scale * scale + vol_per_step_ * scale * rng_.normal());
    }

    // Apply every jump that falls inside this step
    while (next_jump_ns_ <= static_cast<double>(grid_time_)) {
        value_ += (rng_.bernoulli(0.5) ? 1.0 : -1.0) * params_.jump_size_ticks;
        ++jumps_;
        next_jump_ns_ = next_jump_after(next_jump_ns_, params_.jump_rate_per_sec, rng_);
    }

    value_ = std::max(value_, kMinValueTicks);
}

}  // namespace si::sim
