#include "si/engine/engine_imp.hpp"

#include <algorithm>

namespace si::engine {

namespace {

bool crosses(const Command& command, Price resting_price) {
    if (command.type == CommandType::Market) {
        return true;
    }
    return command.side == Side::Buy ? resting_price <= command.price
                                     : resting_price >= command.price;
}

bool valid(const Command& command) {
    if (command.qty <= 0) {
        return false;
    }
    return command.type == CommandType::Market || command.price > 0;
}

}  // namespace

template <class Heap>
bool Engine::prune(Heap& heap) const {
    while (!heap.empty()) {
        const Key& key = heap.top();
        const auto it = orders_.find(key.id);
        if (it != orders_.end() && it->second.seq == key.seq) {
            return true;
        }
        heap.pop();
    }
    return false;
}

template <class Heap>
Quantity Engine::match(const Command& command, Heap& opposite, Events& out) {
    Quantity remaining = command.qty;
    while (remaining > 0 && prune(opposite)) {
        Order& maker = orders_.at(opposite.top().id);
        if (!crosses(command, maker.price)) {
            break;
        }

        const Quantity qty = std::min(remaining, maker.qty);
        maker.qty -= qty;
        remaining -= qty;

        out.prints.push_back({maker.price, qty, command.side});
        out.fills.push_back({maker.id, maker.side, maker.price, qty, maker.qty == 0, true});
        out.fills.push_back({command.id, command.side, maker.price, qty, false, false});

        if (maker.qty == 0) {
            const OrderId maker_id = maker.id;  // copy: erase() destroys `maker`
            orders_.erase(maker_id);            // its key is now stale, and on top
            opposite.pop();
        }
    }
    return remaining;
}

void Engine::rest(const Command& command, Quantity qty) {
    const std::uint64_t seq = next_seq_++;
    orders_.emplace(command.id, Order{command.id, command.side, command.price, qty, seq});
    const Key key{command.price, seq, command.id};
    if (command.side == Side::Buy) {
        bids_.push(key);
    } else {
        asks_.push(key);
    }
}

void Engine::cancel(OrderId id, Events& out) {
    const auto it = orders_.find(id);
    if (it == orders_.end()) {
        return;
    }
    out.fills.push_back({id, it->second.side, 0, 0, true, false});
    orders_.erase(it);  // the heap key stays behind, stale
}

void Engine::execute(const Command& command, Events& out) {
    if (command.type == CommandType::Cancel) {
        cancel(command.id, out);
        return;
    }

    if (!valid(command) || orders_.contains(command.id)) {
        out.fills.push_back({command.id, command.side, 0, 0, true, false});
        return;
    }

    const std::size_t fills_before = out.fills.size();
    const Quantity remaining =
        command.side == Side::Buy ? match(command, asks_, out) : match(command, bids_, out);

    if (remaining > 0 && command.type == CommandType::Limit) {
        rest(command, remaining);
        return;
    }

    // Nothing rests: the last report for this order is the final one
    if (out.fills.size() > fills_before) {
        out.fills.back().done = true;
    } else {
        out.fills.push_back({command.id, command.side, 0, 0, true, false});
    }
}

std::optional<Price> Engine::best_bid() const {
    return prune(bids_) ? std::optional<Price>{bids_.top().price} : std::nullopt;
}

std::optional<Price> Engine::best_ask() const {
    return prune(asks_) ? std::optional<Price>{asks_.top().price} : std::nullopt;
}

Quantity Engine::resting_qty(Side side, Price price) const {
    Quantity total = 0;
    for (const auto& [id, order] : orders_) {
        if (order.side == side && order.price == price) {
            total += order.qty;
        }
    }
    return total;
}

}  // namespace si::engine
