#include "si/sim/agents/informed_trader.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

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
    if (const auto it = std::ranges::find(open_, fill.id, &Open::id); it != open_.end()) {
        it->qty -= fill.qty;
        if (fill.done) {
            open_.erase(it);
        }
    }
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

void InformedTrader::send(const Command& order, Commands& out) {
    if (params_.inventory_limit > 0) {
        open_.push_back({order.id, order.side, order.qty});
    }
    out.push_back(order);
}

std::int64_t InformedTrader::room(Side side) const {
    if (params_.inventory_limit <= 0) {
        return std::numeric_limits<std::int64_t>::max();
    }
    std::int64_t lots = params_.inventory_limit - sign(side) * inventory();
    for (const Open& order : open_) {
        if (order.side == side) {
            lots -= order.qty;
        }
    }
    return lots;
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
    // Keep a resting order that is still at the touch; often it is the touch,
    // and repricing against it would chase its own order across the spread
    const bool still_good =
        resting_ != 0 && resting_side_ == side &&
        (side == Side::Buy ? resting_price_ >= top.bid : resting_price_ <= top.ask);

    const std::int64_t qty =
        std::min(std::clamp<std::int64_t>(std::llround(edge), 1, kMaxOrderQty), room(side));
    if (qty <= 0) {  // at the limit
        if (!still_good) {
            cancel_resting(out);
        }
        return;
    }

    if (rng().bernoulli(params_.aggression)) {
        cancel_resting(out);
        ioc_ = next_id();
        send({CommandType::Ioc, ioc_, side, side == Side::Buy ? top.ask : top.bid, qty}, out);
        return;
    }

    if (still_good) {
        return;
    }
    // One tick inside the spread, or join the own touch when it is one tick wide
    const std::int64_t price =
        side == Side::Buy ? std::min(top.bid + 1, top.ask - 1) : std::max(top.ask - 1, top.bid + 1);
    cancel_resting(out);
    resting_ = next_id();
    resting_side_ = side;
    resting_price_ = price;
    send({CommandType::Limit, resting_, side, price, qty}, out);
}

}  // namespace si::sim
