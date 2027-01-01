#pragma once

// What goes into the engine and what comes out of it. The engine has its own
// types and knows nothing about agents, clocks or threads: the layer above
// converts.

#include <cstdint>
#include <vector>

namespace si::engine {

// Prices are integer ticks, quantities are integer lots. No floating point.
using Price = std::int64_t;
using Quantity = std::int64_t;

// Chosen by the caller and unique across a run. The engine never generates
// ids: an agent has to be able to cancel an order before any reply arrives.
using OrderId = std::uint64_t;

enum class Side : std::uint8_t { Buy, Sell };

[[nodiscard]] constexpr Side opposite(Side side) {
    return side == Side::Buy ? Side::Sell : Side::Buy;
}

enum class CommandType : std::uint8_t {
    Limit,   // matches at its price or better, the rest rests
    Ioc,     // like Limit, but the rest is cancelled
    Market,  // price ignored, sweeps the other side, the rest is cancelled
    Cancel,  // id only
};

struct Command {
    CommandType type = CommandType::Limit;
    OrderId id = 0;
    Side side = Side::Buy;
    Price price = 0;
    Quantity qty = 0;
};

// A resting order. Only the engine changes it.
struct Order {
    OrderId id = 0;
    Side side = Side::Buy;
    Price price = 0;
    Quantity qty = 0;       // remaining quantity, decreases on partial fills
    std::uint64_t seq = 0;  // arrival order among resting orders, lower = earlier
};

// Something that happened to one order, reported to its owner.
struct Fill {
    OrderId id = 0;
    Side side = Side::Buy;
    Price price = 0;
    Quantity qty = 0;
    bool done = false;   // nothing left resting: filled, cancelled or rejected
    bool maker = false;  // the order was resting when it traded
};

// A trade on the public feed. The engine has no clock, so no time here.
struct Print {
    Price price = 0;
    Quantity qty = 0;
    Side aggressor = Side::Buy;
};

// Output buffer for Engine::execute. Reuse it and clear() between commands.
struct Events {
    std::vector<Fill> fills;
    std::vector<Print> prints;

    void clear() {
        fills.clear();
        prints.clear();
    }
};

}  // namespace si::engine
