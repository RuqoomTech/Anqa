// What the host video tests check about runtimes/test/pattern.h frames: every pixel, the hash
// against tools/golden/, the driver line, and when Vulkan may be missing.
#pragma once

#include "anqa_host.h"
#include "check.h"
#include "golden.h"
#include "pattern.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace test_pattern;

namespace {

constexpr int kSkipped = 77;  // CTest's SKIP_RETURN_CODE for these tests

// Every pixel against the pattern; prints the first few that differ.
void check_pixels(const std::vector<unsigned char>& rgba, uint64_t index) {
    int bad = 0;
    for (uint32_t y = 0; y < kHeight; ++y) {
        for (uint32_t x = 0; x < kWidth; ++x) {
            const Rgb e = expected(x, y, index);
            const unsigned char want[4] = {static_cast<unsigned char>(e.r * 255), static_cast<unsigned char>(e.g * 255),
                                           static_cast<unsigned char>(e.b * 255), 255};
            const unsigned char* got = &rgba[(std::size_t{y} * kWidth + x) * 4];
            if (std::memcmp(got, want, 4) != 0 && bad++ < 5) {
                std::fprintf(stderr, "frame %" PRIu64 " pixel (%u, %u): %u %u %u %u, want %u %u %u %u\n", index,
                             x, y, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
            }
        }
    }
    CHECK_EQ(bad, 0);
}

uint64_t fnv1a64(const std::vector<unsigned char>& bytes) { return golden::fnv1a64(bytes.data(), bytes.size()); }

// The golden file's hash; a file that can't be read fails the test.
uint64_t golden_hash(const char* path) {
    uint64_t h = 0;
    CHECK(golden::read(path, &h));
    return h;
}

void print_driver(const anqa_video_info& info) {
    const uint32_t d = info.driver_version;
    const uint32_t a = info.api_version;
    std::printf("driver: %s, version %u.%u.%u (0x%08x), Vulkan %u.%u.%u, validation %s\n", info.device_name,
                d >> 22, (d >> 12) & 0x3ff, d & 0xfff, d, a >> 22, (a >> 12) & 0x3ff, a & 0xfff,
                info.validation ? "on" : "off");
}

// ANQA_REQUIRE_VULKAN=1 (CI): a missing device or validation layer fails instead of skipping.
bool vulkan_required() {
    const char* env = std::getenv("ANQA_REQUIRE_VULKAN");
    return env && std::strcmp(env, "1") == 0;
}

bool is_lavapipe(const anqa_video_info& info) { return golden::is_lavapipe(info.device_name); }

}  // namespace
