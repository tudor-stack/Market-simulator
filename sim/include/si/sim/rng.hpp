#pragma once

// Deterministic random numbers for the simulation.
//
// Same seed and stream give the same sequence on every compiler and standard
// library: the generator (xoshiro256**) and every transform below are written
// out here, because the std:: distributions are implementation-defined and
// give different values on MSVC and libstdc++.
//
// Each source of randomness (the fundamental process, each agent) gets its own
// stream, so adding or removing one agent doesn't change what the others draw.

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>

namespace si::sim {

// Splits one 64-bit value into well-mixed ones; used for seeding only.
constexpr std::uint64_t splitmix64(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

class Rng {
public:
    using result_type = std::uint64_t;

    // `stream` selects an independent sequence for the same `seed`.
    explicit constexpr Rng(std::uint64_t seed, std::uint64_t stream = 0) {
        std::uint64_t mix = stream;
        std::uint64_t sm = seed ^ splitmix64(mix);
        for (auto& word : s_) {
            word = splitmix64(sm);
        }
    }

    static constexpr result_type min() { return 0; }
    static constexpr result_type max() { return std::numeric_limits<result_type>::max(); }

    // xoshiro256** (Blackman & Vigna)
    constexpr result_type operator()() {
        const std::uint64_t result = rotl(s_[1] * 5, 7) * 9;
        const std::uint64_t t = s_[1] << 17U;
        s_[2] ^= s_[0];
        s_[3] ^= s_[1];
        s_[1] ^= s_[2];
        s_[0] ^= s_[3];
        s_[2] ^= t;
        s_[3] = rotl(s_[3], 45);
        return result;
    }

    // Uniform in [0, 1), 53 bits of precision.
    double uniform() {
        constexpr double scale = 1.0 / static_cast<double>(std::uint64_t{1} << 53U);
        return static_cast<double>((*this)() >> 11U) * scale;
    }

    // Uniform integer in [lo, hi], inclusive.
    std::int64_t uniform_int(std::int64_t lo, std::int64_t hi) {
        const auto span = static_cast<double>(hi - lo) + 1.0;
        return lo + static_cast<std::int64_t>(uniform() * span);
    }

    bool bernoulli(double p) { return uniform() < p; }

    // Standard normal (Box-Muller, one value per call).
    double normal() {
        const double u = 1.0 - uniform();  // (0, 1], avoids log(0)
        return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * uniform());
    }

    // Exponential with the given rate (mean 1 / rate); inter-arrival times.
    double exponential(double rate) { return -std::log(1.0 - uniform()) / rate; }

private:
    static constexpr std::uint64_t rotl(std::uint64_t x, unsigned k) {
        return (x << k) | (x >> (64U - k));
    }

    std::array<std::uint64_t, 4> s_{};
};

// Stream ids. Agents get one stream each: agent_stream(population, index).
inline constexpr std::uint64_t kFundamentalStream = 1;
inline constexpr std::uint64_t kVolatilityStream = 2;

constexpr std::uint64_t agent_stream(std::uint64_t population, std::uint64_t index) {
    return (std::uint64_t{1} << 63U) | (population << 40U) | index;
}

}  // namespace si::sim
