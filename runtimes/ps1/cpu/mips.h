// MIPS R3000A decoder for the PS1 CPU (#82), with COP0 and GTE (COP2) instructions.
// Written from psx-spx (CPU Specifications, GTE) and the MIPS R3000 documentation.
//
// An instruction is picked by its opcode, funct, rs and rt fields. Anything the documents
// don't list, and any must-be-zero field that isn't zero, decodes as Op::Invalid: never
// guessed. The one place we follow the hardware's own rule is the GTE command word, whose
// bits 6-9, 11-12 and 20-24 psx-spx documents as ignored.
#pragma once

#include <cstdint>

namespace anqa::ps1 {

enum class Op : uint8_t {
    Invalid,
    // SPECIAL (opcode 00h), by funct
    Sll, Srl, Sra, Sllv, Srlv, Srav, Jr, Jalr, Syscall, Break, Mfhi, Mthi, Mflo, Mtlo,
    Mult, Multu, Div, Divu, Add, Addu, Sub, Subu, And, Or, Xor, Nor, Slt, Sltu,
    // REGIMM (opcode 01h), by rt
    Bltz, Bgez, Bltzal, Bgezal,
    // Primary opcodes
    J, Jal, Beq, Bne, Blez, Bgtz, Addi, Addiu, Slti, Sltiu, Andi, Ori, Xori, Lui,
    Lb, Lh, Lwl, Lw, Lbu, Lhu, Lwr, Sb, Sh, Swl, Sw, Swr,
    // COP0: the system control coprocessor
    Mfc0, Mtc0, Rfe,
    // COP2: the GTE. Bc2f always branches and Bc2t never does (psx-spx: its flag is false).
    Mfc2, Cfc2, Mtc2, Ctc2, Bc2f, Bc2t, Gte, Lwc2, Swc2,
    // Coprocessors the PS1 doesn't have. Decoded by opcode alone, so the interpreter can
    // raise whatever exception the hardware does (#84).
    Cop1, Cop3, Lwc0, Lwc1, Lwc3, Swc0, Swc1, Swc3,
    Count
};

// GTE commands by their real command number (bits 0-5), psx-spx "GTE Command Summary".
enum class GteCmd : uint8_t {
    None, Rtps, Nclip, Op, Dpcs, Intpl, Mvmva, Ncds, Cdp, Ncdt, Nccs, Cc, Ncs, Nct, Sqr,
    Dcpl, Dpct, Avsz3, Avsz4, Rtpt, Gpf, Gpl, Ncct
};

constexpr GteCmd gte_cmd(uint32_t number) {
    switch (number) {
        case 0x01: return GteCmd::Rtps;
        case 0x06: return GteCmd::Nclip;
        case 0x0C: return GteCmd::Op;
        case 0x10: return GteCmd::Dpcs;
        case 0x11: return GteCmd::Intpl;
        case 0x12: return GteCmd::Mvmva;
        case 0x13: return GteCmd::Ncds;
        case 0x14: return GteCmd::Cdp;
        case 0x16: return GteCmd::Ncdt;
        case 0x1B: return GteCmd::Nccs;
        case 0x1C: return GteCmd::Cc;
        case 0x1E: return GteCmd::Ncs;
        case 0x20: return GteCmd::Nct;
        case 0x28: return GteCmd::Sqr;
        case 0x29: return GteCmd::Dcpl;
        case 0x2A: return GteCmd::Dpct;
        case 0x2D: return GteCmd::Avsz3;
        case 0x2E: return GteCmd::Avsz4;
        case 0x30: return GteCmd::Rtpt;
        case 0x3D: return GteCmd::Gpf;
        case 0x3E: return GteCmd::Gpl;
        case 0x3F: return GteCmd::Ncct;
        default: return GteCmd::None;  // psx-spx: unknown what happens
    }
}

struct Insn {
    Op op = Op::Invalid;
    GteCmd gte = GteCmd::None;
    uint32_t word = 0;

    constexpr uint32_t rs() const { return word >> 21 & 31; }
    constexpr uint32_t rt() const { return word >> 16 & 31; }
    constexpr uint32_t rd() const { return word >> 11 & 31; }
    constexpr uint32_t sa() const { return word >> 6 & 31; }
    constexpr uint32_t funct() const { return word & 63; }
    constexpr uint32_t imm() const { return word & 0xFFFF; }
    constexpr int32_t simm() const { return static_cast<int16_t>(word & 0xFFFF); }
    constexpr uint32_t code() const { return word >> 6 & 0xFFFFF; }     // SYSCALL, BREAK
    constexpr uint32_t imm25() const { return word & 0x1FFFFFF; }       // COPn commands
    // Branch and jump targets for an instruction at `pc`.
    constexpr uint32_t branch_target(uint32_t pc) const { return pc + 4 + (static_cast<uint32_t>(simm()) << 2); }
    constexpr uint32_t jump_target(uint32_t pc) const { return ((pc + 4) & 0xF0000000) | (word & 0x3FFFFFF) << 2; }
    // GTE command fields (psx-spx "GTE Command Encoding").
    constexpr uint32_t sf() const { return word >> 19 & 1; }
    constexpr uint32_t mx() const { return word >> 17 & 3; }
    constexpr uint32_t v() const { return word >> 15 & 3; }
    constexpr uint32_t cv() const { return word >> 13 & 3; }
    constexpr uint32_t lm() const { return word >> 10 & 1; }
};

constexpr Insn decode(uint32_t w) {
    const uint32_t rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31;
    const uint32_t fn = w & 63, low11 = w & 0x7FF;
    auto is = [w](bool ok, Op op) { return Insn{ok ? op : Op::Invalid, GteCmd::None, w}; };
    switch (w >> 26) {
        case 0x00:
            switch (fn) {
                case 0x00: return is(rs == 0, Op::Sll);
                case 0x02: return is(rs == 0, Op::Srl);
                case 0x03: return is(rs == 0, Op::Sra);
                case 0x04: return is(sa == 0, Op::Sllv);
                case 0x06: return is(sa == 0, Op::Srlv);
                case 0x07: return is(sa == 0, Op::Srav);
                case 0x08: return is((rt | rd | sa) == 0, Op::Jr);
                case 0x09: return is((rt | sa) == 0 && rd != rs, Op::Jalr);  // R3000: rd == rs is undefined
                case 0x0C: return is(true, Op::Syscall);
                case 0x0D: return is(true, Op::Break);
                case 0x10: return is((rs | rt | sa) == 0, Op::Mfhi);
                case 0x11: return is((rt | rd | sa) == 0, Op::Mthi);
                case 0x12: return is((rs | rt | sa) == 0, Op::Mflo);
                case 0x13: return is((rt | rd | sa) == 0, Op::Mtlo);
                case 0x18: return is((rd | sa) == 0, Op::Mult);
                case 0x19: return is((rd | sa) == 0, Op::Multu);
                case 0x1A: return is((rd | sa) == 0, Op::Div);
                case 0x1B: return is((rd | sa) == 0, Op::Divu);
                case 0x20: return is(sa == 0, Op::Add);
                case 0x21: return is(sa == 0, Op::Addu);
                case 0x22: return is(sa == 0, Op::Sub);
                case 0x23: return is(sa == 0, Op::Subu);
                case 0x24: return is(sa == 0, Op::And);
                case 0x25: return is(sa == 0, Op::Or);
                case 0x26: return is(sa == 0, Op::Xor);
                case 0x27: return is(sa == 0, Op::Nor);
                case 0x2A: return is(sa == 0, Op::Slt);
                case 0x2B: return is(sa == 0, Op::Sltu);
                default: return is(false, Op::Invalid);
            }
        case 0x01:
            switch (rt) {
                case 0x00: return is(true, Op::Bltz);
                case 0x01: return is(true, Op::Bgez);
                case 0x10: return is(true, Op::Bltzal);
                case 0x11: return is(true, Op::Bgezal);
                default: return is(false, Op::Invalid);  // psx-spx lists no others
            }
        case 0x02: return is(true, Op::J);
        case 0x03: return is(true, Op::Jal);
        case 0x04: return is(true, Op::Beq);
        case 0x05: return is(true, Op::Bne);
        case 0x06: return is(rt == 0, Op::Blez);
        case 0x07: return is(rt == 0, Op::Bgtz);
        case 0x08: return is(true, Op::Addi);
        case 0x09: return is(true, Op::Addiu);
        case 0x0A: return is(true, Op::Slti);
        case 0x0B: return is(true, Op::Sltiu);
        case 0x0C: return is(true, Op::Andi);
        case 0x0D: return is(true, Op::Ori);
        case 0x0E: return is(true, Op::Xori);
        case 0x0F: return is(rs == 0, Op::Lui);
        case 0x10:  // COP0
            if (rs == 0x00) return is(low11 == 0, Op::Mfc0);
            if (rs == 0x04) return is(low11 == 0, Op::Mtc0);
            return is(w == 0x42000010, Op::Rfe);  // the only COP0 command psx-spx gives the PS1
        case 0x12:  // COP2, the GTE
            if (rs & 0x10) {  // bit 25: a command; bits 20-24, 11-12 and 6-9 are ignored
                const GteCmd cmd = gte_cmd(fn);
                return Insn{cmd == GteCmd::None ? Op::Invalid : Op::Gte, cmd, w};
            }
            switch (rs) {
                case 0x00: return is(low11 == 0, Op::Mfc2);
                case 0x02: return is(low11 == 0, Op::Cfc2);
                case 0x04: return is(low11 == 0, Op::Mtc2);
                case 0x06: return is(low11 == 0, Op::Ctc2);
                case 0x08: return is(rt <= 1, rt == 0 ? Op::Bc2f : Op::Bc2t);
                default: return is(false, Op::Invalid);
            }
        case 0x11: return is(true, Op::Cop1);
        case 0x13: return is(true, Op::Cop3);
        case 0x20: return is(true, Op::Lb);
        case 0x21: return is(true, Op::Lh);
        case 0x22: return is(true, Op::Lwl);
        case 0x23: return is(true, Op::Lw);
        case 0x24: return is(true, Op::Lbu);
        case 0x25: return is(true, Op::Lhu);
        case 0x26: return is(true, Op::Lwr);
        case 0x28: return is(true, Op::Sb);
        case 0x29: return is(true, Op::Sh);
        case 0x2A: return is(true, Op::Swl);
        case 0x2B: return is(true, Op::Sw);
        case 0x2E: return is(true, Op::Swr);
        case 0x30: return is(true, Op::Lwc0);
        case 0x31: return is(true, Op::Lwc1);
        case 0x32: return is(true, Op::Lwc2);
        case 0x33: return is(true, Op::Lwc3);
        case 0x38: return is(true, Op::Swc0);
        case 0x39: return is(true, Op::Swc1);
        case 0x3A: return is(true, Op::Swc2);
        case 0x3B: return is(true, Op::Swc3);
        default: return is(false, Op::Invalid);
    }
}

}  // namespace anqa::ps1
