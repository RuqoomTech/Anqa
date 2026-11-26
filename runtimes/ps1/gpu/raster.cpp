// The GPU's drawing (#86, ADR 0013): fills, copies, polygons, lines and rectangles into VRAM,
// from psx-spx "GPU Render Polygon/Line/Rectangle Commands", "GPU Memory Transfer Commands",
// "Texture Attributes", "Semi-Transparency" and "Dithering".
//
// Where psx-spx is silent we chose (ADR 0013), and the golden frames record it:
// - pixels are sampled at whole coordinates with a top-left rule: a pixel on a polygon's top
//   or left edge is drawn, one on its right or bottom edge isn't (psx-spx: polygons stop short
//   of their lower right);
// - colours and texture coordinates are interpolated by barycentric weights, rounded down;
// - modulation and dithering work on 8-bit values, blending on the 5-bit results;
// - the dither table is indexed by y AND 3 and x AND 3;
// - lines step along their longer axis, rounding the other to the nearest pixel.
#include "gpu/gpu.h"

#include <algorithm>
#include <cstdlib>

namespace anqa::ps1 {
namespace {

// psx-spx "24bit RGB to 15bit RGB Dithering": added to the 8-bit value, which is then
// clamped to 00h-FFh and divided by 8.
constexpr int32_t kDither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

constexpr bool kDitherBit(uint32_t texpage) { return texpage >> 9 & 1; }

int64_t edge(const Vertex& p, const Vertex& q, int32_t x, int32_t y) {
    return int64_t{q.x - p.x} * (y - p.y) - int64_t{q.y - p.y} * (x - p.x);
}

// With the winding triangle() uses, the top edge runs right along a row and left edges run up.
bool top_left(const Vertex& p, const Vertex& q) { return (q.y == p.y && q.x > p.x) || q.y < p.y; }

int32_t div_round(int32_t n, int32_t d) { return n >= 0 ? (n + d / 2) / d : -((-n + d / 2) / d); }

int64_t floor_div(int64_t n, int64_t d) { return n / d - (n % d < 0 ? 1 : 0); }  // d > 0

// floor(n / d) along a row, where n grows by `step` a pixel: a quotient and a remainder kept
// in [0, d), so each pixel gets the value a division would give without one.
struct Lerp {
    int64_t q, r, dq, dr, d;
    Lerp(int64_t n, int64_t step, int64_t den)
        : q(floor_div(n, den)), r(n - q * den), dq(floor_div(step, den)), dr(step - dq * den), d(den) {}
    uint32_t value() const { return static_cast<uint32_t>(q); }
    void next() {
        q += dq;
        r += dr;
        if (r >= d) ++q, r -= d;
    }
};

void set_color(Vertex& v, uint32_t word) {
    v.r = word & 0xFF;
    v.g = word >> 8 & 0xFF;
    v.b = word >> 16 & 0xFF;
}

}  // namespace

void Gpu::fill(uint32_t color, uint32_t xy, uint32_t wh) {
    // psx-spx: X in 16-pixel steps, the width rounded up to 16; no mask, no drawing area.
    const uint32_t x0 = xy & 0x3F0, y0 = xy >> 16 & 0x1FF;
    const uint32_t w = ((wh & 0x3FF) + 0xF) & ~0xFu, h = wh >> 16 & 0x1FF;
    const auto c = static_cast<uint16_t>((color >> 3 & 31) | (color >> 11 & 31) << 5 | (color >> 19 & 31) << 10);
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) vram_[((y0 + y) & 511) * kVramWidth + ((x0 + x) & 1023)] = c;
    }
}

void Gpu::copy(uint32_t src, uint32_t dst, uint32_t wh) {
    const uint32_t sx = src & 0x3FF, sy = src >> 16 & 0x1FF, dx = dst & 0x3FF, dy = dst >> 16 & 0x1FF;
    const uint32_t w = ((wh & 0xFFFF) - 1 & 0x3FF) + 1, h = ((wh >> 16) - 1 & 0x1FF) + 1;
    std::vector<uint16_t> row(w);
    for (uint32_t y = 0; y < h; ++y) {  // a row at a time, so an overlapping copy reads it whole
        for (uint32_t x = 0; x < w; ++x) row[x] = pixel(sx + x, sy + y);
        for (uint32_t x = 0; x < w; ++x) put(dx + x, dy + y, row[x]);
    }
}

uint32_t Gpu::texel(uint32_t u, uint32_t v, uint32_t clut) const {
    // The texture window (GP0(E2h)): Tex = (Tex AND NOT(Mask*8)) OR ((Offset AND Mask)*8).
    const uint32_t w = draw_.window, mx = w & 31, my = w >> 5 & 31, ox = w >> 10 & 31, oy = w >> 15 & 31;
    u = ((u & ~(mx * 8)) | ((ox & mx) * 8)) & 0xFF;
    v = ((v & ~(my * 8)) | ((oy & my) * 8)) & 0xFF;
    const uint32_t page_x = (draw_.texpage & 15) * 64, page_y = (draw_.texpage >> 4 & 1) * 256;
    const uint32_t clut_x = (clut & 0x3F) * 16, clut_y = clut >> 6 & 0x1FF;
    switch (draw_.texpage >> 7 & 3) {
        case 0: {  // 4 bits: four texels a halfword, the lowest nibble leftmost
            const uint32_t index = pixel(page_x + u / 4, page_y + v) >> (u & 3) * 4 & 0xF;
            return pixel(clut_x + index, clut_y);
        }
        case 1: {
            const uint32_t index = pixel(page_x + u / 2, page_y + v) >> (u & 1) * 8 & 0xFF;
            return pixel(clut_x + index, clut_y);
        }
        default: return pixel(page_x + u, page_y + v);  // 15 bits (3 too, per psx-spx)
    }
}

void Gpu::plot(int32_t x, int32_t y, uint32_t r8, uint32_t g8, uint32_t b8, bool dither, bool semi, uint32_t bit15) {
    if (x < static_cast<int32_t>(draw_.area_x1) || x > static_cast<int32_t>(draw_.area_x2) ||
        y < static_cast<int32_t>(draw_.area_y1) || y > static_cast<int32_t>(draw_.area_y2)) {
        return;
    }
    uint16_t& p = vram_[static_cast<uint32_t>(y) * kVramWidth + static_cast<uint32_t>(x)];
    if (draw_.mask_check && (p & 0x8000)) return;
    const int32_t d = dither ? kDither[y & 3][x & 3] : 0;
    const auto to5 = [d](uint32_t c8) { return static_cast<uint32_t>(std::clamp(static_cast<int32_t>(c8) + d, 0, 255)) >> 3; };
    uint32_t c[3] = {to5(r8), to5(g8), to5(b8)};
    if (semi) {  // psx-spx: 0 = B/2+F/2 (here (B+F)/2, rounded once), 1 = B+F, 2 = B-F, 3 = B+F/4, clamped
        const uint32_t mode = draw_.texpage >> 5 & 3;
        for (uint32_t i = 0; i < 3; ++i) {
            const int32_t b = p >> 5 * i & 31, f = static_cast<int32_t>(c[i]);
            const int32_t out = mode == 0 ? (b + f) >> 1 : mode == 1 ? b + f : mode == 2 ? b - f : b + (f >> 2);
            c[i] = static_cast<uint32_t>(std::clamp(out, 0, 31));
        }
    }
    p = static_cast<uint16_t>(c[0] | c[1] << 5 | c[2] << 10 | bit15 | (draw_.mask_set ? 0x8000 : 0));
}

void Gpu::plot_texel(int32_t x, int32_t y, uint32_t t, uint32_t r8, uint32_t g8, uint32_t b8, bool raw, bool dither,
                     bool semi) {
    if (t == 0) return;  // 0000h is transparent
    const uint32_t tr = t & 31, tg = t >> 5 & 31, tb = t >> 10 & 31;
    // Modulation: texel * colour / 80h, here at 8 bits (texel * 8 * colour / 128).
    if (raw) plot(x, y, tr << 3, tg << 3, tb << 3, false, semi && (t & 0x8000), t & 0x8000);
    else plot(x, y, tr * r8 >> 4, tg * g8 >> 4, tb * b8 >> 4, dither, semi && (t & 0x8000), t & 0x8000);
}

void Gpu::polygon() {
    const uint32_t c = cmd_[0] >> 24;
    const bool gouraud = c & 0x10, quad = c & 0x08, textured = c & 0x04, semi = c & 0x02, raw = c & 0x01;
    Vertex v[4];
    uint32_t clut = 0, at = 1, color = cmd_[0];
    for (uint32_t k = 0; k < (quad ? 4u : 3u); ++k) {
        if (k > 0 && gouraud) color = cmd_[at++];
        v[k] = vertex(cmd_[at++]);
        set_color(v[k], color);
        if (textured) {
            const uint32_t uv = cmd_[at++];
            v[k].u = uv & 0xFF;
            v[k].v = uv >> 8 & 0xFF;
            if (k == 0) clut = uv >> 16;
            // The second vertex's attribute is the texture page: E1h's bits 0-8 and 11.
            if (k == 1) draw_.texpage = (draw_.texpage & ~0x9FFu) | (uv >> 16 & 0x9FF);
        }
    }
    // psx-spx: a quad is two triangles, vertices 1-2-3 and 2-3-4.
    triangle(v[0], v[1], v[2], gouraud, textured, raw, semi, clut);
    if (quad) triangle(v[1], v[2], v[3], gouraud, textured, raw, semi, clut);
}

void Gpu::triangle(const Vertex& a, const Vertex& b0, const Vertex& c0, bool gouraud, bool textured, bool raw,
                   bool semi, uint32_t clut) {
    const int32_t min_x = std::min({a.x, b0.x, c0.x}), max_x = std::max({a.x, b0.x, c0.x});
    const int32_t min_y = std::min({a.y, b0.y, c0.y}), max_y = std::max({a.y, b0.y, c0.y});
    if (max_x - min_x > 1023 || max_y - min_y > 511) return;  // psx-spx: too large, not drawn
    int64_t area = edge(a, b0, c0.x, c0.y);
    if (area == 0) return;
    const bool flip = area < 0;
    const Vertex& b = flip ? c0 : b0;
    const Vertex& c = flip ? b0 : c0;
    area = flip ? -area : area;
    // Edge weights at a pixel: e0 for vertex a (edge b-c), e1 for b (c-a), e2 for c (a-b).
    // One that isn't a top or left edge excludes the pixels exactly on it.
    const int64_t bias0 = top_left(b, c) ? 0 : -1, bias1 = top_left(c, a) ? 0 : -1, bias2 = top_left(a, b) ? 0 : -1;
    const int32_t x1 = std::max(min_x, static_cast<int32_t>(draw_.area_x1));
    const int32_t x2 = std::min(max_x, static_cast<int32_t>(draw_.area_x2));
    const int32_t y1 = std::max(min_y, static_cast<int32_t>(draw_.area_y1));
    const int32_t y2 = std::min(max_y, static_cast<int32_t>(draw_.area_y2));
    const bool dither = kDitherBit(draw_.texpage) && (textured ? !raw : gouraud);
    const int64_t s0 = -(c.y - b.y), s1 = -(a.y - c.y), s2 = -(b.y - a.y);  // per step right
    // Flat, opaque and unmasked: one value, what plot() would write, straight into VRAM (the
    // loop stays inside the drawing area, so plot()'s other checks always pass).
    const bool flat = !gouraud && !textured && !semi && !draw_.mask_check;
    const auto flat_value =
        static_cast<uint16_t>(a.r >> 3 | (a.g >> 3) << 5 | (a.b >> 3) << 10 | (draw_.mask_set ? 0x8000 : 0));
    for (int32_t y = y1; y <= y2; ++y) {
        int64_t w0 = edge(b, c, x1, y), w1 = edge(c, a, x1, y), w2 = edge(a, b, x1, y);
        // Each attribute is (pa * w0 + pb * w1 + pc * w2) / area, rounded down (weights are
        // never negative inside), stepped along the row instead of divided at each pixel.
        const auto lerp = [&](uint32_t pa, uint32_t pb, uint32_t pc) {
            return Lerp(pa * w0 + pb * w1 + pc * w2, pa * s0 + pb * s1 + pc * s2, area);
        };
        Lerp lr = lerp(a.r, b.r, c.r), lg = lerp(a.g, b.g, c.g), lb = lerp(a.b, b.b, c.b);
        Lerp lu = lerp(a.u, b.u, c.u), lv = lerp(a.v, b.v, c.v);
        for (int32_t x = x1; x <= x2; ++x, w0 += s0, w1 += s1, w2 += s2) {
            const bool inside = w0 + bias0 >= 0 && w1 + bias1 >= 0 && w2 + bias2 >= 0;
            if (inside && flat) {
                vram_[static_cast<uint32_t>(y) * kVramWidth + static_cast<uint32_t>(x)] = flat_value;
            } else if (inside) {
                const uint32_t r = gouraud ? lr.value() : a.r, g = gouraud ? lg.value() : a.g;
                const uint32_t bl = gouraud ? lb.value() : a.b;
                if (textured) plot_texel(x, y, texel(lu.value(), lv.value(), clut), r, g, bl, raw, dither, semi);
                else plot(x, y, r, g, bl, dither, semi, 0);
            }
            if (gouraud) lr.next(), lg.next(), lb.next();
            if (textured) lu.next(), lv.next();
        }
    }
}

void Gpu::line(const Vertex& a, const Vertex& b, bool gouraud, bool semi) {
    const int32_t dx = b.x - a.x, dy = b.y - a.y;
    if (std::abs(dx) > 1023 || std::abs(dy) > 511) return;  // psx-spx: too long, not drawn
    const int32_t steps = std::max(std::abs(dx), std::abs(dy));
    const bool dither = kDitherBit(draw_.texpage);  // psx-spx: every line, shaded or not
    if (steps == 0) {  // psx-spx: one pixel in the first vertex's colour
        plot(a.x, a.y, a.r, a.g, a.b, dither, semi, 0);
        return;
    }
    const auto lerp = [&](uint32_t p, uint32_t q, int32_t i) {
        return gouraud ? static_cast<uint32_t>(static_cast<int32_t>(p) + (static_cast<int32_t>(q) - static_cast<int32_t>(p)) * i / steps) : p;
    };
    for (int32_t i = 0; i <= steps; ++i) {  // both ends included
        plot(a.x + div_round(dx * i, steps), a.y + div_round(dy * i, steps), lerp(a.r, b.r, i), lerp(a.g, b.g, i),
             lerp(a.b, b.b, i), dither, semi, 0);
    }
}

void Gpu::rectangle() {
    const uint32_t c = cmd_[0] >> 24, size = c >> 3 & 3;
    const bool textured = c & 0x04, semi = c & 0x02, raw = c & 0x01;
    uint32_t at = 1, clut = 0, u0 = 0, v0 = 0, w = 1, h = 1;
    Vertex p = vertex(cmd_[at++]);
    set_color(p, cmd_[0]);
    if (textured) {
        const uint32_t uv = cmd_[at++];
        u0 = uv & 0xFF, v0 = uv >> 8 & 0xFF, clut = uv >> 16;
    }
    if (size == 0) {
        w = cmd_[at] & 0x3FF, h = cmd_[at] >> 16 & 0x1FF;
    } else if (size != 1) {
        w = h = size == 2 ? 8 : 16;
    }
    // psx-spx: rectangles are never dithered, and use the texture page E1h set.
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const int32_t px = p.x + static_cast<int32_t>(x), py = p.y + static_cast<int32_t>(y);
            if (textured) plot_texel(px, py, texel(u0 + x, v0 + y, clut), p.r, p.g, p.b, raw, false, semi);
            else plot(px, py, p.r, p.g, p.b, false, semi, 0);
        }
    }
}

}  // namespace anqa::ps1
