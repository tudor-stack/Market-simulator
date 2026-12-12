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
      value_(params.initial_ticks),
      next_jump_ns_(next_jump_after(0, params.jump_rate_per_sec, rng_)) {
    if (params.step_ns <= 0) {
        throw std::invalid_argument("step_ns must be positive");
    }
    const double dt = static_cast<double>(params.step_ns) / kNsPerSec;
    const double sigma = params.volatility_per_sec;
    vol_per_step_ = sigma * std::sqrt(dt);
    drift_per_step_ = -0.5 * sigma * sigma * dt;  // keeps E[V] constant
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
        value_ *= std::exp(drift_per_step_ + vol_per_step_ * rng_.normal());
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
