#include "si/sim/agents/informed_trader.hpp"

#include <algorithm>
#include <cmath>

namespace si::sim {

InformedTrader::InformedTrader(std::uint32_t index,
                               Rng rng,
                               std::int64_t reference_price,
                               const InformedParams& params)
    : AgentBase(index, rng, reference_price), params_(params) {}

void InformedTrader::on_signal(double fundamental, Commands& out) {
    estimate_ = fundamental + params_.signal_noise * rng().normal();
    has_estimate_ = true;
    decide(out);
}

void InformedTrader::on_book(const BookTop& book, Commands& out) {
    observe(book);
    decide(out);
}

void InformedTrader::on_fill(const Fill& fill) {
    track(fill);
    if (!fill.done) {
        return;
    }
    if (fill.id == ioc_) {
        ioc_ = 0;
    } else if (fill.id == resting_) {
        resting_ = 0;
    }
}

void InformedTrader::cancel_resting(Commands& out) {
    if (resting_ != 0) {
        out.push_back({.type = CommandType::Cancel, .id = resting_});
        resting_ = 0;
    }
}

void InformedTrader::decide(Commands& out) {
    const BookTop& top = book();
    if (!has_estimate_ || !top.two_sided() || ioc_ != 0) {
        return;
    }

    const double buy_edge = estimate_ - static_cast<double>(top.ask);
    const double sell_edge = static_cast<double>(top.bid) - estimate_;
    const auto threshold = static_cast<double>(params_.threshold_ticks);

    Side side = Side::Buy;
    double edge = 0.0;
    if (buy_edge > 0.0 && buy_edge >= threshold) {
        edge = buy_edge;
    } else if (sell_edge > 0.0 && sell_edge >= threshold) {
        side = Side::Sell;
        edge = sell_edge;
    } else {
        cancel_resting(out);
        return;
    }
    const std::int64_t qty = std::clamp<std::int64_t>(std::llround(edge), 1, kMaxOrderQty);

    if (rng().bernoulli(params_.aggression)) {
        cancel_resting(out);
        ioc_ = next_id();
        out.push_back({CommandType::Ioc, ioc_, side, side == Side::Buy ? top.ask : top.bid, qty});
        return;
    }

    // Keep a resting order that is still at the touch; often it is the touch,
    // and repricing against it would chase its own order across the spread
    if (resting_ != 0 && resting_side_ == side &&
        (side == Side::Buy ? resting_price_ >= top.bid : resting_price_ <= top.ask)) {
        return;
    }
    // One tick inside the spread, or join the own touch when it is one tick wide
    const std::int64_t price =
        side == Side::Buy ? std::min(top.bid + 1, top.ask - 1) : std::max(top.ask - 1, top.bid + 1);
    cancel_resting(out);
    resting_ = next_id();
    resting_side_ = side;
    resting_price_ = price;
    out.push_back({CommandType::Limit, resting_, side, price, qty});
}

}  // namespace si::sim
