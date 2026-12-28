#include "si/bench/flow_tape.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace si::bench {

namespace {

constexpr std::string_view kMagic = "SIFLOWTP";
constexpr std::uint32_t kVersion = 1;
constexpr std::size_t kHeaderSize = 40;
constexpr std::size_t kRecordSize = 40;
constexpr std::size_t kCountOffset = 32;
constexpr std::uint64_t kUnfinished = UINT64_MAX;
constexpr std::int64_t kMaxTime = 129'600'000'000'000;  // 36 h: the longest run and burn-in

// Byte by byte, so the file is the same whatever machine writes it
template <class T>
void put(std::span<char> bytes, std::size_t offset, T value) {
    auto v = static_cast<std::uint64_t>(value);
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        bytes[offset + i] = static_cast<char>(static_cast<unsigned char>(v & 0xFFU));
        v >>= 8U;
    }
}

template <class T>
T get(std::span<const char> bytes, std::size_t offset) {
    std::uint64_t v = 0;
    for (std::size_t i = sizeof(T); i > 0; --i) {
        v = (v << 8U) | static_cast<unsigned char>(bytes[offset + i - 1]);
    }
    return static_cast<T>(v);
}

[[noreturn]] void bad_tape(const std::filesystem::path& path, const std::string& reason) {
    throw std::runtime_error(path.string() + ": " + reason);
}

}  // namespace

FlowTapeWriter::FlowTapeWriter(const std::filesystem::path& path,
                               std::uint64_t seed,
                               std::uint64_t config_hash)
    : out_(path, std::ios::binary | std::ios::trunc) {
    if (!out_) {
        throw std::runtime_error("could not create " + path.string());
    }
    std::array<char, kHeaderSize> header{};
    std::ranges::copy(kMagic, header.begin());
    put(header, 8, kVersion);
    put(header, 12, static_cast<std::uint32_t>(kRecordSize));
    put(header, 16, seed);
    put(header, 24, config_hash);
    put(header, kCountOffset, kUnfinished);
    out_.write(header.data(), header.size());
}

void FlowTapeWriter::add(std::int64_t t, const sim::Command& command) {
    std::array<char, kRecordSize> record{};
    put(record, 0, t);
    put(record, 8, command.id);
    put(record, 16, command.price);
    put(record, 24, command.qty);
    put(record, 32, static_cast<std::uint8_t>(command.type));
    put(record, 33, static_cast<std::uint8_t>(command.side));
    out_.write(record.data(), record.size());
    ++count_;
}

void FlowTapeWriter::finish() {
    std::array<char, sizeof(count_)> count{};
    put(count, 0, count_);
    out_.seekp(kCountOffset);
    out_.write(count.data(), count.size());
    out_.close();
    if (!out_) {
        throw std::runtime_error("could not write the whole tape");
    }
}

FlowTape read_flow_tape(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        bad_tape(path, "could not open the file");
    }

    std::array<char, kHeaderSize> header{};
    if (!in.read(header.data(), header.size()) ||
        std::string_view(header.data(), kMagic.size()) != kMagic) {
        bad_tape(path, "not an order-flow tape");
    }
    if (const auto version = get<std::uint32_t>(header, 8);
        version != kVersion || get<std::uint32_t>(header, 12) != kRecordSize) {
        bad_tape(path, "unsupported tape version " + std::to_string(version));
    }
    const auto count = get<std::uint64_t>(header, kCountOffset);
    if (count == kUnfinished) {
        bad_tape(path, "unfinished: the run that wrote it did not complete");
    }
    // Checked before allocating: a damaged count could ask for any size
    const std::uint64_t body = std::filesystem::file_size(path) - kHeaderSize;
    if (body % kRecordSize != 0 || body / kRecordSize != count) {
        bad_tape(path, "the file size does not match its record count");
    }

    FlowTape tape{
        .seed = get<std::uint64_t>(header, 16),
        .config_hash = get<std::uint64_t>(header, 24),
        .records = {},
    };
    tape.records.reserve(count);
    std::array<char, kRecordSize> record{};
    std::int64_t last = 0;
    for (std::uint64_t i = 0; i < count; ++i) {
        if (!in.read(record.data(), record.size())) {
            bad_tape(path, "could not read the file");
        }
        const auto t = get<std::int64_t>(record, 0);
        const auto type = get<std::uint8_t>(record, 32);
        const auto side = get<std::uint8_t>(record, 33);
        if (t < last || t > kMaxTime ||
            type > static_cast<std::uint8_t>(sim::CommandType::Cancel) ||
            side > static_cast<std::uint8_t>(sim::Side::Sell)) {
            bad_tape(path, "record " + std::to_string(i) + " is damaged");
        }
        last = t;
        tape.records.push_back({t,
                                sim::Command{
                                    .type = static_cast<sim::CommandType>(type),
                                    .id = get<sim::OrderId>(record, 8),
                                    .side = static_cast<sim::Side>(side),
                                    .price = get<std::int64_t>(record, 16),
                                    .qty = get<std::int64_t>(record, 24),
                                }});
    }
    return tape;
}

}  // namespace si::bench
