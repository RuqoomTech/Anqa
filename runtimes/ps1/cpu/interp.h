// The PS1 CPU interpreter (#84, ADR 0011): our own MIPS R3000A, written from psx-spx (CPU
// Specifications, COP0) and the MIPS R3000 documentation. It runs the user's BIOS, any code a
// game pack lacks, and is the reference the recompiler's output is checked against.
//
// Branches and jumps take effect after the next instruction (the branch delay slot). A load,
// mfc0 or mfc2 writes its register after the next instruction (the load delay slot), which
// still sees the old value; lwl and lwr see a load in flight to their register, so the pair
// works back to back. Exceptions go to 80000080h, or BFC00180h while SR.BEV is set.
#pragma once

#include "cpu/mips.h"
#include "mem/bus.h"
#include "recomp/guest.h"

#include <cstdint>

namespace anqa::ps1 {

// COP0 registers (psx-spx "COP0 Register Summary").
enum Cop0Reg : uint32_t {
    kBpc = 3, kBda = 5, kJumpDest = 6, kDcic = 7, kBadVaddr = 8, kBdam = 9, kBpcm = 11,
    kSr = 12, kCause = 13, kEpc = 14, kPrid = 15,
};

// Status register (SR) bits.
constexpr uint32_t kSrIec = 1u << 0;   // interrupts enabled
constexpr uint32_t kSrKuc = 1u << 1;   // user mode
constexpr uint32_t kSrIsc = 1u << 16;  // cache isolated: stores don't reach memory
constexpr uint32_t kSrBev = 1u << 22;  // exception vector in the BIOS ROM
constexpr uint32_t kSrCu0 = 1u << 28;  // COPn usable is kSrCu0 << n
// Cause register bits.
constexpr uint32_t kCauseBd = 1u << 31;        // the exception was in a branch delay slot
constexpr uint32_t kCauseSoftware = 3u << 8;   // the two software interrupt bits, the only writable ones
constexpr uint32_t kCauseHardware = 1u << 10;  // the interrupt controller's line

// Exception codes in Cause bits 2-6.
enum class Exc : uint32_t {
    Int = 0x00, AdEL = 0x04, AdES = 0x05, Ibe = 0x06, Dbe = 0x07, Syscall = 0x08, Bp = 0x09,
    Ri = 0x0A, CpU = 0x0B, Ov = 0x0C,
};

constexpr uint32_t kResetVector = 0xBFC00000;
constexpr uint32_t kRamVector = 0x80000080, kRomVector = 0xBFC00180;

// The state recompiled code shares (#91): a C struct, guest.h.
using CpuState = ps1_cpu;

class Interpreter {
public:
    using LogFn = Bus::LogFn;

    explicit Interpreter(Bus& bus, LogFn log = nullptr, void* user = nullptr);

    // The state after reset: pc at the BIOS's first instruction, SR.BEV set.
    void reset();
    // Up to `count` instructions (an exception taken counts as one), fewer if stop() is called
    // meanwhile; returns how many ran.
    uint64_t run(uint64_t count);
    void step();
    void stop() { stop_ = true; }
    // The hardware interrupt line, Cause bit 10 (#85): the interrupt controller's output.
    void set_interrupt(bool on) { s_.cop0[kCause] = (s_.cop0[kCause] & ~kCauseHardware) | (on ? kCauseHardware : 0); }

    CpuState& state() { return s_; }
    uint64_t instructions() const { return s_.cycles; }
    uint64_t exceptions() const { return exceptions_; }
    bool stopped() const { return stop_; }
    void clear_stop() { stop_ = false; }

    // For recompiled code (#91): one load's or store's access, or an exception, of the
    // instruction at pc, as step() does it; `delay`: it's in a branch delay slot. false: the
    // exception was taken.
    bool guest_read(uint32_t addr, uint32_t size, uint32_t* v, uint32_t pc, bool delay) {
        delay_ = delay;
        return read(addr, size, v, pc);
    }
    bool guest_write(uint32_t addr, uint32_t size, uint32_t v, uint32_t pc, bool delay) {
        delay_ = delay;
        return write(addr, size, v, pc);
    }
    void guest_exception(Exc code, uint32_t pc, bool delay) {
        delay_ = delay;
        if (code == Exc::CpU) coprocessor(2, pc);  // the only coprocessor recompiled code uses
        else exception(code, pc);
    }

private:
    void execute(const Insn& in, uint32_t pc);
    void exception(Exc code, uint32_t pc);
    void set(uint32_t reg, uint32_t v);
    void load(uint32_t reg, uint32_t v);
    uint32_t reg_for_merge(uint32_t reg) const;
    void branch(bool taken, uint32_t target);
    bool usable(uint32_t cop) const;
    bool coprocessor(uint32_t cop, uint32_t pc);
    bool data_address(uint32_t addr, uint32_t size, bool write, uint32_t pc);
    bool read(uint32_t addr, uint32_t size, uint32_t* v, uint32_t pc);
    bool write(uint32_t addr, uint32_t size, uint32_t v, uint32_t pc);
    void mtc0(uint32_t reg, uint32_t v, uint32_t pc);
    void note_once(uint32_t what, const char* message, uint32_t pc);

    Bus& bus_;
    LogFn log_;
    void* user_;
    CpuState s_;
    uint32_t pending_reg_ = 0, pending_value_ = 0;  // the load landing after this instruction
    uint32_t written_ = 0;                          // the register this instruction wrote
    bool delay_ = false;                            // this instruction is in a branch delay slot
    bool stop_ = false;                             // run() returns before the next instruction
    uint64_t exceptions_ = 0;
    uint32_t noted_ = 0;                            // note_once bits
};

}  // namespace anqa::ps1
