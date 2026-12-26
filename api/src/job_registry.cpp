#include "si/api/job_registry.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "si/api/result_json.hpp"

namespace si::api {

namespace gw = si::gateway;

struct Job {
    std::string id;
    gw::SimConfig config;
    std::string config_hash;

    std::atomic<RunState> state{RunState::Queued};
    std::atomic<bool> cancel_requested{false};

    // Written by the worker, read by request handlers
    mutable std::mutex mutex;
    double progress = 0;
    ResultColumns columns;
    gw::EngineCounters counters;
    std::optional<gw::SimSummary> summary;
    std::optional<std::int64_t> wall_ms;
    std::string error;  // why the run failed
};

namespace {

// FNV-1a over the canonical JSON (nlohmann sorts object keys)
std::string hash_config(const nlohmann::json& config_json) {
    std::uint64_t h = 1469598103934665603ULL;
    for (const char c : config_json.dump()) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ULL;
    }
    std::ostringstream out;
    out << "fnv64-" << std::hex << std::setw(16) << std::setfill('0') << h;
    return out.str();
}

class JobSink final : public gw::RunSink {
public:
    explicit JobSink(Job& job) : job_(job) {}

    [[nodiscard]] bool cancelled() const override { return job_.cancel_requested.load(); }

    void append(const gw::Bucket& bucket,
                const gw::EngineCounters& counters,
                double progress) override {
        const std::scoped_lock lock(job_.mutex);
        job_.columns.push_back(bucket);
        job_.counters = counters;
        job_.progress = progress;
    }

private:
    Job& job_;
};

void fail(Job& job, const std::string& reason) {
    const std::scoped_lock lock(job.mutex);
    job.columns.clear();
    job.error = reason;
    job.state = RunState::Failed;
}

}  // namespace

JobRegistry::JobRegistry(gw::RunPace pace) : pace_(pace), worker_([this] { work(); }) {}

JobRegistry::~JobRegistry() {
    {
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
        for (auto& [id, job] : jobs_) {
            job->cancel_requested = true;
        }
    }
    wake_.notify_all();
    worker_.join();
}

std::string JobRegistry::submit(gw::SimConfig config, const nlohmann::json& config_json) {
    auto job = std::make_shared<Job>();
    job->config = std::move(config);
    job->config_hash = hash_config(config_json);
    {
        const std::scoped_lock lock(mutex_);
        job->id = "r_" + std::to_string(next_id_++);
        jobs_[job->id] = job;
        queue_.push_back(job);
    }
    wake_.notify_one();
    return job->id;
}

std::shared_ptr<Job> JobRegistry::find(const std::string& id) const {
    const std::scoped_lock lock(mutex_);
    const auto it = jobs_.find(id);
    return it == jobs_.end() ? nullptr : it->second;
}

std::optional<nlohmann::json> JobRegistry::status(const std::string& id) const {
    const auto job = find(id);
    if (!job) {
        return std::nullopt;
    }
    const std::scoped_lock lock(job->mutex);
    return status_json(job->id, job->state.load(), job->progress, job->error);
}

std::optional<nlohmann::json> JobRegistry::result(const std::string& id, std::size_t from) const {
    const auto job = find(id);
    if (!job) {
        return std::nullopt;
    }
    const std::scoped_lock lock(job->mutex);
    const RunState state = job->state.load();
    if (state == RunState::Cancelled || state == RunState::Failed) {
        return std::nullopt;
    }
    return result_json(ResultView{
        .run_id = job->id,
        .config = job->config,
        .config_hash = job->config_hash,
        .complete = state == RunState::Completed,
        .columns = job->columns,
        .counters = job->counters,
        .summary = job->summary ? &*job->summary : nullptr,
        .wall_ms = job->wall_ms,
        .from = from,
    });
}

bool JobRegistry::cancel(const std::string& id) {
    const auto job = find(id);
    if (!job) {
        return false;
    }
    job->cancel_requested = true;
    auto expected = RunState::Queued;
    job->state.compare_exchange_strong(expected, RunState::Cancelled);  // not started yet
    return true;
}

void JobRegistry::work() {
    for (;;) {
        std::shared_ptr<Job> job;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) {
                return;
            }
            job = queue_.front();
            queue_.pop_front();
        }

        auto expected = RunState::Queued;
        if (!job->state.compare_exchange_strong(expected, RunState::Running)) {
            continue;  // cancelled
        }

        const auto started = std::chrono::steady_clock::now();
        std::optional<gw::SimSummary> summary;
        // An exception that leaves the thread would end the whole server
        try {
            JobSink sink(*job);
            summary = gw::run_simulation(job->config, sink, pace_);
        } catch (const std::exception& e) {
            fail(*job, e.what());
            continue;
        } catch (...) {
            fail(*job, "unknown error");
            continue;
        }
        const auto elapsed = std::chrono::steady_clock::now() - started;

        if (!summary) {
            const std::scoped_lock lock(job->mutex);
            job->columns.clear();  // cancelled runs discard partial results
            job->state = RunState::Cancelled;
            continue;
        }
        const std::scoped_lock lock(job->mutex);
        job->summary = std::move(summary);
        job->wall_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        job->progress = 1;
        job->state = RunState::Completed;
    }
}

}  // namespace si::api
