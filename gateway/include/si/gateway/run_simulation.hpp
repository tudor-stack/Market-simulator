#pragma once

// The boundary between the HTTP shell and the simulation. Everything above
// (api/) only calls run_simulation; everything below is the project.
//
// Current implementation is a STUB: it produces a plausible random walk around
// a latent V(t) with fake engine statistics, so the API and the web client can
// be built end to end before the engine and agents exist.

#include <optional>

#include "si/gateway/sim_config.hpp"
#include "si/gateway/sim_result.hpp"

namespace si::gateway {

// Receives results while the run progresses. Called from the thread that runs
// the simulation.
class RunSink {
public:
    RunSink() = default;
    RunSink(const RunSink&) = delete;
    RunSink& operator=(const RunSink&) = delete;
    RunSink(RunSink&&) = delete;
    RunSink& operator=(RunSink&&) = delete;
    virtual ~RunSink() = default;

    // Polled between buckets; returning true stops the run early.
    [[nodiscard]] virtual bool cancelled() const = 0;

    // One finished bucket, the cumulative engine counters, and progress (0..1).
    virtual void append(const Bucket& bucket, const EngineCounters& counters, double progress) = 0;
};

// How long a run takes in wall time. The stub has no real work to do, so it
// paces itself to make progressive rendering visible. All zero = no waiting.
struct RunPace {
    double wall_ms_per_sim_second = 100.0;  // 60 s horizon -> 6 s
    double min_wall_ms = 3'000.0;
    double max_wall_ms = 30'000.0;
};

// Runs the simulation, streaming buckets to `sink`. Returns the summary, or
// nullopt if the sink cancelled the run.
std::optional<SimSummary> run_simulation(const SimConfig& config,
                                         RunSink& sink,
                                         const RunPace& pace);

}  // namespace si::gateway
