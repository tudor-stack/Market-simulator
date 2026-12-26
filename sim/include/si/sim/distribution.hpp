#pragma once

// The distributions from the config: latencies, order sizes, order depth.
// Plain value types; sampling goes through an explicit Rng so the caller
// decides which stream is used.

#include <cstdint>
#include <variant>

#include "si/sim/rng.hpp"

namespace si::sim {

// exp(N(mu, sigma)); the median is exp(mu)
struct Lognormal {
    double mu;
    double sigma;

    static Lognormal from_median(double median, double sigma);
};

// Uniform on [min, max)
struct Uniform {
    double min;
    double max;
};

struct Constant {
    double value;
};

// Number of failures before the first success: 0, 1, 2, ... with
// P(k) = (1 - p)^k * p. Used for how many levels away from the touch to quote.
struct Geometric {
    double p;
};

using Distribution = std::variant<Lognormal, Uniform, Constant, Geometric>;

double sample(const Distribution& dist, Rng& rng);

// A draw rounded to a whole number and kept in [lo, hi]. Long tails (a large
// sigma, a tiny p) can give values no integer holds, so they are cut here.
std::int64_t sample_int(const Distribution& dist, Rng& rng, std::int64_t lo, std::int64_t hi);

// Expected value, for tests and sanity checks.
double mean(const Distribution& dist);

}  // namespace si::sim
