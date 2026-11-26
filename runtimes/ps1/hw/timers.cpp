#include "hw/timers.h"

#include "hw/video.h"

#include <algorithm>

namespace anqa::ps1 {
namespace {

// Mode register bits (psx-spx "Timers").
constexpr uint32_t kSyncEnable = 1u << 0, kResetAtTarget = 1u << 3, kIrqAtTarget = 1u << 4,
                   kIrqAtFfff = 1u << 5, kRepeat = 1u << 6, kToggle = 1u << 7, kClock = 1u << 8,
                   kDiv8 = 1u << 9, kNoIrq = 1u << 10, kReachedTarget = 1u << 11, kReachedFfff = 1u << 12;
constexpr uint64_t kNever = UINT64_MAX;

uint32_t sync_mode(uint32_t mode) { return mode >> 1 & 3; }

}  // namespace

uint64_t Timers::source_ticks(uint32_t n, uint64_t cycle) const {
    const uint32_t mode = t_[n].mode;
    if (n == 0 && (mode & kClock)) return (video_cycles(cycle) - dot_start_) / dot_divider_;
    if (n == 1 && (mode & kClock)) return kNever;  // HBlank: counted in blank()
    if (n == 2 && (mode & kDiv8)) return cycle / 8;
    return cycle;
}

uint64_t Timers::cycle_of_tick(uint32_t n, uint64_t tick) const {
    const uint32_t mode = t_[n].mode;
    if (n == 0 && (mode & kClock)) return cpu_cycle_at(dot_start_ + tick * dot_divider_);
    if (n == 2 && (mode & kDiv8)) return tick * 8;
    return tick;
}

bool Timers::running(uint32_t n) const {
    const Timer& t = t_[n];
    if (!(t.mode & kSyncEnable)) return true;
    const uint32_t m = sync_mode(t.mode);
    if (n == 2) return m == 1 || m == 2;  // 0 and 3 stop the counter
    const bool blank = n == 0 ? hblank_ : vblank_;
    switch (m) {
        case 0: return !blank;    // paused during the blank
        case 1: return true;      // reset at the blank's start
        case 2: return blank;     // reset at the blank's start, paused outside it
        default: return !t.waiting;  // paused until the first blank, then free
    }
}

bool Timers::irq_possible(const Timer& t) const {
    return (t.mode & (kIrqAtTarget | kIrqAtFfff)) && ((t.mode & kRepeat) || !t.fired);
}

// Ticks (at least 1) until the counter next reads `value`; kNever if it never does.
uint64_t Timers::ticks_to(const Timer& t, uint32_t value) const {
    const bool reset = t.mode & kResetAtTarget;
    const uint32_t wrap = reset && t.count <= t.target ? t.target : 0xFFFF;  // its last value before 0
    if (value > t.count && value <= wrap) return value - t.count;
    const uint32_t next_wrap = reset ? t.target : 0xFFFF;  // the lap after this one starts at 0
    if (value <= next_wrap) return (wrap - t.count + 1) + value;
    return kNever;
}

void Timers::reached(uint32_t n, uint32_t flag, bool irq) {
    Timer& t = t_[n];
    t.mode |= flag;
    if (!irq || (!(t.mode & kRepeat) && t.fired)) return;  // a one-shot timer's IRQ comes once
    t.fired = true;
    if (t.mode & kToggle) {
        t.mode ^= kNoIrq;
        if (t.mode & kNoIrq) return;  // an IRQ when bit 10 goes to 0
    }
    // shortcut: in pulse mode bit 10 stays 1; psx-spx's few cycles at 0 aren't modelled.
    irq_.raise(static_cast<IrqLine>(static_cast<uint32_t>(IrqLine::Timer0) + n));
}

void Timers::advance(uint32_t n, uint64_t ticks) {
    Timer& t = t_[n];
    const bool reset = t.mode & kResetAtTarget;
    while (ticks) {
        const uint32_t wrap = reset && t.count <= t.target ? t.target : 0xFFFF;
        const uint64_t to_wrap = wrap - t.count + 1;  // ticks until the counter reads 0
        uint64_t d = to_wrap;
        if (t.target > t.count && t.target <= wrap) d = std::min<uint64_t>(d, t.target - t.count);
        if (wrap == 0xFFFF && t.count < 0xFFFF) d = std::min<uint64_t>(d, 0xFFFF - t.count);
        if (ticks < d) {
            t.count += static_cast<uint32_t>(ticks);
            return;
        }
        ticks -= d;
        t.count = d == to_wrap ? 0 : t.count + static_cast<uint32_t>(d);
        if (t.count == t.target) reached(n, kReachedTarget, t.mode & kIrqAtTarget);
        if (t.count == 0xFFFF) reached(n, kReachedFfff, t.mode & kIrqAtFfff);
        // Once no IRQ can come, whole laps from 0 only set flags: set them and skip the laps.
        if (t.count == 0 && !irq_possible(t)) {
            const uint64_t lap = (reset ? t.target : 0xFFFFu) + uint64_t{1};
            if (ticks >= lap) t.mode |= kReachedTarget | (reset && t.target < 0xFFFF ? 0 : kReachedFfff);
            ticks %= lap;
        }
    }
}

void Timers::sync(uint64_t now) {
    for (uint32_t n = 0; n < 3; ++n) {
        const uint64_t ticks = source_ticks(n, now);
        if (ticks == kNever) continue;
        const uint64_t d = ticks - t_[n].ticks;
        t_[n].ticks = ticks;
        if (d && running(n)) advance(n, d);
    }
}

void Timers::set_dot_divider(uint32_t divider, uint64_t now) {
    sync(now);  // counted at the old width up to now
    // The dot under way when the width changes counts once, when it ends at the new width (or
    // at once, if it has already lasted that long): dots start from its start from now on.
    const uint64_t video = video_cycles(now);
    dot_start_ = video - (video - dot_start_) % dot_divider_;
    dot_divider_ = divider;
    if (t_[0].mode & kClock) t_[0].ticks = 0;  // none of the new dots counted yet
}

void Timers::blank(bool hblank, bool vblank) {
    const bool starts[2] = {hblank && !hblank_, vblank && !vblank_};
    hblank_ = hblank;
    vblank_ = vblank;
    for (uint32_t n = 0; n < 2; ++n) {
        Timer& t = t_[n];
        if (!starts[n] || !(t.mode & kSyncEnable)) continue;
        const uint32_t m = sync_mode(t.mode);
        if (m == 1 || m == 2) t.count = 0;
        if (m == 3) t.waiting = false;
    }
    if (starts[0] && (t_[1].mode & kClock) && running(1)) advance(1, 1);
}

uint64_t Timers::next_event(uint64_t now) const {
    uint64_t best = kNever;
    for (uint32_t n = 0; n < 3; ++n) {
        const Timer& t = t_[n];
        if (!irq_possible(t) || !running(n) || source_ticks(n, now) == kNever) continue;
        uint64_t d = kNever;
        if (t.mode & kIrqAtTarget) d = std::min(d, ticks_to(t, t.target));
        if (t.mode & kIrqAtFfff) d = std::min(d, ticks_to(t, 0xFFFF));
        if (d != kNever) best = std::min(best, cycle_of_tick(n, t.ticks + d));
    }
    return best;
}

uint32_t Timers::read(uint32_t reg, uint64_t now) {
    sync(now);
    Timer& t = t_[(reg - 0x100) >> 4];
    switch (reg & 0xF) {
        case 0x0: return t.count;
        case 0x4: {
            const uint32_t mode = t.mode;
            t.mode &= ~(kReachedTarget | kReachedFfff);  // cleared by reading
            return mode;
        }
        case 0x8: return t.target;
        default: return 0;
    }
}

void Timers::write(uint32_t reg, uint32_t value, uint32_t bytes, uint64_t now) {
    sync(now);
    const uint32_t n = (reg - 0x100) >> 4;
    Timer& t = t_[n];
    switch (reg & 0xF) {
        case 0x0: t.count = ((t.count & ~bytes) | (value & bytes)) & 0xFFFF; break;
        case 0x4: {
            // A mode write resets the counter and sets bit 10. shortcut: psx-spx's 2 cycles
            // held at 0 after it aren't modelled, and it doesn't say whether bits 11-12 clear;
            // they're kept.
            const uint32_t mode = (t.mode & ~bytes) | (value & bytes);
            t.mode = (mode & 0x3FF) | kNoIrq | (t.mode & (kReachedTarget | kReachedFfff));
            t.count = 0;
            t.fired = false;
            t.waiting = n < 2 && (t.mode & kSyncEnable) && sync_mode(t.mode) == 3;
            const uint64_t ticks = source_ticks(n, now);
            if (ticks != kNever) t.ticks = ticks;  // its clock may have changed
            break;
        }
        case 0x8: t.target = ((t.target & ~bytes) | (value & bytes)) & 0xFFFF; break;
        default: break;
    }
}

}  // namespace anqa::ps1
