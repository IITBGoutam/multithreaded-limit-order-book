// latency.hpp — collects per-order end-to-end latencies and computes percentiles.
//
// We store every sample (one int64 of nanoseconds each) and compute percentiles
// by sorting at the end. For 100k–1M orders this is a few MB and a single sort —
// simpler and more accurate than streaming estimators (t-digest, etc.), and the
// sort happens after the timed run so it does not perturb the measurement.
//
// Percentile convention: "nearest-rank". The p-th percentile is the sample at
// index ceil(p/100 * N) - 1 in the sorted array. p999 means the 99.9th
// percentile — the tail latency that matters for trading systems.
#pragma once

#include <vector>
#include <cstdint>
#include <algorithm>
#include <cstddef>

namespace lob {

struct LatencyStats {
    std::size_t count = 0;
    double mean_ns    = 0.0;
    std::int64_t p50  = 0;
    std::int64_t p90  = 0;
    std::int64_t p99  = 0;
    std::int64_t p999 = 0;
    std::int64_t max  = 0;
    std::int64_t min  = 0;
};

class LatencyRecorder {
public:
    void reserve(std::size_t n) { samples_.reserve(n); }

    void record(std::int64_t ns) { samples_.push_back(ns); }

    std::size_t size() const { return samples_.size(); }

    // Sorts the stored samples in place and returns the summary.
    LatencyStats compute() {
        LatencyStats s;
        if (samples_.empty()) return s;

        std::sort(samples_.begin(), samples_.end());
        s.count = samples_.size();
        s.min   = samples_.front();
        s.max   = samples_.back();

        long double sum = 0.0L;
        for (std::int64_t v : samples_) sum += static_cast<long double>(v);
        s.mean_ns = static_cast<double>(sum / static_cast<long double>(s.count));

        s.p50  = percentile(50.0);
        s.p90  = percentile(90.0);
        s.p99  = percentile(99.0);
        s.p999 = percentile(99.9);
        return s;
    }

private:
    // Nearest-rank percentile over the already-sorted samples_.
    std::int64_t percentile(double p) const {
        if (samples_.empty()) return 0;
        std::size_t rank = static_cast<std::size_t>((p / 100.0) * samples_.size());
        if (rank == 0) rank = 1;                      // ceil for the low tail
        if (rank > samples_.size()) rank = samples_.size();
        return samples_[rank - 1];
    }

    std::vector<std::int64_t> samples_;
};

} // namespace lob
