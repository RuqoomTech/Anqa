// Frame times (#43): a histogram of 0.1 ms buckets up to 50 ms, longer frames in one overflow
// bucket, so adding a frame never allocates. Percentiles are nearest-rank, to the bucket's
// upper edge (never above the longest frame seen).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace anqa_run {

struct FrameStats {
    static constexpr uint64_t kBucketNs = 100'000;
    static constexpr std::size_t kBuckets = 500;  // plus the overflow bucket

    uint32_t bucket[kBuckets + 1] = {};
    uint64_t count = 0;
    uint64_t missed = 0;  // frames longer than 1.5 refresh periods: at least one refresh shown twice
    uint64_t max_ns = 0;

    void add(uint64_t ns, uint64_t period_ns) {
        ++bucket[std::min<uint64_t>(ns / kBucketNs, kBuckets)];
        ++count;
        if (ns * 2 > period_ns * 3) ++missed;
        max_ns = std::max(max_ns, ns);
    }

    // The time that p percent of the frames took at most; 0 with no frames.
    uint64_t percentile_ns(uint32_t p) const {
        if (count == 0) return 0;
        const uint64_t rank = std::max<uint64_t>(1, (count * p + 99) / 100);
        uint64_t seen = 0;
        for (std::size_t i = 0; i < kBuckets; ++i) {
            seen += bucket[i];
            if (seen >= rank) return std::min<uint64_t>((i + 1) * kBucketNs, max_ns);
        }
        return max_ns;  // in the overflow bucket
    }
};

// The display's refresh period, 60 Hz when it isn't known (headless, or the driver won't say).
inline uint64_t refresh_period_ns(uint32_t refresh_mhz) {
    return 1'000'000'000'000ull / (refresh_mhz ? refresh_mhz : 60'000);
}

}  // namespace anqa_run
