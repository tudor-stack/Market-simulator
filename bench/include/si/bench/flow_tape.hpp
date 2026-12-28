#pragma once

// Order-flow tape: the commands one simulation sent to the book, in the order
// they arrived, so the book can be measured later on the same input without
// any agents.
//
// File format, version 1, all integers little-endian:
//
//   header, 40 bytes
//     0   8  magic "SIFLOWTP"
//     8   4  version
//     12  4  record size (40)
//     16  8  seed of the run
//     24  8  config hash (the number in the API's "fnv64-..." config_hash)
//     32  8  number of records; all ones until the writer has finished
//   then one 40-byte record per command
//     0   8  arrival at the book, ns since the start of the run (or its burn-in)
//     8   8  order id
//     16  8  price, ticks
//     24  8  quantity, lots
//     32  1  command type (sim::CommandType)
//     33  1  side (sim::Side)
//     34  6  zero

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

#include "si/sim/agents/types.hpp"

namespace si::bench {

struct FlowRecord {
    std::int64_t t = 0;
    sim::Command command;
};

struct FlowTape {
    std::uint64_t seed = 0;
    std::uint64_t config_hash = 0;
    std::vector<FlowRecord> records;  // by arrival time

    // From the first arrival to the last
    [[nodiscard]] std::int64_t duration_ns() const {
        return records.empty() ? 0 : records.back().t - records.front().t;
    }
};

class FlowTapeWriter {
public:
    // Creates the file, replacing an old one. Throws std::runtime_error if it can't.
    FlowTapeWriter(const std::filesystem::path& path,
                   std::uint64_t seed,
                   std::uint64_t config_hash);

    // Times must not go back
    void add(std::int64_t t, const sim::Command& command);

    // Writes the record count. A tape without it (the run failed or was
    // stopped) is refused by read_flow_tape(). Throws if anything could not be
    // written, e.g. the disk is full.
    void finish();

    [[nodiscard]] std::uint64_t count() const { return count_; }

private:
    std::ofstream out_;
    std::uint64_t count_ = 0;
};

// Reads a whole tape into memory. Throws std::runtime_error with the reason if
// the file is not a complete, valid tape.
[[nodiscard]] FlowTape read_flow_tape(const std::filesystem::path& path);

}  // namespace si::bench
