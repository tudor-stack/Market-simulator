#pragma once

// Keeps simulation runs and executes them one at a time on a worker thread.
// Runs are kept in memory for the lifetime of the process.

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <thread>

#include "si/gateway/run_simulation.hpp"

namespace si::api {

struct Job;

class JobRegistry {
public:
    explicit JobRegistry(gateway::RunPace pace = {});
    JobRegistry(const JobRegistry&) = delete;
    JobRegistry& operator=(const JobRegistry&) = delete;
    JobRegistry(JobRegistry&&) = delete;
    JobRegistry& operator=(JobRegistry&&) = delete;
    ~JobRegistry();  // cancels running work and joins the worker

    // Queues a run; `config_json` is the request body, used for config_hash.
    std::string submit(gateway::SimConfig config, const nlohmann::json& config_json);

    // GET /api/simulations/{id}; nullopt if unknown.
    [[nodiscard]] std::optional<nlohmann::json> status(const std::string& id) const;

    // GET /api/simulations/{id}/result?from=; nullopt if unknown, cancelled or failed.
    [[nodiscard]] std::optional<nlohmann::json> result(const std::string& id,
                                                       std::size_t from) const;

    // DELETE /api/simulations/{id}: the status after the call, nullopt if
    // unknown. A run that has already ended keeps its status and its result.
    std::optional<nlohmann::json> cancel(const std::string& id);

private:
    void work();
    [[nodiscard]] std::shared_ptr<Job> find(const std::string& id) const;

    gateway::RunPace pace_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::map<std::string, std::shared_ptr<Job>> jobs_;
    std::deque<std::shared_ptr<Job>> queue_;
    std::size_t next_id_ = 1;
    bool stopping_ = false;
    std::thread worker_;  // last, so it starts after everything above exists
};

}  // namespace si::api
