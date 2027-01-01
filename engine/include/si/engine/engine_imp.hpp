#pragma once

// A single-instrument price-time matching engine. First iteration: simple and
// correct, not fast.
//
// Rules
//   - Price priority, then time priority (order of arrival at the engine).
//   - A trade happens at the price of the resting order, never the incoming one.
//   - Limit and Ioc match while the best opposite price is at or better than
//     their limit; Market matches at any price.
//   - Whatever is left: Limit rests, Ioc and Market are dropped.
//   - Cancel removes a resting order. An unknown id (never seen, already
//     filled, already cancelled) is ignored.
//   - A command with qty <= 0, a Limit/Ioc price <= 0, or the id of an order
//     that is still resting is rejected: one Fill with done = true and qty 0.
//   - No fees, no self-trade prevention, no market-order protection band.
//
// Structure
//   orders_ (id -> Order) is the only place an order's state lives. The two
//   heaps hold small keys (price, arrival seq, id). Cancelling and filling
//   erase from orders_ and leave the key behind; a key is stale when its id is
//   gone from orders_ (or belongs to a newer order), and stale keys are
//   dropped when they reach the top of their heap.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <queue>
#include <unordered_map>
#include <vector>

#include "si/engine/order_schema.hpp"

namespace si::engine {

class Engine {
public:
    // Applies one command. Appends to `out`, does not clear it.
    // Per match the resting order's Fill comes first, then the incoming one's.
    void execute(const Command& command, Events& out);

    [[nodiscard]] std::optional<Price> best_bid() const;
    [[nodiscard]] std::optional<Price> best_ask() const;
    [[nodiscard]] Quantity resting_qty(Side side, Price price) const;  // O(resting orders)
    [[nodiscard]] bool contains(OrderId id) const { return orders_.contains(id); }
    [[nodiscard]] std::size_t resting_orders() const { return orders_.size(); }

private:
    struct Key {
        Price price;
        std::uint64_t seq;
        OrderId id;
    };
    // priority_queue keeps the greatest element on top, so "less" means
    // "lower priority". Both sides prefer the earlier seq on equal prices.
    struct BidLower {
        bool operator()(const Key& a, const Key& b) const {
            return a.price != b.price ? a.price < b.price : a.seq > b.seq;
        }
    };
    struct AskLower {
        bool operator()(const Key& a, const Key& b) const {
            return a.price != b.price ? a.price > b.price : a.seq > b.seq;
        }
    };
    using BidHeap = std::priority_queue<Key, std::vector<Key>, BidLower>;
    using AskHeap = std::priority_queue<Key, std::vector<Key>, AskLower>;

    // Drops stale keys from the top; true if a live key is left on top.
    // const because it does not change what the book contains.
    template <class Heap>
    bool prune(Heap& heap) const;

    // Matches `command` against the opposite side, returns the quantity left.
    template <class Heap>
    Quantity match(const Command& command, Heap& opposite, Events& out);

    void cancel(OrderId id, Events& out);
    void rest(const Command& command, Quantity qty);

    std::unordered_map<OrderId, Order> orders_;
    mutable BidHeap bids_;
    mutable AskHeap asks_;
    std::uint64_t next_seq_ = 1;
};

}  // namespace si::engine
