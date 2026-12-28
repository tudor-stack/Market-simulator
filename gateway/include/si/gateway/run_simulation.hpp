#pragma once

// The boundary between the HTTP shell and the simulation. Everything above
// (api/) only calls run_simulation; everything below is the project.
//
// Runs the agents against the book in virtual time (MarketSimulation). Until
// the engine (#50) exists the book is sim::FakeBook and engine latency is not
// measured.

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

    // Polled before every event; returning true stops the run early.
    [[nodiscard]] virtual bool cancelled() const = 0;

    // Progress (0..1) during the burn-in, which has no buckets to append.
    virtual void burn_in_progress(double progress) = 0;

    // One finished bucket, the cumulative engine counters, and progress (0..1).
    virtual void append(const Bucket& bucket, const EngineCounters& counters, double progress) = 0;
};

// Minimum wall time for a run, so short runs still render progressively.
// A run that is slower than this never waits. All zero = no waiting.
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
