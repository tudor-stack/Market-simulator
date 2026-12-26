#pragma once

// What agents see and what they send. An agent never touches the book: it
// receives market data through its feed (already delayed), and appends
// commands to a buffer that the simulation loop delivers after the agent's
// order latency. Fills come back the same way.
//
// To be replaced by the engine's own types once #50 lands; the loop converts.

#include <cstdint>
#include <limits>
#include <vector>

namespace si::sim {

enum class Side : std::uint8_t { Buy, Sell };

[[nodiscard]] constexpr int sign(Side side) {
    return side == Side::Buy ? 1 : -1;
}
[[nodiscard]] constexpr Side opposite(Side side) {
    return side == Side::Buy ? Side::Sell : Side::Buy;
}

// Unique across the run: agent index in the high 32 bits, the agent's own
// sequence number in the low 32 (starting at 1, so 0 is never an order id
// and can mean "none"). No shared counter, so ids don't depend on the order
// agents act in.
using OrderId = std::uint64_t;

[[nodiscard]] constexpr OrderId make_order_id(std::uint32_t agent, std::uint32_t seq) {
    return (std::uint64_t{agent} << 32U) | seq;
}
[[nodiscard]] constexpr std::uint32_t agent_of(OrderId id) {
    return static_cast<std::uint32_t>(id >> 32U);
}

enum class CommandType : std::uint8_t {
    Limit,   // rests what doesn't fill
    Ioc,     // limit price, the rest is cancelled
    Market,  // price ignored; the engine applies its protection band
    Cancel,  // id only
};

struct Command {
    CommandType type = CommandType::Limit;
    OrderId id = 0;
    Side side = Side::Buy;
    std::int64_t price = 0;  // ticks
    std::int64_t qty = 0;    // lots
};

using Commands = std::vector<Command>;

// Largest order an agent sends, lots. Keeps sums of quantities far from the
// int64 range whatever the size distribution or edge.
inline constexpr std::int64_t kMaxOrderQty = 1'000'000;

// Best levels as the agent's feed delivered them. A price of 0 means that
// side is empty.
struct BookTop {
    std::int64_t t = 0;
    std::int64_t bid = 0;
    std::int64_t bid_qty = 0;
    std::int64_t ask = 0;
    std::int64_t ask_qty = 0;

    [[nodiscard]] bool two_sided() const { return bid > 0 && ask > 0; }
    [[nodiscard]] double mid() const { return static_cast<double>(bid + ask) / 2.0; }
};

// A trade on the public feed
struct Print {
    std::int64_t t = 0;
    std::int64_t price = 0;
    std::int64_t qty = 0;
    Side aggressor = Side::Buy;
};

// A fill on one of the agent's own orders
struct Fill {
    OrderId id = 0;
    Side side = Side::Buy;
    std::int64_t price = 0;
    std::int64_t qty = 0;
    bool done = false;   // nothing left resting (filled, or the IOC/market rest cancelled)
    bool maker = false;  // the order was resting (pays the maker fee)
};

// Returned as the next wakeup time when an agent doesn't need one
inline constexpr std::int64_t kNever = std::numeric_limits<std::int64_t>::max();

}  // namespace si::sim
