#include "hw/gpu_port.h"

#include <cstdio>

namespace anqa::ps1 {
namespace {

// GPUSTAT bits (psx-spx "GPU Status Register").
constexpr uint32_t kDmaRequest = 1u << 25, kReadyCommand = 1u << 26, kReadyVram = 1u << 27,
                   kReadyDma = 1u << 28, kOdd = 1u << 31;
constexpr uint32_t kVertical480 = 1u << 19, kInterlace = 1u << 22;

}  // namespace

uint32_t GpuPort::read(uint32_t reg) const {
    if (reg == kGp0) return 0;  // GPUREAD. shortcut: no VRAM to read until #86
    // shortcut: always ready for a command and a DMA block, with nothing to send.
    uint32_t s = (status_ | kReadyCommand | kReadyDma) & ~kReadyVram;
    // Bit 25 follows the DMA direction GP1(04h) set: off (0), the FIFO not full (1), as bit 28
    // (1) or as bit 27 (0).
    const uint32_t direction = status_ >> 29 & 3;
    if (direction == 1 || direction == 2) s |= kDmaRequest;
    if (odd_) s |= kOdd;
    return s;
}

void GpuPort::write(uint32_t reg, uint32_t value) {
    if (reg == kGp0) gp0(value);
    else gp1(value);
}

void GpuPort::scan(uint32_t line, uint64_t frame, bool vblank) {
    frame_ = frame;
    // In 480-line interlaced modes bit 31 changes each frame, otherwise each scanline; it's 0
    // in VBlank.
    const bool interlaced = (status_ & kVertical480) && (status_ & kInterlace);
    odd_ = !vblank && ((interlaced ? frame : line) & 1);
}

void GpuPort::first(const char* port, uint32_t word) {
    if (gp0_words_ + gp1_commands_ != 1 || !log_) return;
    char line[128];
    std::snprintf(line, sizeof line, "gpu: first command %s(%02Xh), word 0x%08x, in frame %llu", port, word >> 24,
                  word, static_cast<unsigned long long>(frame_));
    log_(user_, line);
}

// shortcut: GP0 commands are counted, not drawn; the GPU comes in #86.
void GpuPort::gp0(uint32_t word) {
    ++gp0_words_;
    first("GP0", word);
}

void GpuPort::gp1(uint32_t word) {
    ++gp1_commands_;
    first("GP1", word);
    switch (word >> 24 & 0x3F) {
        case 0x00: status_ = kResetStatus; break;
        case 0x03: status_ = (status_ & ~(1u << 23)) | (word & 1) << 23; break;  // display off
        case 0x04: status_ = (status_ & ~(3u << 29)) | (word & 3) << 29; break;  // DMA direction
        case 0x08: {  // display mode: GPUSTAT bits 17-22 from bits 0-5, 16 from 6, 14 from 7
            const uint32_t mode = (word & 0x3F) << 17 | (word >> 6 & 1) << 16 | (word >> 7 & 1) << 14;
            status_ = (status_ & ~0x7F4000u) | mode;
            break;
        }
        default: break;  // shortcut: the rest of GP1 waits for the GPU (#86)
    }
}

}  // namespace anqa::ps1
