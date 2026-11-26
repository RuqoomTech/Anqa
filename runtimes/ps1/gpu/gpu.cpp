#include "gpu/gpu.h"

#include <cstdio>

namespace anqa::ps1 {
namespace {

// GPUSTAT bits (psx-spx "GPU Status Register") this file keeps in status_ or works out.
constexpr uint32_t kHds2 = 1u << 16, kVds = 1u << 19, kDepth24 = 1u << 21, kInterlace = 1u << 22;
constexpr uint32_t kDisplayOff = 1u << 23, kIrq = 1u << 24, kDmaRequest = 1u << 25, kReadyCommand = 1u << 26,
                   kReadyVram = 1u << 27, kReadyDma = 1u << 28, kOdd = 1u << 31;
constexpr uint32_t kModeBits = 0x7F4000;  // bits 14 and 16-22, from GP1(08h)
constexpr uint32_t kDirectionBits = 3u << 29;

int32_t sext11(uint32_t v) { return static_cast<int32_t>(v << 21) >> 21; }

// The words a GP0 command takes, by its top byte (psx-spx "GPU Command Summary"). Polylines
// run until their end code and are handled apart.
uint32_t words_for(uint32_t c) {
    switch (c >> 5) {
        case 0: return c == 0x02 ? 3 : 1;  // fill; the rest are one-word NOPs, IRQ and cache
        case 1: {                           // polygon
            const uint32_t n = c & 0x08 ? 4 : 3, tex = c >> 2 & 1, gouraud = c >> 4 & 1;
            return 1 + n * (1 + tex) + (n - 1) * gouraud;
        }
        case 2: return 3 + (c >> 4 & 1);   // a single line
        case 3: return 2 + (c >> 2 & 1) + ((c >> 3 & 3) == 0);  // rectangle
        case 4: return 4;                   // VRAM to VRAM
        case 5:
        case 6: return 3;                   // CPU to VRAM, VRAM to CPU: then the data
        default: return 1;                  // E0h-FFh
    }
}

}  // namespace

Gpu::Gpu(Irq& irq, Bus::LogFn log, void* user)
    : irq_(irq), log_(log), user_(user), vram_(kVramWidth * kVramHeight, 0) {
    status_ = kDisplayOff;  // as GP1(00h) leaves it
    hrange_ = 0x200 | (0x200 + 2560) << 12;
    vrange_ = 0x10 | (0x10 + 240) << 10;
}

uint32_t Gpu::read(uint32_t reg) {
    if (reg == kGp0) return gpuread();
    uint32_t s = (draw_.texpage & 0x7FF) | (draw_.texpage >> 11 & 1) << 15 | (draw_.mask_set ? 1u << 11 : 0) |
                 (draw_.mask_check ? 1u << 12 : 0) | (status_ & (kModeBits | kDisplayOff | kIrq | kDirectionBits));
    // Bit 13: the interlace field, always 1 when not interlaced. shortcut: 1 in even frames,
    // when bit 31 is 0.
    if (!(status_ & kInterlace) || !(frame_ & 1)) s |= 1u << 13;
    // shortcut: always ready for a command and a DMA block; ready to send while a read lasts.
    s |= kReadyCommand | kReadyDma | (rleft_ ? kReadyVram : 0);
    // Bit 25 follows GP1(04h): off (0), the FIFO not full (1), as bit 28 (2) or as bit 27 (3).
    const uint32_t direction = status_ >> 29 & 3;
    if (direction == 1 || direction == 2 || (direction == 3 && rleft_)) s |= kDmaRequest;
    if (odd_) s |= kOdd;
    return s;
}

void Gpu::write(uint32_t reg, uint32_t value) {
    if (reg == kGp0) gp0(value);
    else gp1(value);
}

void Gpu::scan(uint32_t line, uint64_t frame, bool vblank) {
    frame_ = frame;
    // In 480-line interlaced modes bit 31 changes each frame, otherwise each scanline; it's 0
    // in VBlank.
    const bool interlaced = (status_ & kVds) && (status_ & kInterlace);
    odd_ = !vblank && ((interlaced ? frame : line) & 1);
}

void Gpu::first(const char* port, uint32_t word) {
    if (gp0_words_ + gp1_commands_ != 1 || !log_) return;
    char line[128];
    std::snprintf(line, sizeof line, "gpu: first command %s(%02Xh), word 0x%08x, in frame %llu", port, word >> 24,
                  word, static_cast<unsigned long long>(frame_));
    log_(user_, line);
}

Vertex Gpu::vertex(uint32_t xy) const {
    Vertex v;
    v.x = sext11(xy & 0x7FF) + draw_.offset_x;
    v.y = sext11(xy >> 16 & 0x7FF) + draw_.offset_y;
    return v;
}

void Gpu::put(uint32_t x, uint32_t y, uint16_t value) {
    uint16_t& p = vram_[(y & 511) * kVramWidth + (x & 1023)];
    if (draw_.mask_check && (p & 0x8000)) return;
    p = value | (draw_.mask_set ? 0x8000 : 0);
}

void Gpu::gp0(uint32_t word) {
    ++gp0_words_;
    first("GP0", word);
    if (mode_ == Mode::ToVram) {
        for (uint32_t half : {word & 0xFFFF, word >> 16}) {
            if (!tleft_) break;  // an odd count's padding halfword
            put(tx_ + tpos_ % tw_, ty_ + tpos_ / tw_, static_cast<uint16_t>(half));
            ++tpos_;
            --tleft_;
        }
        if (!tleft_) mode_ = Mode::Command;
        return;
    }
    if (mode_ == Mode::Polyline) {
        const bool gouraud = cmd_[0] & (1u << 28);
        // psx-spx: a word with (w AND F000F000h) = 50005000h where the next vertex would start
        // ends it, after two vertices at least.
        if (line_count_ >= 2 && !(gouraud && line_color_waiting_) && (word & 0xF000F000) == 0x50005000) {
            mode_ = Mode::Command;
            cmd_.clear();
            return;
        }
        if (gouraud && !line_color_waiting_) {
            line_color_ = word;
            line_color_waiting_ = true;
            return;
        }
        Vertex v = vertex(word);
        const uint32_t color = gouraud ? line_color_ : cmd_[0];
        v.r = color & 0xFF;
        v.g = color >> 8 & 0xFF;
        v.b = color >> 16 & 0xFF;
        line_color_waiting_ = false;
        if (line_count_++) line(line_last_, v, gouraud, cmd_[0] & (1u << 25));
        line_last_ = v;
        return;
    }
    if (cmd_.empty()) {
        const uint32_t c = word >> 24;
        if (c >> 5 == 2 && (c & 0x08)) {  // a polyline: its first vertex's colour is in this word
            cmd_.assign(1, word);
            mode_ = Mode::Polyline;
            line_count_ = 0;
            line_color_ = word;
            line_color_waiting_ = true;
            return;
        }
        want_ = words_for(c);
    }
    cmd_.push_back(word);
    if (cmd_.size() < want_) return;
    execute();
    cmd_.clear();
}

void Gpu::execute() {
    const uint32_t w0 = cmd_[0], c = w0 >> 24;
    switch (c >> 5) {
        case 0:
            if (c == 0x02) fill(w0, cmd_[1], cmd_[2]);
            if (c == 0x1F) {  // the GPU's IRQ, acknowledged by GP1(02h)
                status_ |= kIrq;
                irq_.raise(IrqLine::Gpu);
            }
            break;  // 01h clears the texture cache, which isn't modelled; the rest are NOPs
        case 1: polygon(); break;
        case 2: {
            const bool gouraud = c & 0x10;
            Vertex a = vertex(cmd_[1]), b = vertex(cmd_[gouraud ? 3 : 2]);
            const uint32_t cb = gouraud ? cmd_[2] : w0;
            a.r = w0 & 0xFF, a.g = w0 >> 8 & 0xFF, a.b = w0 >> 16 & 0xFF;
            b.r = cb & 0xFF, b.g = cb >> 8 & 0xFF, b.b = cb >> 16 & 0xFF;
            line(a, b, gouraud, c & 0x02);
            break;
        }
        case 3: rectangle(); break;
        case 4: copy(cmd_[1], cmd_[2], cmd_[3]); break;
        case 5:
        case 6: {
            // psx-spx: X AND 3FFh, Y AND 1FFh, sizes ((size - 1) AND mask) + 1.
            const uint32_t x = cmd_[1] & 0x3FF, y = cmd_[1] >> 16 & 0x1FF;
            const uint32_t w = ((cmd_[2] & 0xFFFF) - 1 & 0x3FF) + 1, h = ((cmd_[2] >> 16) - 1 & 0x1FF) + 1;
            if (c >> 5 == 5) {
                tx_ = x, ty_ = y, tw_ = w, tpos_ = 0, tleft_ = w * h;
                mode_ = Mode::ToVram;
            } else {
                rx_ = x, ry_ = y, rw_ = w, rpos_ = 0, rleft_ = w * h;
            }
            break;
        }
        default:
            switch (c) {
                case 0xE1: draw_.texpage = w0 & 0x3FFF; break;
                case 0xE2: draw_.window = w0 & 0xFFFFF; break;
                case 0xE3: draw_.area_x1 = w0 & 0x3FF, draw_.area_y1 = w0 >> 10 & 0x1FF; break;
                case 0xE4: draw_.area_x2 = w0 & 0x3FF, draw_.area_y2 = w0 >> 10 & 0x1FF; break;
                case 0xE5: draw_.offset_x = sext11(w0 & 0x7FF), draw_.offset_y = sext11(w0 >> 11 & 0x7FF); break;
                case 0xE6: draw_.mask_set = w0 & 1, draw_.mask_check = w0 & 2; break;
                default: break;  // E0h, E7h-FFh: NOPs
            }
    }
}

uint32_t Gpu::gpuread() {
    if (!rleft_) return read_latch_;
    uint32_t word = 0;
    for (uint32_t i = 0; i < 2 && rleft_; ++i, ++rpos_, --rleft_) {
        // shortcut: psx-spx doesn't say which halfword comes first; the first pixel is the low one.
        word |= static_cast<uint32_t>(pixel(rx_ + rpos_ % rw_, ry_ + rpos_ / rw_)) << 16 * i;
    }
    read_latch_ = word;
    return word;
}

void Gpu::gp1(uint32_t word) {
    ++gp1_commands_;
    first("GP1", word);
    const uint32_t c = word >> 24 & 0x3F;  // 40h-FFh mirror 00h-3Fh
    switch (c) {
        case 0x00:
            status_ = kDisplayOff;
            draw_ = DrawState{};
            display_x_ = display_y_ = 0;
            hrange_ = 0x200 | (0x200 + 2560) << 12;
            vrange_ = 0x10 | (0x10 + 240) << 10;
            [[fallthrough]];
        case 0x01:  // the command FIFO, and any transfer in either direction
            mode_ = Mode::Command;
            cmd_.clear();
            tleft_ = 0;
            rleft_ = 0;
            break;
        case 0x02: status_ &= ~kIrq; break;
        case 0x03: status_ = (status_ & ~kDisplayOff) | (word & 1) << 23; break;
        case 0x04: status_ = (status_ & ~kDirectionBits) | (word & 3) << 29; break;
        case 0x05: display_x_ = word & 0x3FF, display_y_ = word >> 10 & 0x1FF; break;
        case 0x06: hrange_ = word & 0xFFFFFF; break;
        case 0x07: vrange_ = word & 0xFFFFF; break;
        case 0x08: {  // GPUSTAT bits 17-22 from bits 0-5, 16 from 6, 14 from 7
            const uint32_t mode = (word & 0x3F) << 17 | (word >> 6 & 1) << 16 | (word >> 7 & 1) << 14;
            status_ = (status_ & ~kModeBits) | mode;
            break;
        }
        default:
            if (c >= 0x10 && c <= 0x1F) {  // GP1(10h): an internal register to GPUREAD (v0)
                switch (word & 7) {
                    case 2: read_latch_ = draw_.window; break;
                    case 3: read_latch_ = draw_.area_x1 | draw_.area_y1 << 10; break;
                    case 4: read_latch_ = draw_.area_x2 | draw_.area_y2 << 10; break;
                    case 5:
                        read_latch_ = (static_cast<uint32_t>(draw_.offset_x) & 0x7FF) |
                                      (static_cast<uint32_t>(draw_.offset_y) & 0x7FF) << 11;
                        break;
                    default: break;  // the old value stays
                }
            }
            break;  // the rest isn't on the v0 GPU
    }
}

uint32_t Gpu::display_width() const {
    static constexpr uint32_t kWidths[4] = {256, 320, 512, 640};
    return status_ & kHds2 ? 368 : kWidths[status_ >> 17 & 3];
}

uint32_t Gpu::display_height() const { return (status_ & kVds) && (status_ & kInterlace) ? 480 : 240; }

uint32_t Gpu::dot_divider() const {
    static constexpr uint32_t kDividers[4] = {10, 8, 5, 4};
    return status_ & kHds2 ? 7 : kDividers[status_ >> 17 & 3];
}

void Gpu::display_rgba(uint8_t* out) const {
    const uint32_t w = display_width(), h = display_height();
    const bool off = status_ & kDisplayOff, depth24 = status_ & kDepth24;
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t line = display_y_ + y;
        for (uint32_t x = 0; x < w; ++x, out += 4) {
            uint32_t r = 0, g = 0, b = 0;
            if (off) {
            } else if (depth24) {  // 3 bytes a pixel, R first, from the line's bytes
                const auto byte = [&](uint32_t at) { return pixel(at >> 1, line) >> (at & 1) * 8 & 0xFF; };
                const uint32_t at = display_x_ * 2 + x * 3;
                r = byte(at), g = byte(at + 1), b = byte(at + 2);
            } else {
                const uint32_t p = pixel(display_x_ + x, line);
                r = (p & 31) << 3 | (p & 31) >> 2;
                g = (p >> 5 & 31) << 3 | (p >> 5 & 31) >> 2;
                b = (p >> 10 & 31) << 3 | (p >> 10 & 31) >> 2;
            }
            out[0] = static_cast<uint8_t>(r), out[1] = static_cast<uint8_t>(g), out[2] = static_cast<uint8_t>(b);
            out[3] = 255;
        }
    }
}

}  // namespace anqa::ps1
