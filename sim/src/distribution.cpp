#include "si/sim/distribution.hpp"

#include <cmath>
#include <cstdint>
#include <variant>

namespace si::sim {
namespace {

template <typename... Fs>
struct Overloaded : Fs... {
    using Fs::operator()...;
};

// std::llround without the library call; x must fit in an int64. Halves go away
// from zero, and x - whole is exact, so the result is always the same.
std::int64_t round_half_away(double x) {
    const auto whole = static_cast<std::int64_t>(x);
    const double rest = x - static_cast<double>(whole);
    return whole + static_cast<std::int64_t>(rest >= 0.5) - static_cast<std::int64_t>(rest <= -0.5);
}

}  // namespace

Lognormal Lognormal::from_median(double median, double sigma) {
    return {std::log(median), sigma};
}

double sample(const Distribution& dist, Rng& rng) {
    return std::visit(
        Overloaded{
            [&](const Lognormal& d) { return std::exp(d.mu + d.sigma * rng.normal()); },
            [&](const Uniform& d) { return d.min + (d.max - d.min) * rng.uniform(); },
            [](const Constant& d) { return d.value; },
            [&](const Geometric& d) {
                if (d.p >= 1.0) {
                    return 0.0;
                }
                // Inverse transform: floor(ln(U) / ln(1 - p)), U in (0, 1]
                return std::floor(std::log(1.0 - rng.uniform()) / std::log1p(-d.p));
            },
        },
        dist);
}

std::int64_t sample_int(const Distribution& dist, Rng& rng, std::int64_t lo, std::int64_t hi) {
    const double x = sample(dist, rng);
    if (x >= static_cast<double>(hi)) {
        return hi;
    }
    // Written so that NaN also ends up at lo
    return x > static_cast<double>(lo) ? round_half_away(x) : lo;
}

double mean(const Distribution& dist) {
    return std::visit(
        Overloaded{
            [](const Lognormal& d) { return std::exp(d.mu + 0.5 * d.sigma * d.sigma); },
            [](const Uniform& d) { return 0.5 * (d.min + d.max); },
            [](const Constant& d) { return d.value; },
            [](const Geometric& d) { return (1.0 - d.p) / d.p; },
        },
        dist);
}

}  // namespace si::sim
