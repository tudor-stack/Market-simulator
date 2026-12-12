#pragma once

// JSON responses of the API, in the shapes documented in the README.

#include <cstddef>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

#include "si/gateway/sim_config.hpp"
#include "si/gateway/sim_result.hpp"

namespace si::api {

enum class RunState : std::uint8_t { Queued, Running, Completed, Cancelled };

// Buckets stored column by column, the same layout the API returns.
struct ResultColumns {
    std::vector<std::int64_t> t, o, h, l, c, v, n;
    std::vector<std::int64_t> mid, fundamental, spread_ticks, depth_bid, depth_ask;
    std::vector<double> imbalance;

    void push_back(const gateway::Bucket& b);
    void clear();
    [[nodiscard]] std::size_t size() const { return t.size(); }
};

// Everything needed to build GET /result, borrowed from a job under its lock.
struct ResultView {
    const std::string& run_id;
    const gateway::SimConfig& config;
    const std::string& config_hash;
    bool complete;
    const ResultColumns& columns;
    const gateway::EngineCounters& counters;
    const gateway::SimSummary* summary;  // null until complete
    std::optional<std::int64_t> wall_ms;
    std::size_t from;  // first bucket to include
};

nlohmann::json status_json(const std::string& run_id, RunState state, double progress);
nlohmann::json result_json(const ResultView& r);
nlohmann::json error_json(const std::string& code,
                          const std::string& message,
                          const std::string& field = "");
nlohmann::json schema_json();

}  // namespace si::api
