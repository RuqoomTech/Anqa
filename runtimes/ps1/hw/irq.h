// The PS1 interrupt controller (#85), from psx-spx "Interrupts": I_STAT at 1F801070h, I_MASK
// at 1F801074h. A source sets its I_STAT bit on each of its edges; I_STAT AND I_MASK drives
// the CPU's hardware interrupt line (COP0 Cause bit 10), which isn't a latch.
#pragma once

#include <cstdint>

namespace anqa::ps1 {

enum class IrqLine : uint32_t {
    Vblank = 0, Gpu = 1, Cdrom = 2, Dma = 3, Timer0 = 4, Timer1 = 5, Timer2 = 6, Pad = 7, Sio = 8, Spu = 9,
    Lightpen = 10,
};

class Irq {
public:
    static constexpr uint32_t kStat = 0x070, kMask = 0x074;  // offsets from 1F801000h
    static bool claims(uint32_t reg) { return reg == kStat || reg == kMask; }

    void raise(IrqLine line) { stat_ |= 1u << static_cast<uint32_t>(line); }
    bool pending() const { return stat_ & mask_; }

    uint32_t read(uint32_t reg) const { return reg == kStat ? stat_ : mask_; }
    // `bytes` has the bits the access touched.
    void write(uint32_t reg, uint32_t value, uint32_t bytes) {
        if (reg == kStat) {
            stat_ &= value | ~bytes;  // 0 acknowledges a bit, 1 leaves it alone
        } else {
            mask_ = ((mask_ & ~bytes) | (value & bytes)) & kBits;
        }
    }

private:
    static constexpr uint32_t kBits = 0x7FF;  // bits 11-31 are always 0
    uint32_t stat_ = 0, mask_ = 0;
};

}  // namespace anqa::ps1
