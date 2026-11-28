#include "cpu/interp.h"

#include "gte/gte.h"

#include <climits>
#include <cstdio>

namespace anqa::ps1 {
namespace {

// note_once() bits.
constexpr uint32_t kNoteSameReg = 1, kNoteNoCop = 4, kNoteMtc0Reg = 8, kNoteMfc0Reg = 16;

constexpr uint32_t kCauseCe = 3u << 28;  // the coprocessor number of a CpU exception
constexpr uint32_t kCauseCode = 0x1Fu << 2;
constexpr uint32_t kKernelSpace = 0x80000000;  // user mode can't reach this or above
constexpr uint32_t kScratchpad = 0x1F800000;    // physical address

bool cop0_exists(uint32_t reg) {
    switch (reg) {
        case kBpc: case kBda: case kJumpDest: case kDcic: case kBadVaddr: case kBdam: case kBpcm:
        case kSr: case kCause: case kEpc: case kPrid: return true;
        default: return false;
    }
}

}  // namespace

Interpreter::Interpreter(Bus& bus, LogFn log, void* user) : bus_(bus), log_(log), user_(user) { reset(); }

void Interpreter::reset() {
    s_ = CpuState{};
    s_.pc = kResetVector;
    s_.next_pc = kResetVector + 4;
    // shortcut: psx-spx gives no other reset values; the BIOS sets SR itself before use.
    s_.cop0[kSr] = kSrBev;
    s_.cop0[kPrid] = 0x00000002;  // psx-spx: the PS1's CPU reads 2
    pending_reg_ = pending_value_ = written_ = 0;
    delay_ = false;
    exceptions_ = 0;
}

uint64_t Interpreter::run(uint64_t count) {
    stop_ = false;
    uint64_t i = 0;
    for (; i < count && !stop_; ++i) step();
    return i;
}

void Interpreter::step() {
    ++s_.cycles;
    pending_reg_ = s_.load_reg;
    pending_value_ = s_.load_value;
    s_.load_reg = 0;
    written_ = 0;
    delay_ = s_.delay_slot;
    s_.delay_slot = false;
    const uint32_t pc = s_.pc;
    const uint32_t sr = s_.cop0[kSr];
    uint32_t word = 0;
    const bool bad_address = (pc & 3) || ((sr & kSrKuc) && pc >= kKernelSpace);
    // psx-spx: the scratchpad holds data only, so fetching from it is a bus error.
    const bool in_scratchpad = (pc & 0x1FFFFFFF) - kScratchpad < kScratchpadBytes;
    if ((sr & kSrIec) && (sr & s_.cop0[kCause] & 0xFF00)) {
        // psx-spx: a GTE command at pc still runs when the interrupt is taken there, and EPC
        // points at it (handlers skip it). Only where a fetch would succeed.
        if (!bad_address && !in_scratchpad && usable(2) && bus_.read32(pc, &word)) {
            const Insn in = decode(word);
            if (in.op == Op::Gte) gte_command(s_.gte, in);
        }
        exception(Exc::Int, pc);
    } else if (bad_address) {
        s_.cop0[kBadVaddr] = pc;
        exception(Exc::AdEL, pc);
    } else if (in_scratchpad || !bus_.read32(pc, &word)) {
        // shortcut: no instruction cache; every fetch is a bus read.
        exception(Exc::Ibe, pc);
    } else {
        s_.pc = s_.next_pc;
        s_.next_pc += 4;
        execute(decode(word), pc);
    }
    // The previous instruction's load lands now, after this instruction read the old value.
    // shortcut: a pending load also lands when this instruction took an exception.
    if (pending_reg_) {
        if (pending_reg_ != written_) {
            s_.gpr[pending_reg_] = pending_value_;
        } else {
            // shortcut: psx-spx doesn't say which write wins; we keep this instruction's.
            note_once(kNoteSameReg, "the instruction after a load wrote the same register; kept its value", pc);
        }
    }
    s_.gpr[0] = 0;
}

void Interpreter::exception(Exc code, uint32_t pc) {
    ++exceptions_;
    uint32_t& cause = s_.cop0[kCause];
    cause = (cause & ~(kCauseBd | kCauseCode)) | static_cast<uint32_t>(code) << 2;
    if (delay_) {  // EPC points at the branch, so it runs again on return
        s_.cop0[kEpc] = pc - 4;
        cause |= kCauseBd;
    } else {
        s_.cop0[kEpc] = pc;
    }
    uint32_t& sr = s_.cop0[kSr];
    sr = (sr & ~0x3Fu) | (sr << 2 & 0x3Cu);  // push the mode: kernel, interrupts off
    s_.pc = sr & kSrBev ? kRomVector : kRamVector;
    s_.next_pc = s_.pc + 4;
    s_.delay_slot = false;
}

void Interpreter::set(uint32_t reg, uint32_t v) {
    s_.gpr[reg] = v;
    written_ = reg;
}

void Interpreter::load(uint32_t reg, uint32_t v) {
    s_.load_reg = reg;
    s_.load_value = v;
}

// lwl and lwr merge into the register's newest value, including a load still in flight.
uint32_t Interpreter::reg_for_merge(uint32_t reg) const {
    return pending_reg_ == reg ? pending_value_ : s_.gpr[reg];
}

void Interpreter::branch(bool taken, uint32_t target) {
    if (taken) s_.next_pc = target;
    s_.delay_slot = true;  // taken or not, the next instruction is the delay slot
}

bool Interpreter::usable(uint32_t cop) const {
    const uint32_t sr = s_.cop0[kSr];
    if (cop == 0 && !(sr & kSrKuc)) return true;  // COP0 is always usable in kernel mode
    return sr & (kSrCu0 << cop);
}

bool Interpreter::coprocessor(uint32_t cop, uint32_t pc) {
    if (usable(cop)) return true;
    s_.cop0[kCause] = (s_.cop0[kCause] & ~kCauseCe) | cop << 28;
    exception(Exc::CpU, pc);
    return false;
}

bool Interpreter::data_address(uint32_t addr, uint32_t size, bool write, uint32_t pc) {
    if (!(addr & (size - 1)) && !((s_.cop0[kSr] & kSrKuc) && addr >= kKernelSpace)) return true;
    s_.cop0[kBadVaddr] = addr;
    exception(write ? Exc::AdES : Exc::AdEL, pc);
    return false;
}

bool Interpreter::read(uint32_t addr, uint32_t size, uint32_t* v, uint32_t pc) {
    if (!data_address(addr, size, false, pc)) return false;
    bool ok;
    if (size == 1) {
        uint8_t b = 0;
        ok = bus_.read8(addr, &b);
        *v = b;
    } else if (size == 2) {
        uint16_t h = 0;
        ok = bus_.read16(addr, &h);
        *v = h;
    } else {
        ok = bus_.read32(addr, v);
    }
    if (!ok) exception(Exc::Dbe, pc);
    return ok;
}

bool Interpreter::write(uint32_t addr, uint32_t size, uint32_t v, uint32_t pc) {
    if (!data_address(addr, size, true, pc)) return false;
    // shortcut: no data or instruction cache. With the cache isolated (the BIOS clears its
    // cache that way) stores are dropped and loads still read memory.
    if (s_.cop0[kSr] & kSrIsc) return true;
    const bool ok = size == 1 ? bus_.write8(addr, static_cast<uint8_t>(v))
                  : size == 2 ? bus_.write16(addr, static_cast<uint16_t>(v))
                              : bus_.write32(addr, v);
    if (!ok) exception(Exc::Dbe, pc);
    return ok;
}

void Interpreter::mtc0(uint32_t reg, uint32_t v, uint32_t pc) {
    switch (reg) {
        case kSr: s_.cop0[kSr] = v; break;
        case kCause: s_.cop0[kCause] = (s_.cop0[kCause] & ~kCauseSoftware) | (v & kCauseSoftware); break;
        // shortcut: the breakpoint registers are kept but never fire; add them if a game uses them.
        case kBpc: case kBda: case kDcic: case kBdam: case kBpcm: s_.cop0[reg] = v; break;
        case kJumpDest: case kBadVaddr: case kEpc: case kPrid: break;  // read-only
        default: note_once(kNoteMtc0Reg, "mtc0 to a COP0 register the PS1 doesn't have, ignored", pc); break;
    }
}

void Interpreter::note_once(uint32_t what, const char* message, uint32_t pc) {
    if (noted_ & what) return;
    noted_ |= what;
    if (!log_) return;
    char line[160];
    std::snprintf(line, sizeof line, "cpu: %s (at 0x%08x; logged once)", message, pc);
    log_(user_, line);
}

void Interpreter::execute(const Insn& in, uint32_t pc) {
    const uint32_t rs = s_.gpr[in.rs()], rt = s_.gpr[in.rt()];
    const uint32_t rd = in.rd(), t = in.rt(), sa = in.sa();
    const uint32_t imm = in.imm(), simm = static_cast<uint32_t>(in.simm());
    const uint32_t addr = rs + simm;
    const uint32_t shift = (addr & 3) * 8;  // lwl, lwr, swl, swr
    uint32_t v = 0;
    int32_t r = 0;
    switch (in.op) {
        case Op::Sll: set(rd, rt << sa); break;
        case Op::Srl: set(rd, rt >> sa); break;
        case Op::Sra: set(rd, static_cast<uint32_t>(static_cast<int32_t>(rt) >> sa)); break;
        case Op::Sllv: set(rd, rt << (rs & 31)); break;
        case Op::Srlv: set(rd, rt >> (rs & 31)); break;
        case Op::Srav: set(rd, static_cast<uint32_t>(static_cast<int32_t>(rt) >> (rs & 31))); break;
        case Op::Jr: branch(true, rs); break;
        case Op::Jalr: set(rd, pc + 8); branch(true, rs); break;
        case Op::Syscall: exception(Exc::Syscall, pc); break;
        case Op::Break: exception(Exc::Bp, pc); break;
        case Op::Mfhi: set(rd, s_.hi); break;
        case Op::Mthi: s_.hi = rs; break;
        case Op::Mflo: set(rd, s_.lo); break;
        case Op::Mtlo: s_.lo = rs; break;
        case Op::Mult: {
            const uint64_t p = static_cast<uint64_t>(int64_t{static_cast<int32_t>(rs)} * static_cast<int32_t>(rt));
            s_.lo = static_cast<uint32_t>(p);
            s_.hi = static_cast<uint32_t>(p >> 32);
            break;
        }
        case Op::Multu: {
            const uint64_t p = uint64_t{rs} * rt;
            s_.lo = static_cast<uint32_t>(p);
            s_.hi = static_cast<uint32_t>(p >> 32);
            break;
        }
        case Op::Div: {  // psx-spx "Division by zero" for the two cases C++ leaves undefined
            const int32_t n = static_cast<int32_t>(rs), d = static_cast<int32_t>(rt);
            if (d == 0) {
                s_.hi = rs;
                s_.lo = n >= 0 ? 0xFFFFFFFF : 1;
            } else if (n == INT32_MIN && d == -1) {
                s_.hi = 0;
                s_.lo = 0x80000000;
            } else {
                s_.lo = static_cast<uint32_t>(n / d);
                s_.hi = static_cast<uint32_t>(n % d);
            }
            break;
        }
        case Op::Divu:
            s_.lo = rt ? rs / rt : 0xFFFFFFFF;
            s_.hi = rt ? rs % rt : rs;
            break;
        case Op::Add:  // overflow: an exception, and rd keeps its value
            if (__builtin_add_overflow(static_cast<int32_t>(rs), static_cast<int32_t>(rt), &r)) exception(Exc::Ov, pc);
            else set(rd, static_cast<uint32_t>(r));
            break;
        case Op::Addu: set(rd, rs + rt); break;
        case Op::Sub:
            if (__builtin_sub_overflow(static_cast<int32_t>(rs), static_cast<int32_t>(rt), &r)) exception(Exc::Ov, pc);
            else set(rd, static_cast<uint32_t>(r));
            break;
        case Op::Subu: set(rd, rs - rt); break;
        case Op::And: set(rd, rs & rt); break;
        case Op::Or: set(rd, rs | rt); break;
        case Op::Xor: set(rd, rs ^ rt); break;
        case Op::Nor: set(rd, ~(rs | rt)); break;
        case Op::Slt: set(rd, static_cast<int32_t>(rs) < static_cast<int32_t>(rt)); break;
        case Op::Sltu: set(rd, rs < rt); break;
        case Op::Bltz: branch(static_cast<int32_t>(rs) < 0, in.branch_target(pc)); break;
        case Op::Bgez: branch(static_cast<int32_t>(rs) >= 0, in.branch_target(pc)); break;
        // The link register is written whether or not the branch is taken.
        case Op::Bltzal: set(31, pc + 8); branch(static_cast<int32_t>(rs) < 0, in.branch_target(pc)); break;
        case Op::Bgezal: set(31, pc + 8); branch(static_cast<int32_t>(rs) >= 0, in.branch_target(pc)); break;
        case Op::J: branch(true, in.jump_target(pc)); break;
        case Op::Jal: set(31, pc + 8); branch(true, in.jump_target(pc)); break;
        case Op::Beq: branch(rs == rt, in.branch_target(pc)); break;
        case Op::Bne: branch(rs != rt, in.branch_target(pc)); break;
        case Op::Blez: branch(static_cast<int32_t>(rs) <= 0, in.branch_target(pc)); break;
        case Op::Bgtz: branch(static_cast<int32_t>(rs) > 0, in.branch_target(pc)); break;
        case Op::Addi:
            if (__builtin_add_overflow(static_cast<int32_t>(rs), in.simm(), &r)) exception(Exc::Ov, pc);
            else set(t, static_cast<uint32_t>(r));
            break;
        case Op::Addiu: set(t, rs + simm); break;
        case Op::Slti: set(t, static_cast<int32_t>(rs) < in.simm()); break;
        case Op::Sltiu: set(t, rs < simm); break;  // the immediate is sign-extended, then compared unsigned
        case Op::Andi: set(t, rs & imm); break;
        case Op::Ori: set(t, rs | imm); break;
        case Op::Xori: set(t, rs ^ imm); break;
        case Op::Lui: set(t, imm << 16); break;
        case Op::Lb: if (read(addr, 1, &v, pc)) load(t, static_cast<uint32_t>(static_cast<int8_t>(v))); break;
        case Op::Lh: if (read(addr, 2, &v, pc)) load(t, static_cast<uint32_t>(static_cast<int16_t>(v))); break;
        case Op::Lw: if (read(addr, 4, &v, pc)) load(t, v); break;
        case Op::Lbu: if (read(addr, 1, &v, pc)) load(t, v); break;
        case Op::Lhu: if (read(addr, 2, &v, pc)) load(t, v); break;
        // Little-endian unaligned pairs: lwl fills the register's high bytes, lwr its low bytes.
        // BadVaddr is the address as given, so check it before aligning (as swl and swr do).
        case Op::Lwl:
            if (data_address(addr, 1, false, pc) && read(addr & ~3u, 4, &v, pc))
                load(t, (reg_for_merge(t) & (0x00FFFFFFu >> shift)) | v << (24 - shift));
            break;
        case Op::Lwr:
            if (data_address(addr, 1, false, pc) && read(addr & ~3u, 4, &v, pc))
                load(t, (reg_for_merge(t) & ~(0xFFFFFFFFu >> shift)) | v >> shift);
            break;
        case Op::Sb: write(addr, 1, rt, pc); break;
        case Op::Sh: write(addr, 2, rt, pc); break;
        case Op::Sw: write(addr, 4, rt, pc); break;
        // Stores of part of a word: address errors as a store (AdES), merged into the old word.
        case Op::Swl:
        case Op::Swr: {
            const uint32_t word = addr & ~3u;
            if (!data_address(addr, 1, true, pc) || (s_.cop0[kSr] & kSrIsc)) break;  // any alignment
            // shortcut: a read-modify-write of the whole word, so a store to an I/O port reads the
            // port first; write with byte enables if a game ever does that.
            if (!bus_.read32(word, &v)) {
                exception(Exc::Dbe, pc);
                break;
            }
            v = in.op == Op::Swl ? (v & ~(0xFFFFFFFFu >> (24 - shift))) | rt >> (24 - shift)
                                 : (v & ~(0xFFFFFFFFu << shift)) | rt << shift;
            write(word, 4, v, pc);
            break;
        }
        case Op::Mfc0:
            if (!coprocessor(0, pc)) break;
            if (!cop0_exists(rd)) note_once(kNoteMfc0Reg, "mfc0 from a COP0 register the PS1 doesn't have, read as 0", pc);
            load(t, cop0_exists(rd) ? s_.cop0[rd] : 0);
            break;
        case Op::Mtc0: if (coprocessor(0, pc)) mtc0(rd, rt, pc); break;
        case Op::Rfe:  // pop the mode stack; the oldest mode stays
            if (coprocessor(0, pc)) s_.cop0[kSr] = (s_.cop0[kSr] & ~0xFu) | (s_.cop0[kSr] >> 2 & 0xFu);
            break;
        case Op::Mfc2: if (coprocessor(2, pc)) load(t, gte_read(s_.gte, rd)); break;
        case Op::Cfc2: if (coprocessor(2, pc)) load(t, gte_read(s_.gte, 32 + rd)); break;
        case Op::Mtc2: if (coprocessor(2, pc)) gte_write(s_.gte, rd, rt); break;
        case Op::Ctc2: if (coprocessor(2, pc)) gte_write(s_.gte, 32 + rd, rt); break;
        case Op::Bc2f: if (coprocessor(2, pc)) branch(true, in.branch_target(pc)); break;
        case Op::Bc2t: if (coprocessor(2, pc)) branch(false, in.branch_target(pc)); break;
        // shortcut: commands finish at once; the CPU never waits for one (psx-spx gives their cycles).
        case Op::Gte: if (coprocessor(2, pc)) gte_command(s_.gte, in); break;
        case Op::Lwc2: if (coprocessor(2, pc) && read(addr, 4, &v, pc)) gte_write(s_.gte, t, v); break;
        case Op::Swc2: if (coprocessor(2, pc)) write(addr, 4, gte_read(s_.gte, t), pc); break;
        // Coprocessors the PS1 doesn't have: unusable unless SR enables them.
        // shortcut: psx-spx doesn't say what an enabled one does; it raises RI and is logged.
        case Op::Cop1: case Op::Lwc1: case Op::Swc1:
        case Op::Cop3: case Op::Lwc3: case Op::Swc3:
        case Op::Lwc0: case Op::Swc0: {
            const uint32_t cop = in.op == Op::Lwc0 || in.op == Op::Swc0 ? 0
                               : in.op == Op::Cop3 || in.op == Op::Lwc3 || in.op == Op::Swc3 ? 3 : 1;
            if (!coprocessor(cop, pc)) break;
            note_once(kNoteNoCop, "an instruction for a coprocessor the PS1 doesn't have; reserved instruction", pc);
            exception(Exc::Ri, pc);
            break;
        }
        case Op::Invalid:
        case Op::Count: exception(Exc::Ri, pc); break;
    }
}

}  // namespace anqa::ps1
