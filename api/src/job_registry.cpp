#include "si/api/job_registry.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "si/api/config_json.hpp"
#include "si/api/result_json.hpp"

namespace si::api {

namespace gw = si::gateway;

struct Job {
    std::string id;
    gw::SimConfig config;
    std::string config_hash;

    // Changed only with `mutex` held. Atomic because the worker also reads it
    // before every event, to see if the run was cancelled.
    std::atomic<RunState> state{RunState::Queued};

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

std::string format_hash(std::uint64_t hash) {
    std::ostringstream out;
    out << "fnv64-" << std::hex << std::setw(16) << std::setfill('0') << hash;
    return out.str();
}

class JobSink final : public gw::RunSink {
public:
    explicit JobSink(Job& job) : job_(job) {}

    [[nodiscard]] bool cancelled() const override { return job_.state != RunState::Running; }

    void burn_in_progress(double progress) override {
        const std::scoped_lock lock(job_.mutex);
        job_.progress = progress;
    }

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

// Has no effect on a run that has ended. Call with the job's mutex held.
void cancel_if_active(Job& job) {
    if (job.state == RunState::Queued || job.state == RunState::Running) {
        job.state = RunState::Cancelled;
    }
}

}  // namespace

JobRegistry::JobRegistry(gw::RunPace pace) : pace_(pace), worker_([this] { work(); }) {}

JobRegistry::~JobRegistry() {
    {
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
        for (auto& [id, job] : jobs_) {
            const std::scoped_lock job_lock(job->mutex);
            cancel_if_active(*job);
        }
    }
    wake_.notify_all();
    worker_.join();
}

std::string JobRegistry::submit(gw::SimConfig config, const nlohmann::json& config_json) {
    auto job = std::make_shared<Job>();
    job->config = std::move(config);
    job->config_hash = format_hash(hash_config(config_json));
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

std::optional<nlohmann::json> JobRegistry::cancel(const std::string& id) {
    const auto job = find(id);
    if (!job) {
        return std::nullopt;
    }
    const std::scoped_lock lock(job->mutex);
    cancel_if_active(*job);
    return status_json(job->id, job->state.load(), job->progress, job->error);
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

        {
            const std::scoped_lock lock(job->mutex);
            if (job->state != RunState::Queued) {
                continue;  // cancelled
            }
            job->state = RunState::Running;
        }

        std::optional<gw::SimSummary> summary;
        std::string error = "unknown error";
        // An exception that leaves the thread would end the whole server
        try {
            JobSink sink(*job);
            summary = gw::run_simulation(job->config, sink, pace_);
        } catch (const std::exception& e) {
            error = e.what();
        } catch (...) {  // `error` already says it
        }

        const std::scoped_lock lock(job->mutex);
        if (job->state != RunState::Running) {
            job->columns.clear();  // cancelled runs discard partial results
        } else if (!summary) {
            job->columns.clear();
            job->error = error;
            job->state = RunState::Failed;
        } else {
            // Simulation time only: pacing waits are not part of the run
            job->wall_ms = summary->compute_ns / 1'000'000;
            job->summary = std::move(summary);
            job->progress = 1;
            job->state = RunState::Completed;
        }
    }
}

}  // namespace si::api
