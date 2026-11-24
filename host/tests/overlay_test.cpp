// The on-screen counter's font and layout (#43, host/src/overlay.h): which text it takes, the
// pixels it draws, its size on a phone and a desktop, and clipping to a small window.
#include "check.h"
#include "overlay.h"

#include <string>
#include <vector>

using namespace anqa::overlay;

namespace {

// The box as text, one row per font pixel: '#' white, '.' black (every pixel checked).
std::string picture(const char* text, uint32_t scale) {
    const uint32_t w = box_width(std::strlen(text), scale);
    const uint32_t h = box_height(scale);
    std::vector<uint8_t> px(std::size_t{w} * h * 4, 0x55);
    draw(text, scale, px.data());
    std::string out;
    for (uint32_t y = 0; y < h; y += scale) {
        for (uint32_t x = 0; x < w; x += scale) {
            const uint8_t* p = &px[(std::size_t{y} * w + x) * 4];
            // A font pixel is scale x scale screen pixels of one grey, opaque.
            for (uint32_t dy = 0; dy < scale; ++dy) {
                for (uint32_t dx = 0; dx < scale; ++dx) {
                    const uint8_t* q = &px[(std::size_t{y + dy} * w + x + dx) * 4];
                    CHECK(q[0] == p[0] && q[1] == p[0] && q[2] == p[0] && q[3] == 0xff);
                }
            }
            CHECK(p[0] == 0xff || p[0] == 0x00);
            out += p[0] ? '#' : '.';
        }
        out += '\n';
    }
    return out;
}

}  // namespace

int main() {
    CHECK(valid(""));
    CHECK(valid("120 FPS P99 8.4"));
    CHECK(valid("0123456789 .FPS"));
    CHECK(!valid("fps"));  // capitals only
    CHECK(!valid("8.4 ms"));
    CHECK(!valid("-1"));
    CHECK(valid(std::string(kMaxChars, '8').c_str()));
    CHECK(!valid(std::string(kMaxChars + 1, '8').c_str()));

    // "1." then "P": glyphs 3 wide with one pixel of margin around and between them.
    CHECK_EQ(picture("1.P", 1),
             ".............\n"
             "..#......###.\n"
             ".##......#.#.\n"
             "..#......###.\n"
             "..#......#...\n"
             ".###..#..#...\n"
             ".............\n");
    CHECK_EQ(picture("1.P", 3), picture("1.P", 1));  // scaled, the same picture

    CHECK_EQ(box_width(15, 8), 61u * 8);
    CHECK_EQ(box_height(8), 56u);
    CHECK(kMaxBytes >= std::size_t{box_width(kMaxChars, kMaxScale)} * box_height(kMaxScale) * 4);

    CHECK_EQ(scale_for(1080, 2340), 8u);  // the S26 Ultra, portrait
    CHECK_EQ(scale_for(2340, 1080), 8u);  // and landscape
    CHECK_EQ(scale_for(1280, 720), 5u);
    CHECK_EQ(scale_for(100, 50), 1u);
    CHECK_EQ(scale_for(16384, 16384), kMaxScale);

    CHECK_EQ(clipped(488, 48, 1080), 488u);  // fits
    CHECK_EQ(clipped(488, 48, 320), 272u);   // a narrow window gets part of the box
    CHECK_EQ(clipped(488, 48, 48), 0u);      // nothing fits
    CHECK_EQ(clipped(488, 48, 10), 0u);
    return check_result();
}
