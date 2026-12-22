#pragma once

// State and handlers every agent shares. The agent types hide the handlers
// they use; std::visit over the Agent variant (agent.hpp) picks the most
// derived one, so there is no virtual dispatch.
//
// Handlers, all called by the simulation loop in time order:
//   start(now)              first wakeup time, or kNever
//   on_wakeup(now, out)     timer fired; returns the next wakeup time
//   on_book(book, out)      a book update reached the agent through its feed
//   on_print(print)         a trade reached the agent through its feed
//   on_fill(fill)           one of the agent's own orders traded or ended

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "si/sim/agents/types.hpp"
#include "si/sim/distribution.hpp"
#include "si/sim/rng.hpp"

namespace si::sim {

class AgentBase {
public:
    AgentBase(std::uint32_t index, Rng rng, std::int64_t reference_price)
        : index_(index), rng_(rng), reference_(reference_price) {}

    [[nodiscard]] std::uint32_t index() const { return index_; }
    [[nodiscard]] std::int64_t inventory() const { return inventory_; }

    // Not static: every agent type has the same handler interface
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
    std::int64_t start(std::int64_t /*now*/) { return kNever; }
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
    std::int64_t on_wakeup(std::int64_t /*now*/, Commands& /*out*/) { return kNever; }
    void on_book(const BookTop& book, Commands& /*out*/) { observe(book); }
    void on_print(const Print& /*print*/) {}
    void on_fill(const Fill& fill) { track(fill); }

protected:
    OrderId next_id() { return make_order_id(index_, seq_++); }

    void observe(const BookTop& book) {
        book_ = book;
        if (book.two_sided()) {
            reference_ = std::llround(book.mid());
        }
    }

    void track(const Fill& fill) { inventory_ += sign(fill.side) * fill.qty; }

    // Last two-sided mid the agent saw, or the instrument's initial price
    [[nodiscard]] std::int64_t reference() const { return reference_; }
    [[nodiscard]] const BookTop& book() const { return book_; }

    // A size drawn from a distribution, in whole lots, at least 1
    std::int64_t draw_size(const Distribution& dist) {
        return std::max<std::int64_t>(1, std::llround(sample(dist, rng_)));
    }

    Rng& rng() { return rng_; }

private:
    std::uint32_t index_;
    Rng rng_;
    std::uint32_t seq_ = 1;  // 0 is never an order id
    std::int64_t reference_;
    std::int64_t inventory_ = 0;
    BookTop book_{};
};

}  // namespace si::sim
