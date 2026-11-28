// The PS1 as a whole (#85, ADR 0011): the bus, the CPU and the devices on the I/O ports, run
// in slices of CPU cycles that end where something happens: a blanking edge (the start of a
// scanline, HBlank's start or end), a timer's IRQ or the CD-ROM's next event. The SPU is
// synced lazily (ADR 0017). Pure code, like
// its parts.
//
// shortcut: one cycle per instruction, the interpreter's (#84); wait states come later.
#pragma once

#include "cpu/interp.h"
#include "gpu/gpu.h"
#include "hw/cdrom.h"
#include "hw/dma.h"
#include "hw/irq.h"
#include "hw/memcard.h"
#include "hw/pad.h"
#include "hw/sio.h"
#include "hw/spu.h"
#include "hw/timers.h"
#include "mem/bus.h"
#include "recomp/dispatch.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace anqa::ps1 {

class System final : private IoDevices {
public:
    using LogFn = Bus::LogFn;

    // At reset: the CPU at the BIOS's first instruction, cycle 0, the top of a frame. `info`
    // gets progress lines (the GPU's first command), `log` everything else and, without
    // `info`, those too.
    explicit System(LogFn log = nullptr, void* user = nullptr, LogFn info = nullptr);
    System(const System&) = delete;
    System& operator=(const System&) = delete;

    bool load_bios(std::span<const uint8_t> image, std::string* err) { return bus_.load_bios(image, err); }

    // A recompiled module (#91), run from now on wherever it has code; false with *err set if
    // it can't be. `m` outlives this.
    bool use_module(const ps1_module* m, std::string* err);
    Recompiled* recompiled() { return code_.get(); }

    void run_frame();             // to the start of the next VBlank
    void run(uint64_t cycles);    // exactly `cycles` more

    uint64_t now() const { return cpu_.instructions(); }  // CPU cycles since reset
    uint64_t frames() const { return frames_; }            // VBlanks begun
    uint32_t line() const { return line_; }

    Bus& bus() { return bus_; }
    Interpreter& cpu() { return cpu_; }
    Irq& irq() { return irq_; }
    Gpu& gpu() { return gpu_; }
    Cdrom& cdrom() { return cdrom_; }
    Spu& spu() { return spu_; }

    // The disc in the drive from reset on (#87); nullptr or never called: none.
    void insert_disc(std::unique_ptr<Disc> disc) { cdrom_.insert(std::move(disc)); }
    Sio& sio() { return sio_; }
    Pad& pad() { return pad_; }            // on port 1
    MemoryCard& card() { return card_; }   // in slot 1; port 2 has nothing

private:
    bool io_read(uint32_t reg, uint32_t* v, uint32_t bytes) override;
    bool io_write(uint32_t reg, uint32_t v, uint32_t bytes) override;

    void run_until(uint64_t cycle);
    void video(bool edges);  // the blanking and scanline at now(); `edges` acts on its changes
    void update_interrupt() { cpu_.set_interrupt(irq_.pending()); }

    Bus bus_;
    Interpreter cpu_;
    Irq irq_;
    Timers timers_;
    Gpu gpu_;
    Cdrom cdrom_;
    Spu spu_;
    Dma dma_;
    Sio sio_;
    Pad pad_;
    MemoryCard card_;
    bool hblank_ = false, vblank_ = false;
    uint32_t line_ = 0;
    uint64_t frames_ = 0;
    uint64_t next_video_ = 0;  // the cycle of the next blanking edge or scanline start
    uint32_t dot_divider_ = 10;  // the GPU's, as the timers have it
    LogFn log_;
    void* user_;
    std::unique_ptr<Recompiled> code_;  // last: it lets go of the bus first
};

}  // namespace anqa::ps1
