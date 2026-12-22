#pragma once

// Pairs each trade with the mid a fixed horizon later (1 s in the API). The
// mid "at" time x is the mid of the last two-sided book at or before x.
//
// Feed it books and trades in time order. A trade is resolved once a book
// arrives after t + horizon, or by finish(); trades before the first
// two-sided book have no mid to compare with and are skipped.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>

#include "si/analytics/events.hpp"

namespace si::analytics {

struct ResolvedTrade {
    Trade trade;
    double mid_before;  // mid when the trade happened
    double mid_after;   // mid `horizon` later
};

// Markout of a fill for the side that made it, in ticks: positive when the
// mid moved in that side's favour after the fill. A market maker selling to
// informed flow gets a negative markout.
[[nodiscard]] inline double markout_ticks(const ResolvedTrade& r, Side side) {
    return sign(side) * (r.mid_after - static_cast<double>(r.trade.price));
}

class MarkoutTracker {
public:
    explicit MarkoutTracker(std::int64_t horizon_ns) : horizon_(horizon_ns) {}

    void on_trade(const Trade& trade) {
        if (has_mid_) {
            pending_.push_back({trade, mid_, 0.0});
        } else {
            ++skipped_;
        }
    }

    // Calls on_resolved(const ResolvedTrade&) for every trade whose horizon
    // ended before this book.
    template <class F>
    void on_book(const BookSnapshot& book, const F& on_resolved) {
        resolve_until(book.t - 1, on_resolved);
        if (book.two_sided()) {
            mid_ = book.mid();
            has_mid_ = true;
        }
    }

    // End of the run: resolves trades whose horizon ends at or before t_end;
    // the rest never saw a full horizon and are dropped.
    template <class F>
    void finish(std::int64_t t_end, const F& on_resolved) {
        resolve_until(t_end, on_resolved);
        skipped_ += pending_.size();
        pending_.clear();
    }

    // Trades that could not be resolved: no mid before them, or cut off by the end
    [[nodiscard]] std::size_t skipped() const { return skipped_; }
    [[nodiscard]] std::size_t pending() const { return pending_.size(); }

private:
    template <class F>
    void resolve_until(std::int64_t t, const F& on_resolved) {
        while (!pending_.empty() && pending_.front().trade.t + horizon_ <= t) {
            ResolvedTrade& r = pending_.front();
            r.mid_after = mid_;
            on_resolved(std::as_const(r));
            pending_.pop_front();
        }
    }

    std::int64_t horizon_;
    std::deque<ResolvedTrade> pending_;
    double mid_ = 0.0;
    bool has_mid_ = false;
    std::size_t skipped_ = 0;
};

}  // namespace si::analytics
