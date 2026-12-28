#pragma once

// One latency histogram per kind of command, the breakdown the API reports.
// Shared by the simulation and the replay, so their numbers compare.

#include <cstdint>

#include "si/bench/latency_histogram.hpp"
#include "si/sim/agents/types.hpp"

namespace si::bench {

struct CommandLatencies {
    LatencyHistogram overall;
    LatencyHistogram limit_resting;   // limit that traded nothing
    LatencyHistogram limit_crossing;  // limit that traded, IOC, market
    LatencyHistogram cancel;

    void record(sim::CommandType type, bool traded, std::uint64_t ns) noexcept {
        overall.record(ns);
        switch (type) {
            case sim::CommandType::Cancel:
                cancel.record(ns);
                break;
            case sim::CommandType::Limit:
                (traded ? limit_crossing : limit_resting).record(ns);
                break;
            case sim::CommandType::Ioc:
            case sim::CommandType::Market:
                limit_crossing.record(ns);
                break;
        }
    }

    void merge(const CommandLatencies& other) noexcept {
        overall.merge(other.overall);
        limit_resting.merge(other.limit_resting);
        limit_crossing.merge(other.limit_crossing);
        cancel.merge(other.cancel);
    }
};

}  // namespace si::bench
