#pragma once

// Discrete-event core: a virtual clock and a queue of timestamped events.
//
// Events come out in time order. Events at the same time come out in the order
// they were pushed (a sequence number breaks ties), which std::priority_queue
// does not guarantee; without it, runs with the same seed could differ.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace si::sim {

template <typename T>
class EventQueue {
public:
    struct Event {
        std::int64_t time_ns;
        std::uint64_t seq;
        T payload;
    };

    // Schedules `payload` at `time_ns`. Scheduling before the current time is
    // a bug in the caller, so it throws.
    void push(std::int64_t time_ns, T payload) {
        if (time_ns < now_) {
            throw std::logic_error("EventQueue: event scheduled in the past");
        }
        heap_.push_back(Event{time_ns, next_seq_++, std::move(payload)});
        std::push_heap(heap_.begin(), heap_.end(), Later{});
    }

    // Removes the earliest event and advances the clock to its time.
    Event pop() {
        if (heap_.empty()) {
            throw std::logic_error("EventQueue: pop on empty queue");
        }
        std::pop_heap(heap_.begin(), heap_.end(), Later{});
        Event event = std::move(heap_.back());
        heap_.pop_back();
        now_ = event.time_ns;
        return event;
    }

    // Uses up one place in the push order, for an event that the caller keeps
    // outside the queue but still handles in the order it was sent.
    std::uint64_t take_seq() { return next_seq_++; }

    [[nodiscard]] std::int64_t now() const { return now_; }
    [[nodiscard]] bool empty() const { return heap_.empty(); }
    [[nodiscard]] std::size_t size() const { return heap_.size(); }

    // Time of the next event; the queue must not be empty.
    [[nodiscard]] std::int64_t next_time() const { return heap_.front().time_ns; }

    void reserve(std::size_t n) { heap_.reserve(n); }

private:
    // Min-heap on (time, seq): "later" events sink
    struct Later {
        bool operator()(const Event& a, const Event& b) const {
            return a.time_ns != b.time_ns ? a.time_ns > b.time_ns : a.seq > b.seq;
        }
    };

    std::vector<Event> heap_;
    std::uint64_t next_seq_ = 0;
    std::int64_t now_ = 0;
};

}  // namespace si::sim
