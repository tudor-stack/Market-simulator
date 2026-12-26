#include "si/sim/agents/noise_trader.hpp"

#include <algorithm>
#include <cmath>

namespace si::sim {

namespace {

constexpr std::int64_t kMaxDepthTicks = 1'000'000;
constexpr double kLongestWaitNs = 1e15;  // over 11 days, longer than any run

}  // namespace

NoiseTrader::NoiseTrader(std::uint32_t index,
                         Rng rng,
                         std::int64_t reference_price,
                         const NoiseParams& params)
    : AgentBase(index, rng, reference_price), params_(params) {
    resting_.reserve(kMaxResting + 1);
}

std::int64_t NoiseTrader::start(std::int64_t now) {
    return next_arrival(now);
}

std::int64_t NoiseTrader::next_arrival(std::int64_t now) {
    if (params_.arrival_rate_per_sec <= 0.0) {
        return kNever;
    }
    const double wait_ns = rng().exponential(params_.arrival_rate_per_sec) * 1e9;
    if (wait_ns > kLongestWaitNs) {
        return kNever;
    }
    // At least 1 ns, so two arrivals never land on the same instant
    return now + std::max<std::int64_t>(1, std::llround(wait_ns));
}

std::int64_t NoiseTrader::on_wakeup(std::int64_t now, Commands& out) {
    const Side side = rng().bernoulli(0.5) ? Side::Buy : Side::Sell;
    const std::int64_t qty = draw_size(params_.size_dist);

    if (rng().bernoulli(params_.market_order_prob)) {
        out.push_back({CommandType::Market, next_id(), side, 0, qty});
        return next_arrival(now);
    }

    // Levels behind the touch on its own side; an empty side counts from one
    // tick off the reference price
    const std::int64_t depth = sample_int(params_.depth_dist, rng(), 0, kMaxDepthTicks);
    const BookTop& top = book();
    std::int64_t price = 0;
    if (side == Side::Buy) {
        price = (top.bid > 0 ? top.bid : reference() - 1) - depth;
    } else {
        price = (top.ask > 0 ? top.ask : reference() + 1) + depth;
    }
    price = std::max<std::int64_t>(1, price);

    const OrderId id = next_id();
    out.push_back({CommandType::Limit, id, side, price, qty});
    resting_.push_back(id);
    if (resting_.size() > kMaxResting) {
        out.push_back({.type = CommandType::Cancel, .id = resting_.front()});
        resting_.erase(resting_.begin());
    }
    return next_arrival(now);
}

void NoiseTrader::on_fill(const Fill& fill) {
    track(fill);
    if (fill.done) {
        std::erase(resting_, fill.id);
    }
}

}  // namespace si::sim
