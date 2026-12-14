#include "si/bench/latency_histogram.hpp"

#include <algorithm>
#include <cmath>

namespace si::bench {

LatencyHistogram::LatencyHistogram() : counts_(bucket_count(), 0) {}

std::size_t LatencyHistogram::bucket_count() noexcept {
    return bucket_index(kMaxValue) + 1;
}

std::uint64_t LatencyHistogram::bucket_lower(std::size_t index) noexcept {
    if (index < kSubBuckets) {
        return index;
    }
    const auto shift = static_cast<unsigned>(index / kHalf) - 1;
    const std::uint64_t mantissa = index % kHalf + kHalf;
    return mantissa << shift;
}

std::uint64_t LatencyHistogram::bucket_upper(std::size_t index) noexcept {
    if (index < kSubBuckets) {
        return index;
    }
    const auto shift = static_cast<unsigned>(index / kHalf) - 1;
    const std::uint64_t mantissa = index % kHalf + kHalf;
    return ((mantissa + 1) << shift) - 1;
}

void LatencyHistogram::merge(const LatencyHistogram& other) noexcept {
    for (std::size_t i = 0; i < counts_.size(); ++i) {
        counts_[i] += other.counts_[i];
    }
    count_ += other.count_;
    sum_ += other.sum_;
    min_ = std::min(min_, other.min_);
    max_ = std::max(max_, other.max_);
}

void LatencyHistogram::reset() noexcept {
    std::fill(counts_.begin(), counts_.end(), 0);
    count_ = 0;
    sum_ = 0;
    min_ = UINT64_MAX;
    max_ = 0;
}

std::uint64_t LatencyHistogram::percentile(double q) const noexcept {
    if (count_ == 0) {
        return 0;
    }
    q = std::clamp(q, 0.0, 1.0);
    // Rank of the sample we want, 1-based, as in "nearest rank"
    const auto rank = std::max<std::uint64_t>(
        1, static_cast<std::uint64_t>(std::ceil(q * static_cast<double>(count_))));
    std::uint64_t seen = 0;
    for (std::size_t i = 0; i < counts_.size(); ++i) {
        seen += counts_[i];
        if (seen >= rank) {
            return std::min(bucket_upper(i), max_);
        }
    }
    return max_;
}

LatencySummary LatencyHistogram::summary() const noexcept {
    return LatencySummary{
        .count = count_,
        .mean = mean(),
        .min = min(),
        .p50 = percentile(0.50),
        .p90 = percentile(0.90),
        .p99 = percentile(0.99),
        .p999 = percentile(0.999),
        .max = max_,
    };
}

std::vector<std::uint64_t> LatencyHistogram::linear_buckets(std::uint64_t width,
                                                            std::size_t bucket_count) const {
    std::vector<std::uint64_t> out(bucket_count, 0);
    if (width == 0 || bucket_count == 0) {
        return out;
    }
    for (std::size_t i = 0; i < counts_.size(); ++i) {
        if (counts_[i] == 0) {
            continue;
        }
        // Each log-linear bucket goes where its midpoint falls
        const std::uint64_t mid = bucket_lower(i) + (bucket_upper(i) - bucket_lower(i)) / 2;
        const std::size_t target = std::min<std::uint64_t>(mid / width, bucket_count - 1);
        out[target] += counts_[i];
    }
    return out;
}

}  // namespace si::bench
