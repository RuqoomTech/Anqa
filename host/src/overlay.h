// The on-screen counter (#43, anqa_host_video_overlay): a 3x5 pixel font of our own, white on
// a black box, each font pixel `scale` screen pixels square. Drawn on the swapchain image
// only, so frames (read_frame, golden hashes) never include it. Host-internal, no Vulkan.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace anqa::overlay {

constexpr std::size_t kMaxChars = 24;
constexpr uint32_t kMaxScale = 16;

// One font pixel of margin around the text and between characters.
constexpr uint32_t box_width(std::size_t chars, uint32_t scale) {
    return (static_cast<uint32_t>(chars) * 4 + 1) * scale;
}
constexpr uint32_t box_height(uint32_t scale) { return 7 * scale; }
constexpr std::size_t kMaxBytes = std::size_t{box_width(kMaxChars, kMaxScale)} * box_height(kMaxScale) * 4;

// Five rows of three bits, top row first, the leftmost pixel in bit 2. NULL: not in the font.
inline const uint8_t* glyph(char c) {
    static const uint8_t digits[10][5] = {
        {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
        {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
    };
    static const uint8_t space[5] = {0, 0, 0, 0, 0}, dot[5] = {0, 0, 0, 0, 2};
    static const uint8_t f[5] = {7, 4, 7, 4, 4}, p[5] = {7, 5, 7, 4, 4}, s[5] = {3, 4, 2, 1, 6};
    if (c >= '0' && c <= '9') return digits[c - '0'];
    switch (c) {
    case ' ': return space;
    case '.': return dot;
    case 'F': return f;
    case 'P': return p;
    case 'S': return s;
    default: return nullptr;
    }
}

// At most kMaxChars, every one in the font.
inline bool valid(const char* text) {
    const std::size_t n = std::strlen(text);
    return n <= kMaxChars && std::all_of(text, text + n, [](char c) { return glyph(c) != nullptr; });
}

// Font pixels about 1/135 of the window's short side: the same size to the eye on a phone
// (1080 px: 8) as on a desktop window (720 px: 5).
inline uint32_t scale_for(uint32_t width, uint32_t height) {
    return std::clamp<uint32_t>(std::min(width, height) / 135, 1, kMaxScale);
}

// How much of `size` fits from `at` in an image of `extent`.
inline uint32_t clipped(uint32_t size, uint32_t at, uint32_t extent) {
    return at >= extent ? 0 : std::min(size, extent - at);
}

// Draws a valid text into out: box_width(strlen(text), scale) x box_height(scale) pixels, 4
// bytes each, rows top to bottom. Grey levels only, so the bytes mean the same in RGBA and BGRA.
inline void draw(const char* text, uint32_t scale, uint8_t* out) {
    const std::size_t n = std::strlen(text);
    const uint32_t w = box_width(n, scale);
    for (uint32_t y = 0; y < box_height(scale); ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t fx = x / scale, fy = y / scale;  // font pixel; character cells are 4 wide
            bool on = false;
            if (fx >= 1 && fy >= 1 && fy <= 5 && (fx - 1) % 4 < 3 && (fx - 1) / 4 < n) {
                on = (glyph(text[(fx - 1) / 4])[fy - 1] >> (2 - (fx - 1) % 4)) & 1;
            }
            uint8_t* px = out + (std::size_t{y} * w + x) * 4;
            px[0] = px[1] = px[2] = on ? 0xff : 0x00;
            px[3] = 0xff;
        }
    }
}

}  // namespace anqa::overlay
