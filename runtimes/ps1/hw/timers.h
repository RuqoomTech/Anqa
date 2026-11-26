// The PS1's three timers (root counters, #85), from psx-spx "Timers": at 1F801100h + n*10h the
// counter, mode and target registers. 16-bit counters on the system clock, the dot clock
// (timer 0), HBlank (timer 1) or the system clock / 8 (timer 2), with resets at the target,
// IRQs at the target or FFFFh, and sync to HBlank (timer 0) or VBlank (timer 1).
//
// Counters are brought up to date lazily: sync(now) before reading or writing, and at every
// blanking edge (the caller ends its CPU slices there and at next_event()).
#pragma once

#include "hw/irq.h"

#include <array>
#include <cstdint>

namespace anqa::ps1 {

class Timers {
public:
    explicit Timers(Irq& irq) : irq_(irq) {}

    static bool claims(uint32_t reg) { return reg >= 0x100 && reg < 0x130; }
    uint32_t read(uint32_t reg, uint64_t now);
    void write(uint32_t reg, uint32_t value, uint32_t bytes, uint64_t now);

    // Counts up to cycle `now` with the blanking as it was since the last call.
    void sync(uint64_t now);
    // The blanking from `now` on (after sync(now)): starts reset or release synced timers, and
    // an HBlank start is timer 1's tick on the HBlank clock.
    void blank(bool hblank, bool vblank);
    // The cycle of the next IRQ a timer can raise on a clock counted in cycles; UINT64_MAX if
    // none. HBlank-clocked and paused timers change only at blanking edges.
    uint64_t next_event(uint64_t now) const;
    // Timer 0's dot clock: video cycles a dot, from the GPU's display width (GP1(08h)).
    void set_dot_divider(uint32_t divider, uint64_t now);

private:
    struct Timer {
        uint32_t count = 0, mode = 0x400, target = 0;
        uint64_t ticks = 0;    // its clock's ticks at the last sync
        bool fired = false;    // a one-shot timer's IRQ came
        bool waiting = false;  // sync mode 3: paused until the first blank
    };

    uint64_t source_ticks(uint32_t n, uint64_t cycle) const;  // UINT64_MAX: an HBlank clock
    uint64_t cycle_of_tick(uint32_t n, uint64_t tick) const;
    bool running(uint32_t n) const;
    bool irq_possible(const Timer& t) const;
    uint64_t ticks_to(const Timer& t, uint32_t value) const;
    void advance(uint32_t n, uint64_t ticks);
    void reached(uint32_t n, uint32_t flag, bool irq);

    Irq& irq_;
    std::array<Timer, 3> t_{};
    bool hblank_ = false, vblank_ = false;
    uint64_t dot_divider_ = 10;  // 256 dots a line, the GPU's width after reset
    uint64_t dot_start_ = 0;     // the video cycle dots count from: the last width change's dot
};

}  // namespace anqa::ps1
