// The PS1 CPU interpreter (#84).
//
//   ps1_cpu_test                          delay slots, exceptions and COP0, one case each, from
//                                         raw instruction words: these are the cases lint.py
//                                         keeps out of the test programs
//   ps1_cpu_test <prog.exe> <prog.src>... also runs each test program (tools/ps1_testprogs)
//                                         and checks the words it leaves at 0x801F0000 against
//                                         the "expect <slot> <value>" lines of its source
//
// Expected values are worked out by hand from psx-spx and the MIPS R3000 documentation.
#include "check.h"
#include "cpu/interp.h"

#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace anqa::ps1;

namespace {

std::vector<std::string> lines;
void capture(void*, const char* message) { lines.emplace_back(message); }

// Instruction words (MIPS R3000 encodings).
constexpr uint32_t R(uint32_t fn, uint32_t rs, uint32_t rt, uint32_t rd, uint32_t sa = 0) {
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn;
}
constexpr uint32_t I(uint32_t op, uint32_t rs, uint32_t rt, uint32_t imm) { return op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF); }
constexpr uint32_t nop = 0;
constexpr uint32_t syscall = 0x0C;
constexpr uint32_t rfe = 0x42000010;
constexpr uint32_t addu(uint32_t rd, uint32_t rs, uint32_t rt) { return R(0x21, rs, rt, rd); }
constexpr uint32_t add(uint32_t rd, uint32_t rs, uint32_t rt) { return R(0x20, rs, rt, rd); }
constexpr uint32_t jr(uint32_t rs) { return R(0x08, rs, 0, 0); }
constexpr uint32_t addiu(uint32_t rt, uint32_t rs, uint32_t imm) { return I(0x09, rs, rt, imm); }
constexpr uint32_t beq(uint32_t rs, uint32_t rt, uint32_t words) { return I(0x04, rs, rt, words); }
constexpr uint32_t j(uint32_t target) { return 0x02u << 26 | (target >> 2 & 0x3FFFFFF); }
constexpr uint32_t lw(uint32_t rt, uint32_t off, uint32_t base) { return I(0x23, base, rt, off); }
constexpr uint32_t lh(uint32_t rt, uint32_t off, uint32_t base) { return I(0x21, base, rt, off); }
constexpr uint32_t lwl(uint32_t rt, uint32_t off, uint32_t base) { return I(0x22, base, rt, off); }
constexpr uint32_t lwr(uint32_t rt, uint32_t off, uint32_t base) { return I(0x26, base, rt, off); }
constexpr uint32_t sw(uint32_t rt, uint32_t off, uint32_t base) { return I(0x2B, base, rt, off); }
constexpr uint32_t swl(uint32_t rt, uint32_t off, uint32_t base) { return I(0x2A, base, rt, off); }
constexpr uint32_t swr(uint32_t rt, uint32_t off, uint32_t base) { return I(0x2E, base, rt, off); }
constexpr uint32_t mfc0(uint32_t rt, uint32_t rd) { return 0x40000000 | rt << 16 | rd << 11; }
constexpr uint32_t mtc0(uint32_t rt, uint32_t rd) { return 0x40800000 | rt << 16 | rd << 11; }
constexpr uint32_t mtc2(uint32_t rt, uint32_t rd) { return 0x48800000 | rt << 16 | rd << 11; }
constexpr uint32_t cop1 = 0x44000000;

static_assert(decode(rfe).op == Op::Rfe && decode(mtc2(1, 2)).op == Op::Mtc2 && decode(cop1).op == Op::Cop1);

constexpr uint32_t kCode = 0x80001000;   // where the cases run (KSEG0 RAM)
constexpr uint32_t kData = 0x80002000;

// A CPU and bus with `code` at `pc`, in kernel mode with exceptions to 80000080h unless
// `sr` says otherwise.
struct Machine {
    Bus bus{capture, nullptr};
    Interpreter cpu{bus, capture, nullptr};
    CpuState& s = cpu.state();

    explicit Machine(std::initializer_list<uint32_t> code, uint32_t sr = 0, uint32_t pc = kCode) {
        lines.clear();
        put(pc, code);
        s.pc = pc;
        s.next_pc = pc + 4;
        s.cop0[kSr] = sr;
    }
    void put(uint32_t addr, std::initializer_list<uint32_t> words) {
        for (uint32_t w : words) {
            CHECK(bus.write32(addr, w));
            addr += 4;
        }
    }
    uint32_t word(uint32_t addr) {
        uint32_t v = 0;
        CHECK(bus.read32(addr, &v));
        return v;
    }
    uint32_t code() const { return s.cop0[kCause] >> 2 & 0x1F; }
    bool in_delay_slot() const { return s.cop0[kCause] & kCauseBd; }
};

constexpr uint32_t code(Exc e) { return static_cast<uint32_t>(e); }

void check_reset() {
    Bus bus;
    Interpreter cpu(bus);
    CHECK_EQ(cpu.state().pc, 0xBFC00000u);
    CHECK_EQ(cpu.state().cop0[kSr], kSrBev);
    CHECK_EQ(cpu.state().cop0[kPrid], 2u);
}

// A load's value isn't there for the next instruction, only the one after.
void check_load_delay() {
    Machine m({lw(1, 0, 2), addu(3, 1, 0), addu(4, 1, 0)});
    m.put(kData, {0x1234});
    m.s.gpr[1] = 5;
    m.s.gpr[2] = kData;
    m.cpu.run(3);
    CHECK_EQ(m.s.gpr[3], 5u);
    CHECK_EQ(m.s.gpr[4], 0x1234u);
    CHECK_EQ(m.s.gpr[1], 0x1234u);
}

// psx-spx doesn't say which write wins; we keep the delay slot's and log it once.
void check_load_delay_same_register() {
    Machine m({lw(1, 0, 2), addiu(1, 0, 7), nop});
    m.put(kData, {0x1234});
    m.s.gpr[2] = kData;
    m.cpu.run(3);
    CHECK_EQ(m.s.gpr[1], 7u);
    CHECK_EQ(lines.size(), 1u);
    CHECK_EQ(lines.empty() ? "" : lines[0],
             std::string("cpu: the instruction after a load wrote the same register; kept its value (at 0x80001004; logged once)"));
}

// lwr then lwl on the same register, back to back: an unaligned word.
void check_lwl_lwr_pair() {
    Machine m({lwr(1, 1, 2), lwl(1, 4, 2), nop});
    m.put(kData, {0x44332211, 0x88776655});
    m.s.gpr[1] = 0xAABBCCDD;
    m.s.gpr[2] = kData;
    m.cpu.run(3);
    CHECK_EQ(m.s.gpr[1], 0x55443322u);
}

void check_mfc0_delay() {
    Machine m({mfc0(1, kEpc), addu(2, 1, 0), addu(3, 1, 0)});
    m.s.cop0[kEpc] = 0xABCD;
    m.s.gpr[1] = 9;
    m.cpu.run(3);
    CHECK_EQ(m.s.gpr[2], 9u);
    CHECK_EQ(m.s.gpr[3], 0xABCDu);
}

// The load in flight still lands when the next instruction raises an exception.
void check_load_lands_on_exception() {
    Machine m({lw(1, 0, 2), syscall});
    m.put(kData, {0x1234});
    m.s.gpr[2] = kData;
    m.cpu.run(2);
    CHECK_EQ(m.code(), code(Exc::Syscall));
    CHECK_EQ(m.s.gpr[1], 0x1234u);
}

void check_branch_delay_slot() {
    // beq to +2 words: the delay slot runs, the next instruction is skipped.
    Machine m({beq(0, 0, 2), addiu(1, 0, 1), addiu(2, 0, 1), addiu(3, 0, 1)});
    m.cpu.run(3);
    CHECK_EQ(m.s.gpr[1], 1u);
    CHECK_EQ(m.s.gpr[2], 0u);
    CHECK_EQ(m.s.gpr[3], 1u);
    CHECK_EQ(m.s.pc, kCode + 16);
}

// An exception in a delay slot: EPC is the branch, and Cause.BD is set.
void check_exception_in_delay_slot() {
    Machine m({j(kCode + 0x100), syscall});
    m.cpu.run(2);
    CHECK_EQ(m.s.pc, kRamVector);
    CHECK_EQ(m.code(), code(Exc::Syscall));
    CHECK_EQ(m.s.cop0[kEpc], kCode);
    CHECK(m.in_delay_slot());
    // and not in one: EPC is the instruction itself, BD clear
    Machine n({nop, syscall});
    n.cpu.run(2);
    CHECK_EQ(n.s.cop0[kEpc], kCode + 4);
    CHECK(!n.in_delay_slot());
}

// The mode stack: an exception pushes (kernel, interrupts off), rfe pops.
void check_mode_stack_and_rfe() {
    // current: user, interrupts on (0b11); previous: user, interrupts off (0b10)
    Machine m({syscall}, 0x08 | kSrKuc | kSrIec, 0x00001000);  // user mode runs in KUSEG
    m.put(kRamVector, {rfe});
    m.cpu.run(1);
    CHECK_EQ(m.s.cop0[kSr] & 0x3F, 0x2Cu);  // old 0b10, previous 0b11, current kernel 0b00
    m.cpu.run(1);  // rfe
    CHECK_EQ(m.s.cop0[kSr] & 0x3F, 0x2Bu);  // the old mode stays and is copied down
}

void check_vectors() {
    Machine m({syscall}, kSrBev);
    m.cpu.run(1);
    CHECK_EQ(m.s.pc, kRomVector);
    Machine n({syscall});
    n.cpu.run(1);
    CHECK_EQ(n.s.pc, kRamVector);
}

// add, addi and sub overflow: an exception, and the target keeps its value.
void check_overflow() {
    Machine m({add(2, 1, 1)});
    m.s.gpr[1] = 0x7FFFFFFF;
    m.s.gpr[2] = 0x55;
    m.cpu.run(1);
    CHECK_EQ(m.code(), code(Exc::Ov));
    CHECK_EQ(m.s.gpr[2], 0x55u);
    Machine n({I(0x08, 1, 2, 0xFFFF)});  // addi $2, $1, -1
    n.s.gpr[1] = 0x80000000;
    n.s.gpr[2] = 0x55;
    n.cpu.run(1);
    CHECK_EQ(n.code(), code(Exc::Ov));
    CHECK_EQ(n.s.gpr[2], 0x55u);
    Machine o({R(0x22, 1, 3, 2)});  // sub $2, $1, $3
    o.s.gpr[1] = 0x80000000;
    o.s.gpr[3] = 1;
    o.cpu.run(1);
    CHECK_EQ(o.code(), code(Exc::Ov));
}

// A jump to a misaligned address: the fetch there raises AdEL with EPC and BadVaddr at it.
void check_misaligned_jump() {
    Machine m({jr(1), nop});
    m.s.gpr[1] = kCode + 0x102;
    m.cpu.run(3);
    CHECK_EQ(m.code(), code(Exc::AdEL));
    CHECK_EQ(m.s.cop0[kEpc], kCode + 0x102);
    CHECK_EQ(m.s.cop0[kBadVaddr], kCode + 0x102);
    CHECK(!m.in_delay_slot());
}

void check_misaligned_data() {
    Machine m({lw(1, 1, 2)});
    m.s.gpr[2] = kData;
    m.s.gpr[1] = 3;
    m.cpu.run(2);  // the load would land here if it had happened
    CHECK_EQ(m.code(), code(Exc::AdEL));
    CHECK_EQ(m.s.cop0[kBadVaddr], kData + 1);
    CHECK_EQ(m.s.gpr[1], 3u);
    Machine n({sw(1, 2, 2)});
    n.s.gpr[2] = kData;
    n.cpu.run(1);
    CHECK_EQ(n.code(), code(Exc::AdES));
    CHECK_EQ(n.s.cop0[kBadVaddr], kData + 2);
    Machine o({lh(1, 3, 2)});
    o.s.gpr[2] = kData;
    o.cpu.run(1);
    CHECK_EQ(o.code(), code(Exc::AdEL));
}

void check_bus_errors() {
    Machine m({jr(1), nop});
    m.s.gpr[1] = 0xBF900000;  // no memory there
    m.cpu.run(3);
    CHECK_EQ(m.code(), code(Exc::Ibe));
    CHECK_EQ(m.s.cop0[kEpc], 0xBF900000u);
    Machine n({lw(1, 0, 2)});
    n.s.gpr[2] = 0xBF900000;
    n.cpu.run(1);
    CHECK_EQ(n.code(), code(Exc::Dbe));
    CHECK_EQ(n.s.cop0[kEpc], kCode);
    Machine o({swl(1, 1, 2)});  // a partial store's bus error
    o.s.gpr[2] = 0xBF900000;
    o.cpu.run(1);
    CHECK_EQ(o.code(), code(Exc::Dbe));
    // psx-spx: the scratchpad holds data only; fetching from it (KUSEG or KSEG0) is a bus error.
    for (uint32_t target : {0x1F800000u, 0x9F800100u}) {
        Machine p({jr(1), nop});
        p.s.gpr[1] = target;
        p.cpu.run(3);
        CHECK_EQ(p.code(), code(Exc::Ibe));
        CHECK_EQ(p.s.cop0[kEpc], target);
    }
}

void check_reserved_instruction() {
    Machine m({0xFC000000});  // opcode 3Fh: not an R3000A instruction
    m.cpu.run(1);
    CHECK_EQ(m.code(), code(Exc::Ri));
}

// COP2 (the GTE) needs SR.CU2; a coprocessor the PS1 lacks is unusable, or RI once enabled.
void check_coprocessor_unusable() {
    Machine m({mtc2(1, 3)});
    m.s.gpr[1] = 0x99;
    m.cpu.run(1);
    CHECK_EQ(m.code(), code(Exc::CpU));
    CHECK_EQ(m.s.cop0[kCause] >> 28 & 3, 2u);
    Machine n({mtc2(1, 3)}, kSrCu0 << 2);
    n.s.gpr[1] = 0x99;
    n.cpu.run(1);
    CHECK_EQ(n.s.gte[3], 0x99u);
    CHECK_EQ(n.s.pc, kCode + 4);
    Machine o({cop1});
    o.cpu.run(1);
    CHECK_EQ(o.code(), code(Exc::CpU));
    CHECK_EQ(o.s.cop0[kCause] >> 28 & 3, 1u);
    Machine p({cop1}, kSrCu0 << 1);
    p.cpu.run(1);
    CHECK_EQ(p.code(), code(Exc::Ri));
}

// User mode: no kernel addresses, and COP0 needs SR.CU0.
void check_user_mode() {
    Machine m({lw(1, 0, 2)}, kSrKuc, 0x00001000);
    m.s.gpr[2] = kData;
    m.cpu.run(1);
    CHECK_EQ(m.code(), code(Exc::AdEL));
    CHECK_EQ(m.s.cop0[kBadVaddr], kData);
    Machine n({mfc0(1, kSr)}, kSrKuc, 0x00001000);
    n.cpu.run(1);
    CHECK_EQ(n.code(), code(Exc::CpU));
    CHECK_EQ(n.s.cop0[kCause] >> 28 & 3, 0u);
    Machine o({nop}, kSrKuc);  // fetching from KSEG0
    o.cpu.run(1);
    CHECK_EQ(o.code(), code(Exc::AdEL));
    CHECK_EQ(o.s.cop0[kBadVaddr], kCode);
    // Partial loads and stores: the fault of a load or a store, BadVaddr the address as given.
    struct Partial { uint32_t insn; Exc exc; uint32_t offset; };
    for (const Partial& c : {Partial{swl(1, 1, 2), Exc::AdES, 1}, Partial{swr(1, 2, 2), Exc::AdES, 2},
                             Partial{lwl(1, 3, 2), Exc::AdEL, 3}, Partial{lwr(1, 1, 2), Exc::AdEL, 1}}) {
        Machine p({c.insn}, kSrKuc, 0x00001000);
        p.s.gpr[2] = kData;
        p.cpu.run(1);
        CHECK_EQ(p.code(), code(c.exc));
        CHECK_EQ(p.s.cop0[kBadVaddr], kData + c.offset);
    }
}

// With the cache isolated, stores don't reach memory.
void check_isolated_cache() {
    Machine m({sw(1, 0, 2), swl(1, 1, 2), swr(1, 2, 2), nop}, kSrIsc);
    m.put(kData, {0x1111});
    m.s.gpr[1] = 0x2222;
    m.s.gpr[2] = kData;
    m.cpu.run(4);
    CHECK_EQ(m.word(kData), 0x1111u);
    CHECK_EQ(m.cpu.exceptions(), 0u);
}

// COP0 registers the PS1 lacks: writes and reads are ignored, each logged once on its own.
void check_missing_cop0_registers() {
    Machine m({mtc0(1, 0), mfc0(2, 10), mtc0(1, 1), nop});
    m.s.gpr[1] = 0x1234;
    m.s.gpr[2] = 5;
    m.cpu.run(4);
    CHECK_EQ(m.s.gpr[2], 0u);
    CHECK_EQ(lines.size(), 2u);
    CHECK_EQ(lines.size() < 2 ? "" : lines[1],
             std::string("cpu: mfc0 from a COP0 register the PS1 doesn't have, read as 0 (at 0x80001004; logged once)"));
}

// A software interrupt: only Cause bits 8-9 are writable, and the interrupt is taken before
// the next instruction once SR enables it.
void check_software_interrupt() {
    Machine m({mtc0(1, kCause), nop}, kSrIec | 1u << 8);
    m.s.gpr[1] = 0xFFFFFFFF;
    m.cpu.run(2);
    CHECK_EQ(m.s.cop0[kCause] & 0xFF00, 0x300u);
    CHECK_EQ(m.code(), code(Exc::Int));
    CHECK_EQ(m.s.cop0[kEpc], kCode + 4);
    CHECK_EQ(m.s.pc, kRamVector);
    Machine n({mtc0(1, kCause), nop, nop});  // interrupts off: nothing taken
    n.s.gpr[1] = 0x100;
    n.cpu.run(3);
    CHECK_EQ(n.cpu.exceptions(), 0u);
}

void check_r0() {
    Machine m({addiu(0, 0, 5), lw(0, 0, 2), nop});
    m.put(kData, {0x1234});
    m.s.gpr[2] = kData;
    m.cpu.run(3);
    CHECK_EQ(m.s.gpr[0], 0u);
}

// --- Test programs ---

constexpr uint32_t kResults = 0x801F0000, kSlots = 64;  // __results in ps1.ld
constexpr uint32_t kHalt = 0x1000FFFF;                  // crt0's last loop: b . (beq $0, $0, -1)
constexpr uint64_t kMaxSteps = 1000000;

uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
    return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
}

void run_program(const char* exe_path, const char* src_path) {
    std::ifstream exe_file(exe_path, std::ios::binary), src(src_path);
    CHECK(exe_file && src);
    if (!exe_file || !src) return;
    const std::vector<uint8_t> exe{std::istreambuf_iterator<char>(exe_file), {}};
    CHECK(exe.size() > 0x800);
    if (exe.size() <= 0x800) return;
    const uint32_t pc = le32(exe, 0x10), load = le32(exe, 0x18);

    Machine m({}, 0, pc);
    for (size_t i = 0x800; i < exe.size(); ++i) CHECK(m.bus.write8(load + static_cast<uint32_t>(i - 0x800), exe[i]));
    uint64_t steps = 0;
    for (uint32_t w = 0; steps < kMaxSteps; ++steps) {
        if (m.bus.read32(m.s.pc, &w) && w == kHalt) break;
        m.cpu.step();
    }
    if (steps == kMaxSteps) std::fprintf(stderr, "%s: didn't reach crt0's end in %llu steps (pc 0x%08x)\n", exe_path,
                                         static_cast<unsigned long long>(kMaxSteps), m.s.pc);
    CHECK(steps < kMaxSteps);

    std::map<uint32_t, uint32_t> want;  // slot -> value
    for (std::string line; std::getline(src, line);) {
        size_t at = line.find("# expect ");
        if (at == std::string::npos) at = line.find("// expect ");
        if (at == std::string::npos) continue;
        unsigned slot = 0, value = 0;
        const bool parsed = std::sscanf(line.c_str() + line.find("expect ", at), "expect %u %x", &slot, &value) == 2;
        CHECK(parsed && slot < kSlots && !want.count(slot));
        if (parsed && slot < kSlots) want[slot] = value;
    }
    CHECK(!want.empty());
    for (uint32_t slot = 0; slot < kSlots; ++slot) {
        const uint32_t got = m.word(kResults + 4 * slot);
        const auto it = want.find(slot);
        const uint32_t expected = it == want.end() ? 0 : it->second;  // unlisted slots stay 0
        if (got != expected) std::fprintf(stderr, "%s: slot %u is 0x%08x, want 0x%08x\n", src_path, slot, got, expected);
        CHECK_EQ(got, expected);
    }
    for (const std::string& l : lines) {  // bus notes are expected (bus errors are tested); CPU notes aren't
        if (l.rfind("cpu:", 0) == 0) std::fprintf(stderr, "%s: %s\n", exe_path, l.c_str());
        CHECK(l.rfind("cpu:", 0) != 0);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc % 2 != 1) {
        std::fprintf(stderr, "usage: ps1_cpu_test [<program.exe> <program source>]...\n");
        return 2;
    }
    check_reset();
    check_load_delay();
    check_load_delay_same_register();
    check_lwl_lwr_pair();
    check_mfc0_delay();
    check_load_lands_on_exception();
    check_branch_delay_slot();
    check_exception_in_delay_slot();
    check_mode_stack_and_rfe();
    check_vectors();
    check_overflow();
    check_misaligned_jump();
    check_misaligned_data();
    check_bus_errors();
    check_reserved_instruction();
    check_coprocessor_unusable();
    check_user_mode();
    check_isolated_cache();
    check_missing_cop0_registers();
    check_software_interrupt();
    check_r0();
    for (int i = 1; i + 1 < argc; i += 2) run_program(argv[i], argv[i + 1]);
    return check_result();
}
