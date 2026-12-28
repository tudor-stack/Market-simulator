// flowgen: runs a simulation and records every command it sends to the book.
//
// Usage: flowgen <config.json> <output.tape>
//
// The config is the body of POST /api/simulations, also what the web app
// exports. Replay the tape with bench-replay.

#include <exception>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

#include "si/api/config_json.hpp"
#include "si/bench/flow_tape.hpp"
#include "si/gateway/market_simulation.hpp"

namespace {

void record(const std::string& config_path, const std::string& tape_path) {
    std::ifstream in(config_path);
    if (!in) {
        throw std::runtime_error("could not open " + config_path);
    }
    const auto body = nlohmann::json::parse(in);
    const si::gateway::SimConfig config = si::api::parse_config(body);

    si::gateway::MarketSimulation simulation(config);
    si::bench::FlowTapeWriter tape(tape_path, config.seed, si::api::hash_config(body));
    simulation.record_to(&tape);
    while (!simulation.done()) {
        simulation.next_bucket();
    }
    tape.finish();

    const auto& counters = simulation.counters();
    std::cout << tape_path << ": " << tape.count() << " commands\n";
    if (config.burn_in_ns > 0) {
        std::cout << "after the burn-in: ";
    }
    std::cout << counters.orders << " orders, " << counters.cancels << " cancels, "
              << counters.trades << " trades\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: flowgen <config.json> <output.tape>\n";
        return 2;
    }
    try {
        record(argv[1], argv[2]);
        return 0;
    } catch (const si::api::ValidationError& e) {
        std::cerr << "flowgen: " << argv[1] << ": " << e.field() << ": " << e.what() << "\n";
    } catch (const std::exception& e) {
        std::cerr << "flowgen: " << e.what() << "\n";
    }
    return 1;
}
