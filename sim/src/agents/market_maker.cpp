#include "si/sim/agents/market_maker.hpp"

#include <algorithm>
#include <cmath>

namespace si::sim {

MarketMaker::MarketMaker(std::uint32_t index,
                         Rng rng,
                         std::int64_t reference_price,
                         const MarketMakerParams& params,
                         double maker_fee_bps)
    : AgentBase(index, rng, reference_price),
      params_(params),
      fee_rate_(params.fee_passthrough * maker_fee_bps / 10'000.0) {}

double MarketMaker::mid() const {
    return book().two_sided() ? book().mid() : static_cast<double>(reference());
}

std::int64_t MarketMaker::on_wakeup(std::int64_t now, Commands& out) {
    requote(out);
    return now + params_.refresh_ms * 1'000'000;
}

void MarketMaker::on_book(const BookTop& book, Commands& out) {
    observe(book);
    // At most one move-triggered requote per instant: its own new quotes move
    // the mid, and two makers reacting to each other would otherwise never stop
    if (book.two_sided() && book.t != last_move_requote_ &&
        std::abs(book.mid() - quoted_mid_) >= static_cast<double>(params_.half_spread_ticks)) {
        last_move_requote_ = book.t;
        requote(out);
    }
}

void MarketMaker::on_fill(const Fill& fill) {
    track(fill);
    if (!fill.done) {
        return;
    }
    if (fill.id == bid_.id) {
        bid_ = {};
    } else if (fill.id == ask_.id) {
        ask_ = {};
    }
}

void MarketMaker::requote(Commands& out) {
    quoted_mid_ = mid();
    const double center = quoted_mid_ - params_.skew_factor * static_cast<double>(inventory());
    const double half =
        std::max(0.5, static_cast<double>(params_.half_spread_ticks) + fee_rate_ * quoted_mid_);
    const std::int64_t bid = std::max<std::int64_t>(1, std::llround(std::floor(center - half)));
    const std::int64_t ask =
        std::max<std::int64_t>(bid + 1, std::llround(std::ceil(center + half)));

    const std::int64_t limit = params_.inventory_limit;
    place(bid_, Side::Buy, limit <= 0 || inventory() < limit, bid, out);
    place(ask_, Side::Sell, limit <= 0 || inventory() > -limit, ask, out);
}

void MarketMaker::place(Quote& quote, Side side, bool wanted, std::int64_t price, Commands& out) {
    if (quote.id != 0 && wanted && quote.price == price) {
        return;  // keep queue position
    }
    if (quote.id != 0) {
        out.push_back({.type = CommandType::Cancel, .id = quote.id});
        quote = {};
    }
    if (wanted) {
        quote = {next_id(), price};
        out.push_back({CommandType::Limit, quote.id, side, price, params_.quote_size});
    }
}

}  // namespace si::sim
