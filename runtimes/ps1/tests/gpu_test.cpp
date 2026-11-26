// The PS1 GPU (#86): commands through GP0 and GP1, checked pixel by pixel in VRAM. Every
// expected value is worked out by hand from psx-spx; where psx-spx is silent (edge rule,
// interpolation, dither indexing), from the choices raster.cpp lists (ADR 0013).
#include "check.h"
#include "gpu/gpu.h"

#include <vector>

using namespace anqa::ps1;

namespace {

struct G {
    Irq irq;
    Gpu gpu{irq};

    G() { area(0, 0, 1023, 511); }
    void gp0(std::initializer_list<uint32_t> words) {
        for (uint32_t w : words) gpu.write(Gpu::kGp0, w);
    }
    void gp1(uint32_t w) { gpu.write(Gpu::kGp1, w); }
    void area(uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2) {
        gp0({0xE3000000 | x1 | y1 << 10, 0xE4000000 | x2 | y2 << 10});
    }
    uint16_t px(uint32_t x, uint32_t y) const { return gpu.pixel(x, y); }
    uint32_t stat() { return gpu.read(Gpu::kGp1); }
    uint32_t gpuread() { return gpu.read(Gpu::kGp0); }
    // CPU to VRAM: halfwords in pairs, the first in the low half.
    void upload(uint32_t x, uint32_t y, uint32_t w, uint32_t h, std::initializer_list<uint16_t> halves) {
        gp0({0xA0000000, x | y << 16, w | h << 16});
        std::vector<uint16_t> v(halves);
        for (size_t i = 0; i < v.size(); i += 2) gp0({v[i] | (i + 1 < v.size() ? uint32_t{v[i + 1]} << 16 : 0)});
    }
};

uint16_t rgb5(uint32_t r, uint32_t g, uint32_t b) { return static_cast<uint16_t>(r | g << 5 | b << 10); }

void check_fill() {
    G g;
    // X 13h rounds down to 10h, width 11h up to 20h; colour (40h, 80h, FFh) to 5 bits.
    g.gp0({0x02FF8040, 0x00050013, 0x00020011});
    const uint16_t c = rgb5(8, 16, 31);
    CHECK_EQ(g.px(16, 5), c);
    CHECK_EQ(g.px(47, 6), c);
    CHECK_EQ(g.px(15, 5), 0u);
    CHECK_EQ(g.px(48, 5), 0u);
    CHECK_EQ(g.px(16, 7), 0u);
    // The mask and the drawing area don't apply to fills.
    g.gp0({0xE6000003});
    g.area(0, 0, 0, 0);
    g.gp0({0x02000000, 0x00050010, 0x00010010});
    CHECK_EQ(g.px(16, 5), 0u);
}

void check_transfers() {
    G g;
    // 3x2 at (1020, 510): no wrap yet. Then read back through GPUREAD, two pixels a word.
    g.upload(1020, 510, 3, 2, {1, 2, 3, 4, 5, 6});
    CHECK_EQ(g.px(1020, 510), 1u);
    CHECK_EQ(g.px(1022, 510), 3u);
    CHECK_EQ(g.px(1020, 511), 4u);
    CHECK_EQ(g.px(1022, 511), 6u);
    CHECK_EQ(g.stat() >> 27 & 1, 0u);
    g.gp0({0xC0000000, 1020 | 510u << 16, 3 | 2u << 16});
    CHECK_EQ(g.stat() >> 27 & 1, 1u);  // ready to send
    CHECK_EQ(g.gpuread(), 0x00020001u);
    CHECK_EQ(g.gpuread(), 0x00040003u);
    CHECK_EQ(g.gpuread(), 0x00060005u);
    CHECK_EQ(g.stat() >> 27 & 1, 0u);
    // GP1(01h) cancels a read part way: bit 27 clears and GPUREAD gives its last word again.
    g.gp0({0xC0000000, 1020 | 510u << 16, 3 | 2u << 16});
    CHECK_EQ(g.gpuread(), 0x00020001u);
    g.gp1(0x01000000);
    CHECK_EQ(g.stat() >> 27 & 1, 0u);
    CHECK_EQ(g.gpuread(), 0x00020001u);
    // 2x2 at (1023, 511) wraps on both axes, with no carry between them.
    g.upload(1023, 511, 2, 2, {7, 8, 9, 10});
    CHECK_EQ(g.px(1023, 511), 7u);
    CHECK_EQ(g.px(0, 511), 8u);
    CHECK_EQ(g.px(1023, 0), 9u);
    CHECK_EQ(g.px(0, 0), 10u);
    // An odd count's padding halfword is dropped, and the next word is a command again.
    g.upload(100, 100, 3, 1, {11, 12, 13});
    CHECK_EQ(g.px(102, 100), 13u);
    CHECK_EQ(g.px(103, 100), 0u);
    g.gp0({0xE1000007});
    CHECK_EQ(g.stat() & 0x7FF, 7u);
}

void check_copy_and_mask() {
    G g;
    g.upload(0, 0, 2, 1, {0x1234, 0x8001});
    g.gp0({0x80000000, 0, 10, 2 | 1u << 16});  // VRAM to VRAM, 2x1 to (10, 0)
    CHECK_EQ(g.px(10, 0), 0x1234u);
    CHECK_EQ(g.px(11, 0), 0x8001u);
    // E6h bit 0 sets bit 15 on what's written; bit 1 skips pixels whose bit 15 is set.
    g.gp0({0xE6000001});
    g.gp0({0x80000000, 0, 20, 1 | 1u << 16});
    CHECK_EQ(g.px(20, 0), 0x9234u);
    g.gp0({0xE6000002});
    g.upload(20, 0, 2, 1, {0x0055, 0x0066});
    CHECK_EQ(g.px(20, 0), 0x9234u);  // masked: kept
    CHECK_EQ(g.px(21, 0), 0x0066u);
    g.gp0({0x600000F8, 21, 0x00010001});  // a 1x1 rectangle on a pixel without bit 15
    CHECK_EQ(g.px(21, 0), 0x001Fu);
    g.gp0({0x60000000 | 0xF8, 20, 0x00010001});
    CHECK_EQ(g.px(20, 0), 0x9234u);
    // Flat polygons too: (30,0)-(32,0)-(30,2) draws (30,0), (31,0) and (30,1). With the check
    // on, the masked (30,0) keeps its value; with set on, the others get bit 15.
    g.upload(30, 0, 1, 1, {0x8123});
    g.gp0({0xE6000003, 0x200000F8, 30, 32, 0x0002001E});
    CHECK_EQ(g.px(30, 0), 0x8123u);
    CHECK_EQ(g.px(31, 0), 0x801Fu);
    CHECK_EQ(g.px(30, 1), 0x801Fu);
    g.gp0({0xE6000001, 0x200000F8, 40, 42, 0x00020028});  // set alone: the flat fast path
    CHECK_EQ(g.px(40, 0), 0x801Fu);
}

void check_triangle_edges() {
    G g;
    // (0,0), (4,0), (0,4): the top and left edges are drawn, the diagonal (x + y = 4) isn't.
    g.gp0({0x200000FF, 0x00000000, 0x00000004, 0x00040000});
    const uint16_t red = rgb5(31, 0, 0);
    CHECK_EQ(g.px(0, 0), red);
    CHECK_EQ(g.px(3, 0), red);
    CHECK_EQ(g.px(0, 3), red);
    CHECK_EQ(g.px(1, 2), red);
    CHECK_EQ(g.px(4, 0), 0u);
    CHECK_EQ(g.px(0, 4), 0u);
    CHECK_EQ(g.px(2, 2), 0u);
    int drawn = 0;
    for (uint32_t y = 0; y < 8; ++y) {
        for (uint32_t x = 0; x < 8; ++x) drawn += g.px(x, y) != 0;
    }
    CHECK_EQ(drawn, 10);
    // A semi-transparent quad (B + F) touches each pixel once: its two triangles share the
    // diagonal without overlap. 4x4 at (10, 10), each channel 1.
    g.gp0({0xE1000020});  // mode 1
    g.gp0({0x2A080808, 0x000A000A, 0x000A000E, 0x000E000A, 0x000E000E});
    for (uint32_t y = 10; y < 14; ++y) {
        for (uint32_t x = 10; x < 14; ++x) CHECK_EQ(g.px(x, y), rgb5(1, 1, 1));
    }
    CHECK_EQ(g.px(14, 10), 0u);
    CHECK_EQ(g.px(10, 14), 0u);
    // Too wide (1024): not drawn.
    g.gp0({0x200000FF, 0x00640000, 0x00640400, 0x00650000});
    CHECK_EQ(g.px(1, 100), 0u);
}

void check_gouraud_and_dither() {
    // Red 0 at (0,0) and (0,8), F8h at (8,0). At (6,0) the weight of (8,0) is 48 of 64: 186,
    // 23 in 5 bits. Dithered, (6,0) adds -3 (row 0, column 2): 183, 22.
    G g;
    g.gp0({0x30000000, 0x00000000, 0x000000F8, 0x00000008, 0x00000000, 0x00080000});
    CHECK_EQ(g.px(4, 0), 15u);  // 124
    CHECK_EQ(g.px(6, 0), 23u);
    G d;
    d.gp0({0xE1000200});
    d.gp0({0x30000000, 0x00000000, 0x000000F8, 0x00000008, 0x00000000, 0x00080000});
    CHECK_EQ(d.px(4, 0), 15u);  // 124 - 4 = 120: still 15
    CHECK_EQ(d.px(6, 0), 22u);
    // A flat polygon isn't dithered: BAh (186) stays 23 at (6,0).
    G f;
    f.gp0({0xE1000200});
    f.gp0({0x200000BA, 0x00000000, 0x00000008, 0x00080000});
    CHECK_EQ(f.px(6, 0), 23u);
}

void check_textures() {
    G g;
    // 15 bits: a 2x2 texture at (256, 0) (page X 4), drawn raw by a 2x2 rectangle. 0000h is
    // transparent; bit 15 is kept, and opaque without semi-transparency.
    g.gp0({0x02102030, 0x000A0000, 0x00100030});  // background at (0..47, 10..25)
    const uint16_t bg = g.px(10, 10);
    g.upload(256, 0, 2, 2, {0x7FFF, 0x001F, 0x0000, 0x83E0});
    g.gp0({0xE1000104});
    g.gp0({0x65000000, 0x000A000A, 0x00000000, 0x00020002});
    CHECK_EQ(g.px(10, 10), 0x7FFFu);
    CHECK_EQ(g.px(11, 10), 0x001Fu);
    CHECK_EQ(g.px(10, 11), bg);
    CHECK_EQ(g.px(11, 11), 0x83E0u);
    // 4 bits: the halfword 3210h holds indices 0-3, lowest nibble first; the CLUT at (0, 100),
    // its attribute 100 << 6. Index 0's entry 0000h is transparent.
    g.upload(256, 0, 1, 1, {0x3210});
    g.upload(0, 100, 4, 1, {0x0000, 0x001F, 0x03E0, 0x7C00});
    g.gp0({0xE1000004});
    g.gp0({0x65000000, 0x00140014, 100u << 22, 0x00010004});
    CHECK_EQ(g.px(20, 20), bg);
    CHECK_EQ(g.px(21, 20), 0x001Fu);
    CHECK_EQ(g.px(22, 20), 0x03E0u);
    CHECK_EQ(g.px(23, 20), 0x7C00u);
    // 8 bits: 0201h holds indices 1 and 2; the CLUT at (16, 100), attribute 1 | 100 << 6.
    g.upload(256, 0, 1, 1, {0x0201});
    g.upload(16, 100, 3, 1, {0x0000, 0x0123, 0x0456});
    g.gp0({0xE1000084});
    g.gp0({0x65000000, 0x0014001E, (1u | 100u << 6) << 16, 0x00010002});
    CHECK_EQ(g.px(30, 20), 0x0123u);
    CHECK_EQ(g.px(31, 20), 0x0456u);
    // Modulation: texel red 16 times 80h is 16 (neutral); times 40h, 8; 31 times FFh saturates.
    g.upload(256, 0, 2, 1, {0x0010, 0x001F});
    g.gp0({0xE1000104});
    g.gp0({0x64000080, 0x00000028, 0x00000000, 0x00010001});
    g.gp0({0x64000040, 0x00000029, 0x00000000, 0x00010001});
    g.gp0({0x640000FF, 0x0000002A, 0x00000001, 0x00010001});
    CHECK_EQ(g.px(40, 0), 16u);
    CHECK_EQ(g.px(41, 0), 8u);
    CHECK_EQ(g.px(42, 0), 31u);
    // The texture window: mask X 1 and offset X 1 force bit 3 of U, so U 0 reads texel 8.
    g.upload(256, 1, 9, 1, {1, 1, 1, 1, 1, 1, 1, 1, 0x0ABC});
    g.gp0({0xE2000401});
    g.gp0({0x65000000, 0x0000002C, 0x00000100, 0x00010001});
    CHECK_EQ(g.px(44, 0), 0x0ABCu);
    // A textured polygon's second attribute sets the texture page (GPUSTAT bits 0-8).
    g.gp0({0xE2000000});
    g.gp0({0x24808080, 0x00320032, 0x00000000, 0x00320033, 0x01050000, 0x00330032, 0x00000000});
    CHECK_EQ(g.stat() & 0x1FF, 0x105u);
}

void check_semi_transparency() {
    // Background red 20 (A0h), foreground red 8 (40h): psx-spx's four modes, then clamping.
    const uint32_t want[4] = {14, 28, 12, 22};
    for (uint32_t mode = 0; mode < 4; ++mode) {
        G g;
        g.gp0({0x020000A0, 0, 0x00010010});
        g.gp0({0xE1000000 | mode << 5});
        g.gp0({0x62000040, 0, 0x00010001});
        CHECK_EQ(g.px(0, 0), want[mode]);
    }
    G g;
    g.gp0({0x020000F0, 0, 0x00010010});  // 30
    g.gp0({0xE1000020, 0x62000040, 0, 0x00010001});
    CHECK_EQ(g.px(0, 0), 31u);
    g.gp0({0x02000020, 0, 0x00010010});  // 4
    g.gp0({0xE1000040, 0x62000040, 0, 0x00010001});
    CHECK_EQ(g.px(0, 0), 0u);
    // Textured: only texels with bit 15 blend.
    g.gp0({0x020000A0, 0, 0x00010010});
    g.upload(256, 0, 2, 1, {0x0008, 0x8008});
    g.gp0({0xE1000124});  // 15 bits, page X 4, mode 1
    g.gp0({0x67000000, 0, 0x00000000, 0x00010002});
    CHECK_EQ(g.px(0, 0), 8u);
    CHECK_EQ(g.px(1, 0), 0x8000u | 28u);
}

void check_lines() {
    G g;
    // (0,0) to (3,1): both ends drawn, y rounded to the nearest pixel.
    g.gp0({0x400000FF, 0x00000000, 0x00010003});
    CHECK_EQ(g.px(0, 0), 31u);
    CHECK_EQ(g.px(1, 0), 31u);
    CHECK_EQ(g.px(2, 1), 31u);
    CHECK_EQ(g.px(3, 1), 31u);
    CHECK_EQ(g.px(2, 0), 0u);
    // A polyline to its end code, then a command again.
    g.gp0({0x4800FF00, 0x000A0000, 0x000A0002, 0x000C0002, 0x55555555});
    for (uint32_t x = 0; x <= 2; ++x) CHECK_EQ(g.px(x, 10), rgb5(0, 31, 0));
    for (uint32_t y = 10; y <= 12; ++y) CHECK_EQ(g.px(2, y), rgb5(0, 31, 0));
    CHECK_EQ(g.px(3, 10), 0u);
    g.gp0({0x020000FF, 0x00140000, 0x00010010});
    CHECK_EQ(g.px(0, 20), 31u);
    // Gouraud polyline: the end code stands where a colour would; red 0 to F8h over 8 steps.
    g.gp0({0x58000000, 0x001E0000, 0x000000F8, 0x001E0008, 0x50005000});
    CHECK_EQ(g.px(0, 30), 0u);
    CHECK_EQ(g.px(4, 30), 15u);  // 124
    CHECK_EQ(g.px(8, 30), 31u);
    g.gp0({0xE1000007});
    CHECK_EQ(g.stat() & 0x7FF, 7u);
}

void check_area_and_offset() {
    G g;
    g.area(10, 10, 12, 12);
    g.gp0({0xE5000000 | 5 | 5u << 11});  // offset (5, 5)
    g.gp0({0x780000FF, 0x00000000});    // 16x16 at (0,0) + (5,5): clipped to 10..12
    CHECK_EQ(g.px(10, 10), 31u);
    CHECK_EQ(g.px(12, 12), 31u);
    CHECK_EQ(g.px(9, 10), 0u);
    CHECK_EQ(g.px(13, 12), 0u);
    CHECK_EQ(g.px(10, 13), 0u);
    // A negative offset: -1 (7FFh) puts (0,0) left of the area.
    G n;
    n.gp0({0xE5000000 | 0x7FF});
    n.gp0({0x680000FF, 0x00000000, 0x680000FF, 0x00000001});
    CHECK_EQ(n.px(0, 0), 31u);  // the second, at x = 1 - 1
    CHECK_EQ(n.px(1, 0), 0u);
    CHECK_EQ(n.px(1023, 0), 0u);  // the first, at x = -1: clipped, not wrapped
}

void check_status_and_display() {
    G g;
    g.gp1(0);
    CHECK_EQ(g.stat(), Gpu::kResetStatus);
    g.area(1, 2, 3, 4);
    g.gp0({0xE1000123, 0xE2012345, 0xE5000000 | 0x7FF | 3u << 11, 0xE6000003});
    CHECK_EQ(g.stat() & 0x1FFF, 0x1923u);  // E1h bits 0-10 and E6h's at 11-12
    g.gp1(0x10000002);
    CHECK_EQ(g.gpuread(), 0x00012345u);
    g.gp1(0x10000003);
    CHECK_EQ(g.gpuread(), 1u | 2u << 10);
    g.gp1(0x10000004);
    CHECK_EQ(g.gpuread(), 3u | 4u << 10);
    g.gp1(0x10000005);
    CHECK_EQ(g.gpuread(), 0x7FFu | 3u << 11);
    g.gp1(0x10000000);  // index 0: GPUREAD keeps its value
    CHECK_EQ(g.gpuread(), 0x7FFu | 3u << 11);
    // GP0(1Fh): IRQ 1 and GPUSTAT bit 24, until GP1(02h).
    g.gp0({0x1F000000});
    CHECK_EQ(g.irq.read(Irq::kStat), 2u);
    CHECK_EQ(g.stat() >> 24 & 1, 1u);
    g.gp1(0x02000000);
    CHECK_EQ(g.stat() >> 24 & 1, 0u);
    // Display widths and the dot clock: 256/10, 320/8, 512/5, 640/4, 368/7; 480 lines with
    // VDS and interlace.
    const uint32_t widths[5] = {256, 320, 512, 640, 368}, dividers[5] = {10, 8, 5, 4, 7};
    for (uint32_t m = 0; m < 5; ++m) {
        g.gp1(0x08000000 | (m < 4 ? m : 0x40));
        CHECK_EQ(g.gpu.display_width(), widths[m]);
        CHECK_EQ(g.gpu.dot_divider(), dividers[m]);
        CHECK_EQ(g.gpu.display_height(), 240u);
    }
    g.gp1(0x08000025);
    CHECK_EQ(g.gpu.display_height(), 480u);
    // 15-bit display from (16, 8): white and red, then 24-bit: bytes 11h-66h are two pixels.
    g.gp0({0xE6000000});  // the mask bits off again, for the uploads
    g.gp1(0x08000001);  // 320x240
    g.gp1(0x05000000 | 16 | 8u << 10);
    g.upload(16, 8, 3, 1, {0x7FFF, 0x001F, 0x0000});
    std::vector<uint8_t> rgba(320 * 240 * 4);
    g.gpu.display_rgba(rgba.data());
    CHECK_EQ(rgba[0] | rgba[1] | rgba[2], 0);  // display off: black
    CHECK_EQ(rgba[3], 255);
    g.gp1(0x03000000);
    g.gpu.display_rgba(rgba.data());
    CHECK_EQ(rgba[0] + rgba[1] + rgba[2] + rgba[3], 4 * 255);
    CHECK_EQ(rgba[4], 255);
    CHECK_EQ(rgba[5] | rgba[6], 0);
    g.gp1(0x08000011);  // 24 bits
    g.upload(16, 8, 3, 1, {0x2211, 0x4433, 0x6655});
    g.gpu.display_rgba(rgba.data());
    CHECK_EQ(rgba[0], 0x11);
    CHECK_EQ(rgba[1], 0x22);
    CHECK_EQ(rgba[2], 0x33);
    CHECK_EQ(rgba[4], 0x44);
    CHECK_EQ(rgba[5], 0x55);
    CHECK_EQ(rgba[6], 0x66);
}

}  // namespace

int main() {
    check_fill();
    check_transfers();
    check_copy_and_mask();
    check_triangle_edges();
    check_gouraud_and_dither();
    check_textures();
    check_semi_transparency();
    check_lines();
    check_area_and_offset();
    check_status_and_display();
    return check_result();
}
