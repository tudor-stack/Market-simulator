#pragma once

// Latency histogram for recording millions of samples in a hot loop.
//
// Buckets are log-linear, as in HdrHistogram: values below 2^kPrecisionBits
// get one bucket each (exact); above that, every power of two is split into
// 2^(kPrecisionBits - 1) equal buckets, so a bucket is never wider than
// 2^(1 - kPrecisionBits) of its value (0.8% with 8 bits). All buckets are
// allocated up front; record() is a few integer operations and never
// allocates, so it can run inside the code being measured.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace si::bench {

// The numbers the API reports per command type (`latency_ns` in the result).
struct LatencySummary {
    std::uint64_t count = 0;
    double mean = 0;
    std::uint64_t min = 0;
    std::uint64_t p50 = 0;
    std::uint64_t p90 = 0;
    std::uint64_t p99 = 0;
    std::uint64_t p999 = 0;
    std::uint64_t max = 0;
};

class LatencyHistogram {
public:
    static constexpr unsigned kPrecisionBits = 8;
    static constexpr std::uint64_t kMaxValue = (std::uint64_t{1} << 40U) - 1;  // ~18 minutes in ns

    LatencyHistogram();

    // Records one value; values above kMaxValue count as kMaxValue.
    void record(std::uint64_t value) noexcept {
        const std::uint64_t v = value > kMaxValue ? kMaxValue : value;
        ++counts_[bucket_index(v)];
        ++count_;
        sum_ += v;
        if (v < min_) {
            min_ = v;
        }
        if (v > max_) {
            max_ = v;
        }
    }

    // Adds all samples of `other`, e.g. per-thread histograms into one.
    void merge(const LatencyHistogram& other) noexcept;

    void reset() noexcept;

    [[nodiscard]] std::uint64_t count() const noexcept { return count_; }
    [[nodiscard]] std::uint64_t min() const noexcept { return count_ == 0 ? 0 : min_; }
    [[nodiscard]] std::uint64_t max() const noexcept { return max_; }
    [[nodiscard]] double mean() const noexcept {
        return count_ == 0 ? 0.0 : static_cast<double>(sum_) / static_cast<double>(count_);
    }

    // Smallest recorded-bucket upper bound below which a fraction `q` (0..1) of
    // the samples fall, capped at max(); within one bucket of the exact value.
    [[nodiscard]] std::uint64_t percentile(double q) const noexcept;

    [[nodiscard]] LatencySummary summary() const noexcept;

    // Re-bins the samples into `bucket_count` equal buckets of `width` for a
    // bar chart; samples beyond the range land in the last bucket.
    [[nodiscard]] std::vector<std::uint64_t> linear_buckets(std::uint64_t width,
                                                            std::size_t bucket_count) const;

    // Bucket layout, exposed for tests. Inline because record() uses it.
    static std::size_t bucket_index(std::uint64_t value) noexcept {
        if (value < kSubBuckets) {
            return static_cast<std::size_t>(value);
        }
        const auto shift = static_cast<unsigned>(std::bit_width(value)) - kPrecisionBits;
        return static_cast<std::size_t>(shift * kHalf + (value >> shift));
    }
    static std::uint64_t bucket_lower(std::size_t index) noexcept;
    static std::uint64_t bucket_upper(std::size_t index) noexcept;  // inclusive
    static std::size_t bucket_count() noexcept;

private:
    static constexpr std::uint64_t kSubBuckets = std::uint64_t{1} << kPrecisionBits;
    static constexpr std::uint64_t kHalf = kSubBuckets / 2;

    std::vector<std::uint64_t> counts_;
    std::uint64_t count_ = 0;
    std::uint64_t sum_ = 0;
    std::uint64_t min_ = UINT64_MAX;
    std::uint64_t max_ = 0;
};

}  // namespace si::bench
