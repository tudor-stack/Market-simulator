#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

#include "si/sim/distribution.hpp"
#include "si/sim/event_queue.hpp"
#include "si/sim/fundamental.hpp"
#include "si/sim/rng.hpp"

using si::sim::Rng;

namespace {

constexpr int kSamples = 200'000;

template <typename F>
double sample_mean(F draw, int n = kSamples) {
    double sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += draw();
    }
    return sum / n;
}

}  // namespace

// --- Rng ---------------------------------------------------------------------

// Fixed outputs for seed 42. If this fails on some compiler or platform, runs
// with the same seed are no longer reproducible there.
TEST(Rng, SameOutputOnEveryPlatform) {
    Rng rng(42);
    EXPECT_EQ(rng(), 0x1ff785474f113b15ULL);
    EXPECT_EQ(rng(), 0x4b7867ceff5d8325ULL);
    EXPECT_EQ(rng(), 0x90ca7a95a9909966ULL);
    EXPECT_EQ(Rng(42, 7)(), 0x24bfb39aeb008c15ULL);
}

TEST(Rng, SameSeedAndStreamRepeat) {
    Rng a(7, 3);
    Rng b(7, 3);
    for (int i = 0; i < 1000; ++i) {
        ASSERT_EQ(a(), b());
    }
}

TEST(Rng, StreamsAndSeedsDiffer) {
    EXPECT_NE(Rng(7, 1)(), Rng(7, 2)());
    EXPECT_NE(Rng(7, 1)(), Rng(8, 1)());
    EXPECT_NE(si::sim::agent_stream(0, 1), si::sim::agent_stream(1, 0));
}

TEST(Rng, UniformStaysInRange) {
    Rng rng(1);
    for (int i = 0; i < kSamples; ++i) {
        const double u = rng.uniform();
        ASSERT_GE(u, 0.0);
        ASSERT_LT(u, 1.0);
    }
    for (int i = 0; i < 10'000; ++i) {
        const auto k = rng.uniform_int(-2, 3);
        ASSERT_GE(k, -2);
        ASSERT_LE(k, 3);
    }
}

TEST(Rng, MomentsMatch) {
    Rng rng(2);
    EXPECT_NEAR(sample_mean([&] { return rng.uniform(); }), 0.5, 0.005);

    double sum = 0;
    double sum_sq = 0;
    for (int i = 0; i < kSamples; ++i) {
        const double z = rng.normal();
        sum += z;
        sum_sq += z * z;
    }
    EXPECT_NEAR(sum / kSamples, 0.0, 0.01);
    EXPECT_NEAR(sum_sq / kSamples, 1.0, 0.02);

    EXPECT_NEAR(sample_mean([&] { return rng.exponential(4.0); }), 0.25, 0.005);
    EXPECT_NEAR(sample_mean([&] { return rng.bernoulli(0.3) ? 1.0 : 0.0; }), 0.3, 0.005);
}

// --- Distributions -------------------------------------------------------------

TEST(Distribution, SampleMeansMatchExpected) {
    Rng rng(3);
    const std::vector<si::sim::Distribution> dists = {
        si::sim::Lognormal{4.0, 1.0},
        si::sim::Uniform{10.0, 20.0},
        si::sim::Constant{7.0},
        si::sim::Geometric{0.4},
    };
    for (const auto& d : dists) {
        const double expected = si::sim::mean(d);
        EXPECT_NEAR(
            sample_mean([&] { return si::sim::sample(d, rng); }), expected, expected * 0.02 + 1e-9);
    }
}

TEST(Distribution, LognormalFromMedian) {
    Rng rng(4);
    const auto d = si::sim::Lognormal::from_median(500'000.0, 0.8);
    int below = 0;
    for (int i = 0; i < kSamples; ++i) {
        if (si::sim::sample(d, rng) < 500'000.0) {
            ++below;
        }
    }
    EXPECT_NEAR(static_cast<double>(below) / kSamples, 0.5, 0.005);
}

TEST(Distribution, GeometricGivesWholeNumbersFromZero) {
    Rng rng(5);
    const si::sim::Distribution d = si::sim::Geometric{0.4};
    int zeros = 0;
    for (int i = 0; i < kSamples; ++i) {
        const double k = si::sim::sample(d, rng);
        ASSERT_GE(k, 0.0);
        ASSERT_EQ(k, std::floor(k));
        if (k == 0.0) {
            ++zeros;
        }
    }
    EXPECT_NEAR(static_cast<double>(zeros) / kSamples, 0.4, 0.005);  // P(0) = p
}

// --- Fundamental value -----------------------------------------------------------

TEST(Distribution, SampleIntStaysInRange) {
    Rng rng(4);
    // e^(40 z) is often past what an int64 holds; p = 0 has no finite value
    for (const si::sim::Distribution& dist : {si::sim::Distribution{si::sim::Lognormal{40.0, 40.0}},
                                              si::sim::Distribution{si::sim::Geometric{0.0}}}) {
        for (int i = 0; i < 1'000; ++i) {
            const std::int64_t x = si::sim::sample_int(dist, rng, 1, 1'000);
            ASSERT_GE(x, 1);
            ASSERT_LE(x, 1'000);
        }
    }
    EXPECT_EQ(si::sim::sample_int(si::sim::Constant{2.6}, rng, 0, 10), 3);
    EXPECT_EQ(si::sim::sample_int(si::sim::Constant{-5.0}, rng, 0, 10), 0);
}

TEST(Fundamental, ConstantWithoutVolatilityOrJumps) {
    si::sim::FundamentalProcess v({10'000, 0, 0, 0}, 1);
    EXPECT_EQ(v.value_at(0), 10'000);
    EXPECT_EQ(v.value_at(60'000'000'000), 10'000);
}

TEST(Fundamental, PathDoesNotDependOnWhenItIsQueried) {
    const si::sim::FundamentalParams params{10'000, 0.0005, 0.5, 20};
    si::sim::FundamentalProcess dense(params, 9);
    si::sim::FundamentalProcess sparse(params, 9);

    for (std::int64_t t = 0; t <= 10'000'000'000; t += 1'000'000) {
        const double a = dense.value_at(t);
        if (t % 100'000'000 == 0) {
            ASSERT_EQ(a, sparse.value_at(t)) << "at t=" << t;
        }
    }
}

TEST(Fundamental, RealizedVolatilityMatches) {
    const double sigma = 0.0005;
    si::sim::FundamentalProcess v({10'000, sigma, 0, 0}, 11);

    // Per-second log returns over one hour
    double sum_sq = 0;
    double prev = v.value_at(0);
    constexpr int kSeconds = 3'600;
    for (int s = 1; s <= kSeconds; ++s) {
        const double cur = v.value_at(static_cast<std::int64_t>(s) * 1'000'000'000);
        const double r = std::log(cur / prev);
        sum_sq += r * r;
        prev = cur;
    }
    EXPECT_NEAR(std::sqrt(sum_sq / kSeconds), sigma, sigma * 0.05);
}

// Volatility that varies must not change V when it is off, and must keep the
// configured volatility on average when it is on
TEST(Fundamental, VaryingVolatilityKeepsTheConfiguredAverage) {
    const double sigma = 0.0005;
    double sum_sq = 0;
    int count = 0;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        si::sim::FundamentalProcess v({.initial_ticks = 10'000,
                                       .volatility_per_sec = sigma,
                                       .jump_rate_per_sec = 0,
                                       .jump_size_ticks = 0,
                                       .volatility_variation = 0.5,
                                       .volatility_memory_sec = 5},
                                      seed);
        double prev = v.value_at(0);
        for (int s = 1; s <= 1'000; ++s, ++count) {
            const double cur = v.value_at(static_cast<std::int64_t>(s) * 1'000'000'000);
            const double r = std::log(cur / prev);
            sum_sq += r * r;
            prev = cur;
        }
    }
    EXPECT_NEAR(std::sqrt(sum_sq / count), sigma, sigma * 0.05);
}

TEST(Fundamental, VaryingVolatilityClusters) {
    // Mean autocorrelation of the size of 1 s returns over lags 11 to 20
    const auto clustering = [](double variation) {
        si::sim::FundamentalProcess v({.initial_ticks = 10'000,
                                       .volatility_per_sec = 0.0005,
                                       .jump_rate_per_sec = 0,
                                       .jump_size_ticks = 0,
                                       .volatility_variation = variation,
                                       .volatility_memory_sec = 60},
                                      21);
        std::vector<double> sizes;
        double prev = v.value_at(0);
        for (std::int64_t s = 1; s <= 7'200; ++s) {
            const double cur = v.value_at(s * 1'000'000'000);
            sizes.push_back(std::abs(std::log(cur / prev)));
            prev = cur;
        }
        const double mean =
            std::accumulate(sizes.begin(), sizes.end(), 0.0) / static_cast<double>(sizes.size());
        double variance = 0;
        double covariance = 0;
        for (std::size_t i = 20; i < sizes.size(); ++i) {
            variance += (sizes[i] - mean) * (sizes[i] - mean);
            for (std::size_t lag = 11; lag <= 20; ++lag) {
                covariance += (sizes[i] - mean) * (sizes[i - lag] - mean) / 10;
            }
        }
        return covariance / variance;
    };
    // Theory: (exp(0.25 * 0.77) - 1) / (pi / 2 * exp(0.25) - 1) = 0.21
    EXPECT_NEAR(clustering(0.5), 0.21, 0.07);
    EXPECT_NEAR(clustering(0), 0, 0.02);
}

TEST(Fundamental, VolatilityMemoryMustBePositive) {
    EXPECT_THROW(si::sim::FundamentalProcess({.initial_ticks = 10'000,
                                              .volatility_per_sec = 0.0005,
                                              .jump_rate_per_sec = 0,
                                              .jump_size_ticks = 0,
                                              .volatility_variation = 0.5},
                                             1),
                 std::invalid_argument);
}

TEST(Fundamental, JumpsArriveAtRateWithFixedSize) {
    si::sim::FundamentalProcess v({10'000, 0, 2.0, 15}, 13);
    double prev = v.value_at(0);
    for (std::int64_t t = 1'000'000; t <= 1'000'000'000'000; t += 1'000'000'000) {  // 1000 s
        const double cur = v.value_at(t);
        const double change = std::abs(cur - prev);
        ASSERT_EQ(std::fmod(change, 15.0), 0.0);  // only whole jumps, no diffusion
        prev = cur;
    }
    EXPECT_NEAR(static_cast<double>(v.jump_count()), 2'000, 150);  // 2/s over 1000 s
}

TEST(Fundamental, RejectsGoingBackInTime) {
    si::sim::FundamentalProcess v({10'000, 0.0002, 0, 0}, 1);
    v.value_at(5'000'000);
    EXPECT_THROW(v.value_at(4'000'000), std::invalid_argument);
}

// --- Event queue -------------------------------------------------------------------

TEST(EventQueue, PopsInTimeOrderAndAdvancesClock) {
    si::sim::EventQueue<std::string> q;
    q.push(30, "c");
    q.push(10, "a");
    q.push(20, "b");

    EXPECT_EQ(q.next_time(), 10);
    EXPECT_EQ(q.pop().payload, "a");
    EXPECT_EQ(q.now(), 10);
    EXPECT_EQ(q.pop().payload, "b");
    EXPECT_EQ(q.pop().payload, "c");
    EXPECT_EQ(q.now(), 30);
    EXPECT_TRUE(q.empty());
}

TEST(EventQueue, SameTimeKeepsPushOrder) {
    si::sim::EventQueue<int> q;
    for (int i = 0; i < 1'000; ++i) {
        q.push(5, i);
    }
    for (int i = 0; i < 1'000; ++i) {
        ASSERT_EQ(q.pop().payload, i);
    }
}

TEST(EventQueue, InterleavedPushesStayOrdered) {
    si::sim::EventQueue<int> q;
    Rng rng(17);
    for (int i = 0; i < 100; ++i) {
        q.push(rng.uniform_int(0, 1'000), i);
    }

    std::int64_t last = 0;
    while (!q.empty()) {
        const auto e = q.pop();
        ASSERT_GE(e.time_ns, last);
        last = e.time_ns;
        if (rng.bernoulli(0.5)) {
            q.push(last + rng.uniform_int(0, 50), -1);  // agents react later
        }
        if (q.size() > 10'000) {
            break;
        }
    }
}

TEST(EventQueue, TakenSequenceNumbersKeepTheirPlace) {
    si::sim::EventQueue<int> q;
    q.push(5, 0);
    const std::uint64_t between = q.take_seq();
    q.push(5, 1);
    EXPECT_LT(q.pop().seq, between);
    EXPECT_GT(q.pop().seq, between);
}

TEST(EventQueue, RejectsEventsInThePast) {
    si::sim::EventQueue<int> q;
    q.push(100, 1);
    q.pop();
    EXPECT_THROW(q.push(99, 2), std::logic_error);
    EXPECT_NO_THROW(q.push(100, 3));
    EXPECT_THROW(si::sim::EventQueue<int>{}.pop(), std::logic_error);
}
