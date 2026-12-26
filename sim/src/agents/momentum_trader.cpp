#include "si/sim/agents/momentum_trader.hpp"

namespace si::sim {

MomentumTrader::MomentumTrader(std::uint32_t index,
                               Rng rng,
                               std::int64_t reference_price,
                               const MomentumParams& params)
    : AgentBase(index, rng, reference_price), params_(params) {}

void MomentumTrader::on_print(const Print& print) {
    window_.push_back(print);
}

std::int64_t MomentumTrader::flow(std::int64_t now) {
    while (!window_.empty() && window_.front().t <= now - lookback_ns()) {
        window_.pop_front();
    }
    std::int64_t total = 0;
    for (const Print& p : window_) {
        total += sign(p.aggressor) * p.qty;
    }
    return total;
}

std::int64_t MomentumTrader::on_wakeup(std::int64_t now, Commands& out) {
    const std::int64_t f = flow(now);
    if (f != 0 && rng().bernoulli(params_.aggression)) {
        const Side side = f > 0 ? Side::Buy : Side::Sell;
        out.push_back({CommandType::Market, next_id(), side, 0, draw_size(params_.size_dist)});
    }
    return now + lookback_ns();
}

}  // namespace si::sim
