// Frame times (#43, host/runner/frame_stats.h): percentiles, missed frames and the overflow
// bucket, which the runner logs every 10 s and shows on screen.
#include "check.h"
#include "frame_stats.h"

using anqa_run::FrameStats;
using anqa_run::refresh_period_ns;

int main() {
    constexpr uint64_t ms = 1'000'000;
    const uint64_t hz120 = refresh_period_ns(120'000);
    CHECK_EQ(hz120, 8'333'333u);
    CHECK_EQ(refresh_period_ns(0), 16'666'666u);  // unknown: 60 Hz

    FrameStats empty;
    CHECK_EQ(empty.percentile_ns(50), 0u);
    CHECK_EQ(empty.percentile_ns(99), 0u);

    // One frame: every percentile is that frame, not its bucket's upper edge.
    FrameStats one;
    one.add(hz120, hz120);
    CHECK_EQ(one.percentile_ns(50), hz120);
    CHECK_EQ(one.percentile_ns(99), hz120);
    CHECK_EQ(one.missed, 0u);

    // Steady 120 Hz: p50 = p99, nothing missed.
    FrameStats steady;
    for (int i = 0; i < 1000; ++i) steady.add(hz120, hz120);
    CHECK_EQ(steady.count, 1000u);
    CHECK_EQ(steady.percentile_ns(50), hz120);
    CHECK_EQ(steady.percentile_ns(99), hz120);
    CHECK_EQ(steady.missed, 0u);

    // 99 good frames and 1 spike: p99 is still a good frame (rank 99 of 100); 2 spikes move it.
    FrameStats spikes;
    for (int i = 0; i < 99; ++i) spikes.add(8 * ms, hz120);
    spikes.add(25 * ms, hz120);
    CHECK_EQ(spikes.percentile_ns(99), 8 * ms + FrameStats::kBucketNs);  // 8.0 ms is in [8.0, 8.1)
    CHECK_EQ(spikes.percentile_ns(100), 25 * ms);
    CHECK_EQ(spikes.missed, 1u);
    spikes.add(25 * ms, hz120);
    CHECK_EQ(spikes.percentile_ns(99), 25 * ms);
    CHECK_EQ(spikes.percentile_ns(50), 8 * ms + FrameStats::kBucketNs);

    // Missed: more than 1.5 refresh periods, at whatever rate the display runs.
    FrameStats edge;
    edge.add(hz120 * 3 / 2, hz120);      // exactly 1.5 (rounded down): on time
    edge.add(hz120 * 3 / 2 + 2, hz120);  // just over
    edge.add(20 * ms, refresh_period_ns(60'000));  // 20 ms at 60 Hz is on time
    CHECK_EQ(edge.missed, 1u);

    // Past 50 ms: the overflow bucket, where the percentile is the longest frame.
    FrameStats slow;
    slow.add(8 * ms, hz120);
    slow.add(2000 * ms, hz120);  // a resume after the app was in the background
    CHECK_EQ(slow.bucket[FrameStats::kBuckets], 1u);
    CHECK_EQ(slow.percentile_ns(99), 2000 * ms);
    CHECK_EQ(slow.percentile_ns(50), 8 * ms + FrameStats::kBucketNs);
    CHECK_EQ(slow.max_ns, 2000 * ms);
    return check_result();
}
