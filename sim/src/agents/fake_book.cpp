#include "si/sim/agents/fake_book.hpp"

#include <algorithm>

namespace si::sim {

namespace {

bool crosses(const Command& c, std::int64_t level_price) {
    if (c.type == CommandType::Market) {
        return true;
    }
    return c.side == Side::Buy ? level_price <= c.price : level_price >= c.price;
}

}  // namespace

template <class Levels>
std::int64_t FakeBook::match(std::int64_t t, const Command& c, Levels& levels, Events& out) {
    std::int64_t remaining = c.qty;
    while (remaining > 0 && !levels.empty() && crosses(c, levels.begin()->first)) {
        const std::int64_t price = levels.begin()->first;
        Level& level = levels.begin()->second;

        Resting& maker = level.front();
        const std::int64_t qty = std::min(remaining, maker.qty);
        maker.qty -= qty;
        remaining -= qty;

        out.prints.push_back({t, price, qty, c.side});
        out.fills.push_back({maker.id, opposite(c.side), price, qty, maker.qty == 0, true});
        out.fills.push_back({c.id, c.side, price, qty, false});

        if (maker.qty == 0) {
            index_.erase(maker.id);
            level.pop_front();
            if (level.empty()) {
                levels.erase(levels.begin());
            }
        }
    }
    return remaining;
}

void FakeBook::execute(std::int64_t t, const Command& c, Events& out) {
    if (c.type == CommandType::Cancel) {
        cancel(c.id, out);
        return;
    }

    const std::int64_t remaining =
        c.side == Side::Buy ? match(t, c, asks_, out) : match(t, c, bids_, out);

    if (remaining > 0 && c.type == CommandType::Limit) {
        if (c.side == Side::Buy) {
            bids_[c.price].push_back({c.id, remaining});
        } else {
            asks_[c.price].push_back({c.id, remaining});
        }
        index_.emplace(c.id, Where{c.side, c.price});
        return;
    }

    // Nothing rests: mark the last report for this order as final
    if (!out.fills.empty() && out.fills.back().id == c.id) {
        out.fills.back().done = true;
    } else {
        out.fills.push_back({c.id, c.side, 0, 0, true});
    }
}

void FakeBook::cancel(OrderId id, Events& out) {
    const auto it = index_.find(id);
    if (it == index_.end()) {
        return;
    }
    const auto [side, price] = it->second;
    auto remove = [&](auto& levels) {
        const auto level = levels.find(price);
        std::erase_if(level->second, [&](const Resting& r) { return r.id == id; });
        if (level->second.empty()) {
            levels.erase(level);
        }
    };
    if (side == Side::Buy) {
        remove(bids_);
    } else {
        remove(asks_);
    }
    index_.erase(it);
    out.fills.push_back({id, side, 0, 0, true});
}

BookTop FakeBook::top(std::int64_t t) const {
    BookTop b{.t = t};
    if (!bids_.empty()) {
        b.bid = bids_.begin()->first;
        for (const Resting& r : bids_.begin()->second) {
            b.bid_qty += r.qty;
        }
    }
    if (!asks_.empty()) {
        b.ask = asks_.begin()->first;
        for (const Resting& r : asks_.begin()->second) {
            b.ask_qty += r.qty;
        }
    }
    return b;
}

void FakeBook::depth(Side side, std::span<std::int64_t> qty) const {
    std::ranges::fill(qty, 0);
    auto fill = [&](const auto& levels) {
        std::size_t i = 0;
        for (auto it = levels.begin(); it != levels.end() && i < qty.size(); ++it, ++i) {
            for (const Resting& r : it->second) {
                qty[i] += r.qty;
            }
        }
    };
    if (side == Side::Buy) {
        fill(bids_);
    } else {
        fill(asks_);
    }
}

std::int64_t FakeBook::resting_qty(Side side, std::int64_t price) const {
    auto sum = [&](const auto& levels) {
        std::int64_t total = 0;
        if (const auto it = levels.find(price); it != levels.end()) {
            for (const Resting& r : it->second) {
                total += r.qty;
            }
        }
        return total;
    };
    return side == Side::Buy ? sum(bids_) : sum(asks_);
}

}  // namespace si::sim
