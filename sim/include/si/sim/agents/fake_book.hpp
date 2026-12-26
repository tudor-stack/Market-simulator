#pragma once

// A plain price-time order book for testing agents and the simulation loop
// until the engine (#50) exists. Correct, not fast: std::map of levels, no
// fees, no self-trade prevention, market orders sweep without a band.

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <span>
#include <unordered_map>
#include <vector>

#include "si/sim/agents/types.hpp"

namespace si::sim {

class FakeBook {
public:
    struct Events {
        std::vector<Fill> fills;  // to the owner of each fill.id (agent_of(id))
        std::vector<Print> prints;

        void clear() {
            fills.clear();
            prints.clear();
        }
    };

    // Applies one command at time t. An order that ends without resting (IOC
    // or market rest, cancel) gets a final Fill with done = true, qty 0 if it
    // has nothing left to report. Unknown cancels are ignored.
    void execute(std::int64_t t, const Command& command, Events& out);

    [[nodiscard]] BookTop top(std::int64_t t) const;

    // Quantity at each of the best qty.size() levels of one side, 0 past the last
    void depth(Side side, std::span<std::int64_t> qty) const;
    [[nodiscard]] std::int64_t resting_qty(Side side, std::int64_t price) const;
    [[nodiscard]] bool contains(OrderId id) const { return index_.contains(id); }

private:
    struct Resting {
        OrderId id;
        std::int64_t qty;
    };
    using Level = std::deque<Resting>;

    template <class Levels>
    std::int64_t match(std::int64_t t, const Command& command, Levels& levels, Events& out);
    void cancel(OrderId id, Events& out);

    std::map<std::int64_t, Level, std::greater<>> bids_;  // best first
    std::map<std::int64_t, Level> asks_;                  // best first
    struct Where {
        Side side;
        std::int64_t price;
    };
    std::unordered_map<OrderId, Where> index_;
};

}  // namespace si::sim
