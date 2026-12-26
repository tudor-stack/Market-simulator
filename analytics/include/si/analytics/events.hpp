#pragma once

// What the metrics consume: trades and the top of the book, both timestamped
// in ns since sim start. The engine produces them; tests build them by hand.

#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>

namespace si::analytics {

inline constexpr std::size_t kDepthLevels = 5;

enum class Side : std::uint8_t { Buy, Sell };

// +1 for a buy, -1 for a sell
[[nodiscard]] constexpr int sign(Side side) {
    return side == Side::Buy ? 1 : -1;
}

struct Trade {
    std::int64_t t = 0;
    std::int64_t price = 0;  // ticks
    std::int64_t qty = 0;    // lots
    Side aggressor = Side::Buy;
};

// Top of the book after an event. A price of 0 means that side is empty;
// quantities past the last level are 0.
struct BookSnapshot {
    std::int64_t t = 0;
    std::int64_t bid = 0;
    std::int64_t ask = 0;
    std::array<std::int64_t, kDepthLevels> bid_qty{};
    std::array<std::int64_t, kDepthLevels> ask_qty{};

    [[nodiscard]] bool two_sided() const { return bid > 0 && ask > 0; }

    // Only meaningful when two_sided()
    [[nodiscard]] double mid() const { return static_cast<double>(bid + ask) / 2.0; }
    [[nodiscard]] std::int64_t spread_ticks() const { return ask - bid; }

    [[nodiscard]] std::int64_t depth_bid() const {
        return std::accumulate(bid_qty.begin(), bid_qty.end(), std::int64_t{0});
    }
    [[nodiscard]] std::int64_t depth_ask() const {
        return std::accumulate(ask_qty.begin(), ask_qty.end(), std::int64_t{0});
    }
};

}  // namespace si::analytics
