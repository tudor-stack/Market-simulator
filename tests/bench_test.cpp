#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <random>
#include <thread>
#include <vector>

#include "si/bench/latency_histogram.hpp"
#include "si/bench/tsc_clock.hpp"

using si::bench::LatencyHistogram;

namespace {

// Exact nearest-rank percentile of a sorted vector
std::uint64_t exact_percentile(const std::vector<std::uint64_t>& sorted, double q) {
    const auto rank = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::ceil(q * static_cast<double>(sorted.size()))));
    return sorted[rank - 1];
}

// Latency-like samples: mostly tens of ns with a long tail into microseconds
std::vector<std::uint64_t> latency_samples(std::size_t n, std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::vector<std::uint64_t> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        // exp(N(4, 1)) by hand, from two uniforms (Box-Muller)
        const double u1 = (static_cast<double>(rng() >> 11U) + 1.0) / 9007199254740993.0;
        const double u2 = static_cast<double>(rng() >> 11U) / 9007199254740992.0;
        const double z = std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
        out.push_back(static_cast<std::uint64_t>(std::exp(4.0 + z)));
    }
    return out;
}

}  // namespace

// --- Bucket layout ---------------------------------------------------------------

TEST(LatencyHistogram, SmallValuesAreExact) {
    for (std::uint64_t v = 0; v < 256; ++v) {
        const auto i = LatencyHistogram::bucket_index(v);
        ASSERT_EQ(LatencyHistogram::bucket_lower(i), v);
        ASSERT_EQ(LatencyHistogram::bucket_upper(i), v);
    }
}

TEST(LatencyHistogram, BucketsCoverEveryValueWithoutGaps) {
    std::uint64_t expected_lower = 0;
    for (std::size_t i = 0; i < LatencyHistogram::bucket_count(); ++i) {
        ASSERT_EQ(LatencyHistogram::bucket_lower(i), expected_lower) << "bucket " << i;
        ASSERT_GE(LatencyHistogram::bucket_upper(i), LatencyHistogram::bucket_lower(i));
        expected_lower = LatencyHistogram::bucket_upper(i) + 1;
    }
    EXPECT_EQ(expected_lower - 1, LatencyHistogram::kMaxValue);
}

TEST(LatencyHistogram, ValuesLandInTheirBucket) {
    std::mt19937_64 rng(1);
    for (int i = 0; i < 100'000; ++i) {
        const std::uint64_t v = rng() % LatencyHistogram::kMaxValue;
        const auto idx = LatencyHistogram::bucket_index(v);
        ASSERT_LE(LatencyHistogram::bucket_lower(idx), v);
        ASSERT_GE(LatencyHistogram::bucket_upper(idx), v);
    }
}

TEST(LatencyHistogram, BucketWidthStaysWithinRelativeError) {
    for (std::size_t i = 256; i < LatencyHistogram::bucket_count(); ++i) {
        const auto lower = static_cast<double>(LatencyHistogram::bucket_lower(i));
        const auto width = static_cast<double>(LatencyHistogram::bucket_upper(i)) - lower + 1;
        ASSERT_LE(width / lower, 1.0 / 128) << "bucket " << i;  // 2^(1 - 8)
    }
}

// --- Recording and percentiles ------------------------------------------------------

TEST(LatencyHistogram, EmptyHistogramReportsZeros) {
    const LatencyHistogram h;
    const auto s = h.summary();
    EXPECT_EQ(s.count, 0U);
    EXPECT_EQ(s.min, 0U);
    EXPECT_EQ(s.p50, 0U);
    EXPECT_EQ(s.max, 0U);
    EXPECT_EQ(s.mean, 0.0);
}

TEST(LatencyHistogram, PercentilesMatchSortedSamplesWithinOneBucket) {
    auto samples = latency_samples(200'000, 7);
    LatencyHistogram h;
    for (const auto v : samples) {
        h.record(v);
    }
    std::sort(samples.begin(), samples.end());

    for (const double q : {0.0, 0.5, 0.9, 0.99, 0.999, 1.0}) {
        const auto exact = exact_percentile(samples, q);
        const auto reported = h.percentile(q);
        const auto bucket = LatencyHistogram::bucket_index(exact);
        EXPECT_GE(reported, exact) << "q=" << q;
        EXPECT_LE(reported, LatencyHistogram::bucket_upper(bucket)) << "q=" << q;
    }
    EXPECT_EQ(h.min(), samples.front());
    EXPECT_EQ(h.max(), samples.back());
    EXPECT_NEAR(
        h.mean(),
        std::accumulate(samples.begin(), samples.end(), 0.0) / static_cast<double>(samples.size()),
        1e-6);
}

TEST(LatencyHistogram, SummaryMatchesPercentiles) {
    LatencyHistogram h;
    for (std::uint64_t v = 1; v <= 1'000; ++v) {
        h.record(v);
    }
    const auto s = h.summary();
    EXPECT_EQ(s.count, 1'000U);
    EXPECT_EQ(s.p50, h.percentile(0.5));
    EXPECT_EQ(s.p999, h.percentile(0.999));
    EXPECT_EQ(s.min, 1U);
    EXPECT_EQ(s.max, 1'000U);
}

TEST(LatencyHistogram, ClampsValuesAboveRange) {
    LatencyHistogram h;
    h.record(UINT64_MAX);
    EXPECT_EQ(h.max(), LatencyHistogram::kMaxValue);
    EXPECT_EQ(h.percentile(1.0), LatencyHistogram::kMaxValue);
}

TEST(LatencyHistogram, MergeEqualsRecordingEverythingInOne) {
    const auto samples = latency_samples(50'000, 3);
    LatencyHistogram all;
    LatencyHistogram first;
    LatencyHistogram second;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        all.record(samples[i]);
        (i % 2 == 0 ? first : second).record(samples[i]);
    }
    first.merge(second);
    EXPECT_EQ(first.count(), all.count());
    EXPECT_EQ(first.min(), all.min());
    EXPECT_EQ(first.max(), all.max());
    for (const double q : {0.5, 0.99, 0.999}) {
        EXPECT_EQ(first.percentile(q), all.percentile(q));
    }
}

TEST(LatencyHistogram, ResetClearsEverything) {
    LatencyHistogram h;
    for (std::uint64_t v = 0; v < 100; ++v) {
        h.record(v * 37);
    }
    h.reset();
    EXPECT_EQ(h.count(), 0U);
    EXPECT_EQ(h.max(), 0U);
    EXPECT_EQ(h.percentile(0.5), 0U);
    h.record(42);
    EXPECT_EQ(h.min(), 42U);
}

TEST(LatencyHistogram, LinearBucketsKeepEverySample) {
    const auto samples = latency_samples(20'000, 11);
    LatencyHistogram h;
    for (const auto v : samples) {
        h.record(v);
    }

    const auto buckets = h.linear_buckets(10, 40);  // 0..400 ns, rest in the last bucket
    ASSERT_EQ(buckets.size(), 40U);
    EXPECT_EQ(std::accumulate(buckets.begin(), buckets.end(), std::uint64_t{0}), h.count());

    LatencyHistogram exact;
    for (std::uint64_t v = 0; v < 100; ++v) {
        exact.record(v);
    }
    const auto ten = exact.linear_buckets(10, 10);
    for (const auto b : ten) {
        EXPECT_EQ(b, 10U);  // small values are exact
    }
}

// --- Clock ------------------------------------------------------------------------------

TEST(TscClock, IsCalibratedAndCheapToRead) {
    const si::bench::TscClock clock;
    EXPECT_GT(clock.ns_per_tick(), 0.0);
    EXPECT_LT(clock.to_ns(clock.overhead_ticks()), 1'000.0);  // a read is far below 1 us
}

TEST(TscClock, NeverGoesBackwards) {
    std::uint64_t prev = si::bench::TscClock::now();
    for (int i = 0; i < 100'000; ++i) {
        const std::uint64_t now = si::bench::TscClock::now();
        ASSERT_GE(now, prev);
        prev = now;
    }
}

TEST(TscClock, MeasuresASleepCloseToWallTime) {
    using namespace std::chrono;
    const si::bench::TscClock clock;

    const auto wall_start = steady_clock::now();
    const std::uint64_t start = si::bench::TscClock::now();
    std::this_thread::sleep_for(milliseconds(30));
    const std::uint64_t end = si::bench::TscClock::now();
    const auto wall_ns =
        static_cast<double>(duration_cast<nanoseconds>(steady_clock::now() - wall_start).count());

    const auto measured = static_cast<double>(clock.elapsed_ns(start, end));
    EXPECT_NEAR(measured, wall_ns, wall_ns * 0.1);
}

TEST(TscClock, ElapsedSubtractsTheReadCost) {
    const si::bench::TscClock clock;
    const std::uint64_t t = si::bench::TscClock::now();
    EXPECT_EQ(clock.elapsed_ns(t, t), 0U);
    EXPECT_EQ(clock.elapsed_ns(t, t + clock.overhead_ticks()), 0U);
}
