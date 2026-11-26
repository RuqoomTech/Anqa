// The PS1 GPU (#86, ADR 0013), from psx-spx "Graphics Processing Unit (GPU)": GP0
// (1F801810h) takes drawing and transfer commands, GP1 (1F801814h) display commands, and
// reads give GPUREAD and GPUSTAT. VRAM is 1024x512 16-bit pixels drawn by our own software
// rasterizer (raster.cpp); the display area comes out as RGBA8 for the host's frame image.
//
// shortcut: commands finish at once and the FIFO is always ready (no GPU timing); there's no
// texture cache. The GPU behaves as the old (v0) chip, which SCPH1001 has.
#pragma once

#include "hw/dma.h"
#include "hw/irq.h"
#include "mem/bus.h"

#include <cstdint>
#include <vector>

namespace anqa::ps1 {

constexpr uint32_t kVramWidth = 1024, kVramHeight = 512;

// The drawing environment GP0(E1h) to GP0(E6h) set.
struct DrawState {
    uint32_t texpage = 0;              // E1h bits 0-13 (GPUSTAT 0-10, 15)
    uint32_t window = 0;               // E2h bits 0-19
    uint32_t area_x1 = 0, area_y1 = 0;  // E3h, inclusive
    uint32_t area_x2 = 0, area_y2 = 0;  // E4h, inclusive
    int32_t offset_x = 0, offset_y = 0;  // E5h, 11-bit signed
    bool mask_set = false, mask_check = false;  // E6h bits 0 and 1
};

// A vertex after its parameter words: position (with the drawing offset), colour, texture.
struct Vertex {
    int32_t x = 0, y = 0;
    uint32_t r = 0, g = 0, b = 0;  // 8-bit
    uint32_t u = 0, v = 0;         // 8-bit
};

class Gpu final : public DmaDevice {
public:
    static constexpr uint32_t kGp0 = 0x810, kGp1 = 0x814;  // offsets from 1F801000h
    static constexpr uint32_t kResetStatus = 0x14802000;   // psx-spx: GPUSTAT after GP1(00h)

    explicit Gpu(Irq& irq, Bus::LogFn log = nullptr, void* user = nullptr);

    static bool claims(uint32_t reg) { return reg == kGp0 || reg == kGp1; }
    uint32_t read(uint32_t reg);  // GPUREAD (a VRAM read moves on) or GPUSTAT
    void write(uint32_t reg, uint32_t value);

    void dma_write(uint32_t word) override { gp0(word); }
    uint32_t dma_read() override { return gpuread(); }

    // The video position, for GPUSTAT bits 13 and 31.
    void scan(uint32_t line, uint64_t frame, bool vblank);

    // The display: its size from GP1(08h), and its pixels from GP1(05h)'s VRAM position as
    // RGBA8, black while GP1(03h) turns it off. shortcut: GP1(06h) and GP1(07h) don't crop it;
    // 240 or 480 lines (NTSC); an interlaced display shows both fields at once.
    uint32_t display_width() const;
    uint32_t display_height() const;
    void display_rgba(uint8_t* out) const;  // display_width() * display_height() * 4 bytes
    // The video clock cycles a dot takes at the display width: 10, 8, 7, 5 or 4.
    uint32_t dot_divider() const;

    const uint16_t* vram() const { return vram_.data(); }
    uint16_t pixel(uint32_t x, uint32_t y) const { return vram_[(y & 511) * kVramWidth + (x & 1023)]; }
    uint64_t gp0_words() const { return gp0_words_; }
    uint64_t gp1_commands() const { return gp1_commands_; }

private:
    enum class Mode { Command, ToVram, Polyline };

    void gp0(uint32_t word);
    void gp1(uint32_t word);
    uint32_t gpuread();
    void execute();                    // the command in cmd_ has all its words
    void first(const char* port, uint32_t word);

    // raster.cpp
    void fill(uint32_t color, uint32_t xy, uint32_t wh);
    void copy(uint32_t src, uint32_t dst, uint32_t wh);
    void polygon();
    void line(const Vertex& a, const Vertex& b, bool gouraud, bool semi);
    void rectangle();
    void triangle(const Vertex& a, const Vertex& b, const Vertex& c, bool gouraud, bool textured, bool raw,
                  bool semi, uint32_t clut);
    void plot(int32_t x, int32_t y, uint32_t r8, uint32_t g8, uint32_t b8, bool dither, bool semi, uint32_t bit15);
    void plot_texel(int32_t x, int32_t y, uint32_t texel, uint32_t r8, uint32_t g8, uint32_t b8, bool raw, bool dither,
                    bool semi);
    uint32_t texel(uint32_t u, uint32_t v, uint32_t clut) const;
    void put(uint32_t x, uint32_t y, uint16_t value);  // a transfer's pixel, with the mask bits
    Vertex vertex(uint32_t xy) const;

    Irq& irq_;
    Bus::LogFn log_;
    void* user_;
    std::vector<uint16_t> vram_;
    DrawState draw_;
    uint32_t status_ = kResetStatus;   // GPUSTAT bits 11-24 and 29-30 (the rest are worked out)
    uint32_t display_x_ = 0, display_y_ = 0;  // GP1(05h)
    uint32_t hrange_ = 0, vrange_ = 0;        // GP1(06h), GP1(07h): kept, not used yet
    uint32_t read_latch_ = 0;                 // GPUREAD outside a VRAM read: GP1(10h)'s answer

    Mode mode_ = Mode::Command;
    std::vector<uint32_t> cmd_;        // the command's words so far
    uint32_t want_ = 0;                // the words the command takes
    // A CPU-to-VRAM transfer's rectangle, its next pixel and how many are left.
    uint32_t tx_ = 0, ty_ = 0, tw_ = 0, tpos_ = 0, tleft_ = 0;
    // A VRAM-to-CPU transfer's, read through GPUREAD.
    uint32_t rx_ = 0, ry_ = 0, rw_ = 0, rpos_ = 0, rleft_ = 0;
    // A polyline: its last vertex, how many it has, and a colour word waiting for its vertex.
    Vertex line_last_{};
    uint32_t line_count_ = 0, line_color_ = 0;
    bool line_color_waiting_ = false;

    bool odd_ = false;
    uint64_t frame_ = 0;
    uint64_t gp0_words_ = 0, gp1_commands_ = 0;
};

}  // namespace anqa::ps1
