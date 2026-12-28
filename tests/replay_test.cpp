#include "si/bench/replay.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "si/bench/command_latencies.hpp"
#include "si/bench/flow_tape.hpp"
#include "si/bench/tsc_clock.hpp"
#include "si/sim/agents/fake_book.hpp"
#include "si/sim/rng.hpp"

namespace {

using namespace si::bench;
namespace sim = si::sim;
using sim::Command;
using sim::CommandType;
using sim::Side;

// A file name of its own per test: ctest runs them in parallel
class TapeFile : public testing::Test {
protected:
    TapeFile()
        : path_(std::filesystem::temp_directory_path() /
                (std::string("si_") +
                 testing::UnitTest::GetInstance()->current_test_info()->name() + ".tape")) {}
    ~TapeFile() override {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    void write(const FlowTape& tape) const {
        FlowTapeWriter writer(path_, tape.seed, tape.config_hash);
        for (const FlowRecord& r : tape.records) {
            writer.add(r.t, r.command);
        }
        writer.finish();
    }

    [[nodiscard]] std::string bytes() const {
        std::ifstream in(path_, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    void write_bytes(const std::string& bytes) const {
        std::ofstream(path_, std::ios::binary) << bytes;
    }

    // The reason read_flow_tape() refuses the file, empty if it doesn't
    [[nodiscard]] std::string refusal() const {
        try {
            (void)read_flow_tape(path_);
            return "";
        } catch (const std::runtime_error& e) {
            return e.what();
        }
    }

    std::filesystem::path path_;
};

using FlowTapeFile = TapeFile;

// Limits around 1,000 ticks, some crossing, plus IOC, market and cancels
FlowTape random_tape(std::size_t n, std::uint64_t seed) {
    sim::Rng rng(seed);
    FlowTape tape{.seed = seed, .config_hash = 0xFEDC'BA98'7654'3210ULL, .records = {}};
    std::int64_t t = 0;
    for (std::size_t i = 1; i <= n; ++i) {
        t += static_cast<std::int64_t>(rng() % 20'000);
        const std::uint64_t kind = rng() % 10;
        Command c{
            .type = CommandType::Limit,
            .id = i,
            .side = rng() % 2 == 0 ? Side::Buy : Side::Sell,
            .price = 990 + static_cast<std::int64_t>(rng() % 21),
            .qty = 1 + static_cast<std::int64_t>(rng() % 100),
        };
        if (kind == 7) {
            c.type = CommandType::Ioc;
        } else if (kind == 8) {
            c.type = CommandType::Market;
        } else if (kind == 9) {
            c = Command{.type = CommandType::Cancel, .id = 1 + rng() % i};
        }
        tape.records.push_back({t, c});
    }
    return tape;
}

const TscClock& tsc() {
    static const TscClock instance;
    return instance;
}

bool same(const FlowRecord& a, const FlowRecord& b) {
    return a.t == b.t && a.command.type == b.command.type && a.command.id == b.command.id &&
           a.command.side == b.command.side && a.command.price == b.command.price &&
           a.command.qty == b.command.qty;
}

}  // namespace

// --- The file ----------------------------------------------------------------------

TEST_F(FlowTapeFile, ReadsBackWhatWasWritten) {
    FlowTape tape = random_tape(1'000, 1);
    // Extreme values survive too
    tape.records.push_back(
        {129'600'000'000'000, {CommandType::Limit, UINT64_MAX, Side::Sell, INT64_MAX, INT64_MIN}});
    write(tape);

    const FlowTape read = read_flow_tape(path_);
    EXPECT_EQ(read.seed, tape.seed);
    EXPECT_EQ(read.config_hash, tape.config_hash);
    EXPECT_TRUE(std::ranges::equal(read.records, tape.records, same));
    EXPECT_EQ(std::filesystem::file_size(path_), 40U + 40U * tape.records.size());
}

// The format is fixed: a tape written by an old build must still be readable
TEST_F(FlowTapeFile, LayoutOnDisk) {
    write({.seed = 0x0102,
           .config_hash = 0x0304,
           .records = {{5, {CommandType::Cancel, 6, Side::Sell, -2, 7}}}});

    const std::string zeros(6, '\0');
    const std::string expected = "SIFLOWTP" + std::string("\x01\0\0\0\x28\0\0\0", 8) +  //
                                 "\x02\x01" + zeros +                                   // seed
                                 "\x04\x03" + zeros +                                   // hash
                                 std::string("\x01\0", 2) + zeros +                     // count
                                 std::string("\x05\0", 2) + zeros +                     // t
                                 std::string("\x06\0", 2) + zeros +                     // id
                                 "\xFE" + std::string(7, '\xFF') +                      // price
                                 std::string("\x07\0", 2) + zeros +                     // qty
                                 "\x03\x01" + zeros;  // type, side, padding
    EXPECT_EQ(bytes(), expected);
}

TEST_F(FlowTapeFile, RefusesAnUnfinishedTape) {
    {
        FlowTapeWriter writer(path_, 1, 2);
        writer.add(0, {CommandType::Limit, 1, Side::Buy, 100, 1});
    }  // no finish(): the run failed
    EXPECT_NE(refusal().find("unfinished"), std::string::npos) << refusal();
}

TEST_F(FlowTapeFile, RefusesDamagedFiles) {
    EXPECT_NE(refusal().find("could not open"), std::string::npos);

    write(random_tape(10, 2));
    const std::string good = bytes();
    ASSERT_EQ(refusal(), "");

    const auto refuses = [&](const std::string& damaged, const std::string& reason) {
        write_bytes(damaged);
        EXPECT_NE(refusal().find(reason), std::string::npos) << reason << " / " << refusal();
    };
    const auto with = [&](std::size_t offset, char value) {
        std::string s = good;
        s[offset] = value;
        return s;
    };
    refuses("", "not an order-flow tape");
    refuses(good.substr(0, 39), "not an order-flow tape");
    refuses(with(0, 'X'), "not an order-flow tape");
    refuses(with(8, 2), "unsupported tape version 2");
    refuses(good.substr(0, good.size() - 1), "does not match its record count");
    refuses(good + std::string(40, '\0'), "does not match its record count");
    refuses(with(38, 1), "does not match its record count");    // huge count, nothing allocated
    refuses(with(40 + 32, 4), "record 0 is damaged");           // no such command type
    refuses(with(40 + 33, 2), "record 0 is damaged");           // no such side
    refuses(with(40 + 40 + 7, '\x80'), "record 1 is damaged");  // negative time
}

TEST_F(FlowTapeFile, ReportsAPathItCanNotCreate) {
    EXPECT_THROW(FlowTapeWriter(path_ / "no" / "such.tape", 1, 2), std::runtime_error);
}

// --- Replay ------------------------------------------------------------------------

TEST(Replay, SameFillsEveryTimeWhateverTheSpeed) {
    const FlowTape tape = random_tape(20'000, 3);
    const auto first = replay<sim::FakeBook>(tape, tsc(), kNoWaiting);
    const auto second = replay<sim::FakeBook>(tape, tsc(), kNoWaiting);
    const auto paced = replay<sim::FakeBook>(tape, tsc(), 10.0);
    EXPECT_GT(first.trades, 1'000U);
    EXPECT_EQ(second.checksum, first.checksum);
    EXPECT_EQ(paced.checksum, first.checksum);
    EXPECT_EQ(paced.trades, first.trades);
}

// Pins the behaviour of the book: a change here means it fills differently
TEST(Replay, KnownFills) {
    const FlowTape tape{.records = {
                            {0, {CommandType::Limit, 1, Side::Sell, 101, 5}},
                            {1, {CommandType::Limit, 2, Side::Sell, 101, 5}},
                            {2, {CommandType::Ioc, 3, Side::Buy, 101, 7}},
                            {3, {CommandType::Cancel, 2}},
                        }};
    FillChecksum expected;
    expected.add({1, Side::Sell, 101, 5, true, true});
    expected.add({3, Side::Buy, 101, 5, false, false});
    expected.add({2, Side::Sell, 101, 2, false, true});
    expected.add({3, Side::Buy, 101, 2, true, false});
    expected.add({2, Side::Sell, 0, 0, true, false});

    const auto result = replay<sim::FakeBook>(tape, tsc(), kNoWaiting);
    EXPECT_EQ(result.checksum, expected.value());
    EXPECT_EQ(result.trades, 2U);
}

TEST(Replay, ChecksumDependsOnEveryFieldAndOnTheOrder) {
    const sim::Fill base{1, Side::Buy, 100, 5, false, false};
    const auto sum = [](std::initializer_list<sim::Fill> fills) {
        FillChecksum c;
        for (const sim::Fill& f : fills) {
            c.add(f);
        }
        return c.value();
    };
    std::vector<std::uint64_t> sums = {
        sum({}),
        sum({base}),
        sum({{2, Side::Buy, 100, 5, false, false}}),
        sum({{1, Side::Sell, 100, 5, false, false}}),
        sum({{1, Side::Buy, 101, 5, false, false}}),
        sum({{1, Side::Buy, 100, 6, false, false}}),
        sum({{1, Side::Buy, 100, 5, true, false}}),
        sum({{1, Side::Buy, 100, 5, false, true}}),
        sum({base, {2, Side::Buy, 100, 5, false, false}}),
        sum({{2, Side::Buy, 100, 5, false, false}, base}),
    };
    std::ranges::sort(sums);
    EXPECT_EQ(std::ranges::adjacent_find(sums), sums.end());
}

TEST(Replay, CountsEveryCommandUnderItsType) {
    const FlowTape tape = random_tape(5'000, 4);
    const auto cancels = std::ranges::count_if(
        tape.records, [](const FlowRecord& r) { return r.command.type == CommandType::Cancel; });
    const auto r = replay<sim::FakeBook>(tape, tsc(), kNoWaiting);
    EXPECT_EQ(r.commands, 5'000U);
    for (const CommandLatencies* l : {&r.service, &r.response}) {
        EXPECT_EQ(l->overall.count(), 5'000U);
        EXPECT_EQ(l->cancel.count(), static_cast<std::uint64_t>(cancels));
        EXPECT_EQ(l->limit_resting.count() + l->limit_crossing.count() + l->cancel.count(), 5'000U);
    }
}

TEST(Replay, EmptyTape) {
    const auto r = replay<sim::FakeBook>(FlowTape{}, tsc(), 1.0);
    EXPECT_EQ(r.commands, 0U);
    EXPECT_EQ(r.trades, 0U);
    EXPECT_EQ(r.commands_per_sec(), 0.0);
}

// --- Open loop ---------------------------------------------------------------------

// Takes a fixed time per command, whatever the command is
template <std::uint64_t Micros>
struct SlowBook {
    struct Events {
        std::vector<sim::Fill> fills;
        std::vector<sim::Print> prints;
        void clear() {}
    };
    static void execute(std::int64_t /*t*/, const Command& /*command*/, Events& /*out*/) {
        const std::uint64_t start = TscClock::now();
        while (tsc().elapsed_ns(start, TscClock::now()) < Micros * 1'000) {
        }
    }
};

FlowTape evenly_spaced(std::size_t n, std::int64_t gap_ns) {
    FlowTape tape;
    for (std::size_t i = 0; i < n; ++i) {
        tape.records.push_back({1'000'000 + static_cast<std::int64_t>(i) * gap_ns, {}});
    }
    return tape;
}

TEST(Replay, KeepsTheTimesOfTheTape) {
    const FlowTape tape = evenly_spaced(100, 1'000'000);  // 99 ms
    EXPECT_GE(replay<sim::FakeBook>(tape, tsc(), 1.0).elapsed_ns, 98'000'000U);
    const auto fast = replay<sim::FakeBook>(tape, tsc(), 10.0);
    EXPECT_GE(fast.elapsed_ns, 9'800'000U);
}

// 100 commands due 50 us apart, each taking 100 us: command i ends 50 us later
// after its due time than the one before, so the last waits about 5 ms. A
// closed loop would report 100 us for all of them.
TEST(Replay, FallingBehindShowsInTheResponseTime) {
    const auto r = replay<SlowBook<100>>(evenly_spaced(100, 50'000), tsc(), 1.0);
    EXPECT_GE(r.service.overall.min(), 99'000U);
    EXPECT_GE(r.response.overall.max(), 5'000'000U);
    EXPECT_GE(r.response.overall.percentile(0.5), 2'500'000U);
    EXPECT_GE(r.response.overall.min(), r.service.overall.min());
}
