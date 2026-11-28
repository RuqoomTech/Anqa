#include "system.h"

#include "hw/video.h"

#include <algorithm>

namespace anqa::ps1 {

System::System(LogFn log, void* user, LogFn info)
    : bus_(log, user), cpu_(bus_, log, user), timers_(irq_), gpu_(irq_, info ? info : log, user), cdrom_(irq_, log, user), spu_(irq_), dma_(bus_, irq_, log, user), sio_(irq_),
      log_(log), user_(user) {
    bus_.set_devices(this);
    dma_.connect(Dma::Gpu, &gpu_);
    dma_.connect(Dma::Cdrom, &cdrom_);
    dma_.connect(Dma::Spu, &spu_);
    cdrom_.connect(&spu_);
    sio_.connect(0, &pad_, &card_);
    video(false);
}

void System::video(bool edges) {
    const uint64_t v = video_cycles(now());
    const uint32_t x = static_cast<uint32_t>(v % kVideoPerLine);
    const uint32_t line = static_cast<uint32_t>(v / kVideoPerLine % kLines);
    const bool hblank = x >= kHblankStart || x < kHblankEnd;
    const bool vblank = line >= kVblankStart || line < kVblankEnd;
    timers_.sync(now());  // counted with the blanking of the slice that just ended
    timers_.blank(hblank, vblank);
    if (edges && vblank && !vblank_) {
        irq_.raise(IrqLine::Vblank);
        ++frames_;
    }
    hblank_ = hblank;
    vblank_ = vblank;
    line_ = line;
    gpu_.scan(line, frames_, vblank);
    const uint64_t line_start = v - x;
    next_video_ = cpu_cycle_at(x < kHblankEnd     ? line_start + kHblankEnd
                               : x < kHblankStart ? line_start + kHblankStart
                                                  : line_start + kVideoPerLine);
    update_interrupt();
}

void System::run_until(uint64_t cycle) {
    while (now() < cycle) {
        // The timers were synced at now() by video() or the write that stopped the last slice.
        const uint64_t stop =
            std::min({cycle, next_video_, timers_.next_event(now()), cdrom_.next_event(), sio_.next_event()});
        if (stop > now()) code_ ? code_->run(stop - now()) : cpu_.run(stop - now());
        spu_.sync(now());  // before the drive's audio for now arrives
        cdrom_.run(now());
        sio_.sync(now());
        video(true);
    }
}

bool System::use_module(const ps1_module* m, std::string* err) {
    if (!Recompiled::check(m, err)) return false;
    code_.reset();  // first: its destructor takes the code pages off the bus
    code_ = std::make_unique<Recompiled>(cpu_, bus_, m, log_, user_);
    return true;
}

void System::run(uint64_t cycles) { run_until(now() + cycles); }

void System::run_frame() {
    const uint64_t frame = frames_;
    while (frames_ == frame) run_until(next_video_);
}

bool System::io_read(uint32_t reg, uint32_t* v, uint32_t bytes) {
    if (Irq::claims(reg)) {
        *v = irq_.read(reg);
    } else if (Timers::claims(reg)) {
        *v = timers_.read(reg, now());
        update_interrupt();  // counting up to now may have raised an IRQ
    } else if (Dma::claims(reg)) {
        *v = dma_.read(reg);
    } else if (Spu::claims(reg)) {
        spu_.sync(now());
        *v = spu_.read(reg, bytes);
    } else if (Gpu::claims(reg)) {
        *v = gpu_.read(reg);
    } else if (Cdrom::claims(reg)) {
        *v = cdrom_.read(bytes);
    } else if (Sio::claims(reg)) {
        sio_.sync(now());
        *v = sio_.read(reg, now());
        update_interrupt();
    } else {
        return false;
    }
    return true;
}

bool System::io_write(uint32_t reg, uint32_t v, uint32_t bytes) {
    if (Irq::claims(reg)) {
        irq_.write(reg, v, bytes);
    } else if (Timers::claims(reg)) {
        timers_.write(reg, v, bytes, now());
        cpu_.stop();  // the timer's next IRQ may have moved: end the slice and look again
    } else if (Dma::claims(reg)) {
        spu_.sync(now());  // a transfer to or from sound RAM happens now
        dma_.write(reg, v, bytes);
    } else if (Spu::claims(reg)) {
        spu_.sync(now());
        spu_.write(reg, v, bytes);
    } else if (Gpu::claims(reg)) {
        gpu_.write(reg, v);
        if (gpu_.dot_divider() != dot_divider_) {  // GP1(08h) changed the width: timer 0's dot clock
            dot_divider_ = gpu_.dot_divider();
            timers_.set_dot_divider(dot_divider_, now());
            cpu_.stop();
        }
    } else if (Cdrom::claims(reg)) {
        cdrom_.write(v, bytes, now());
        cpu_.stop();  // a command or an acknowledge moves the drive's next event
    } else if (Sio::claims(reg)) {
        sio_.sync(now());
        sio_.write(reg, v, bytes, now());
        cpu_.stop();  // a byte or /ACK may be due sooner: end the slice and look again
    } else {
        return false;
    }
    update_interrupt();
    return true;
}

}  // namespace anqa::ps1
