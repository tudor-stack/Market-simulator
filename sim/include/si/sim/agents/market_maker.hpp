#pragma once

// Quotes both sides around the mid it sees, shifted against its inventory:
//   center = mid - skew_factor * inventory
//   bid    = floor(center - half_spread),  ask = ceil(center + half_spread)
// Requotes on its timer and when the mid moves half_spread or more from the
// last quote (at most once per timestamp, since its own quotes move the mid). A side whose price is
// unchanged keeps its order (and its queue position). It stops bidding once inventory reaches
// +inventory_limit and stops offering at -inventory_limit; a limit of 0 means no limit.

#include "si/sim/agents/agent_base.hpp"
#include "si/sim/agents/params.hpp"

namespace si::sim {

class MarketMaker : public AgentBase {
public:
    MarketMaker(std::uint32_t index,
                Rng rng,
                std::int64_t reference_price,
                const MarketMakerParams& params);

    // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
    std::int64_t start(std::int64_t now) { return now; }
    std::int64_t on_wakeup(std::int64_t now, Commands& out);
    void on_book(const BookTop& book, Commands& out);
    void on_fill(const Fill& fill);

    struct Quote {
        OrderId id = 0;  // 0 = no order on this side
        std::int64_t price = 0;
    };
    [[nodiscard]] const Quote& bid() const { return bid_; }
    [[nodiscard]] const Quote& ask() const { return ask_; }

private:
    void requote(Commands& out);
    void place(Quote& quote, Side side, bool wanted, std::int64_t price, Commands& out);
    [[nodiscard]] double mid() const;

    MarketMakerParams params_;
    Quote bid_;
    Quote ask_;
    double quoted_mid_ = 0.0;
    std::int64_t last_move_requote_ = -1;
};

}  // namespace si::sim
