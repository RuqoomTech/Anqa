#include "cpu/disasm.h"

#include <cstdarg>
#include <cstdio>

namespace anqa::ps1 {
namespace {

const char* const kRegs[32] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2",
                               "t3", "t4", "t5", "t6", "t7", "s0", "s1", "s2", "s3", "s4", "s5",
                               "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};

const char* const kOps[] = {
    "invalid", "sll", "srl", "sra", "sllv", "srlv", "srav", "jr", "jalr", "syscall", "break",
    "mfhi", "mthi", "mflo", "mtlo", "mult", "multu", "div", "divu", "add", "addu", "sub",
    "subu", "and", "or", "xor", "nor", "slt", "sltu", "bltz", "bgez", "bltzal", "bgezal",
    "j", "jal", "beq", "bne", "blez", "bgtz", "addi", "addiu", "slti", "sltiu", "andi", "ori",
    "xori", "lui", "lb", "lh", "lwl", "lw", "lbu", "lhu", "lwr", "sb", "sh", "swl", "sw",
    "swr", "mfc0", "mtc0", "rfe", "mfc2", "cfc2", "mtc2", "ctc2", "bc2f", "bc2t", "gte",
    "lwc2", "swc2", "cop1", "cop3", "lwc0", "lwc1", "lwc3", "swc0", "swc1", "swc3"};
static_assert(sizeof kOps / sizeof kOps[0] == static_cast<size_t>(Op::Count));

const char* const kGte[] = {"?", "rtps", "nclip", "op", "dpcs", "intpl", "mvmva", "ncds",
                            "cdp", "ncdt", "nccs", "cc", "ncs", "nct", "sqr", "dcpl", "dpct",
                            "avsz3", "avsz4", "rtpt", "gpf", "gpl", "ncct"};
static_assert(sizeof kGte / sizeof kGte[0] == static_cast<size_t>(GteCmd::Ncct) + 1);

// psx-spx "GTE Command Encoding": MVMVA's matrix, vector and translation fields.
const char* const kMx[4] = {"rt", "llm", "lcm", "3"};
const char* const kV[4] = {"v0", "v1", "v2", "ir"};
const char* const kCv[4] = {"tr", "bk", "fc", "none"};

std::string format(const char* fmt, ...) {
    char buf[96];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    return buf;
}

// -0x18, 0x0, 0x7fff
std::string signed_hex(int32_t v) {
    return v < 0 ? format("-0x%x", static_cast<unsigned>(-v)) : format("0x%x", static_cast<unsigned>(v));
}

}  // namespace

const char* op_name(Op op) { return kOps[static_cast<size_t>(op)]; }

std::string disasm(uint32_t word, uint32_t pc) {
    if (word == 0) return "nop";
    const Insn i = decode(word);
    const char* n = op_name(i.op);
    const char* rs = kRegs[i.rs()];
    const char* rt = kRegs[i.rt()];
    const char* rd = kRegs[i.rd()];
    switch (i.op) {
        case Op::Invalid:
            return format(".word 0x%08x # unknown", word);
        case Op::Sll: case Op::Srl: case Op::Sra:
            return format("%s $%s, $%s, %u", n, rd, rt, i.sa());
        case Op::Sllv: case Op::Srlv: case Op::Srav:
            return format("%s $%s, $%s, $%s", n, rd, rt, rs);
        case Op::Jr: case Op::Mthi: case Op::Mtlo:
            return format("%s $%s", n, rs);
        case Op::Jalr:
            return i.rd() == 31 ? format("jalr $%s", rs) : format("jalr $%s, $%s", rd, rs);
        case Op::Syscall: case Op::Break:
            return i.code() ? format("%s 0x%x", n, i.code()) : n;
        case Op::Mfhi: case Op::Mflo:
            return format("%s $%s", n, rd);
        case Op::Mult: case Op::Multu: case Op::Div: case Op::Divu:
            return format("%s $%s, $%s", n, rs, rt);
        case Op::Add: case Op::Addu: case Op::Sub: case Op::Subu: case Op::And: case Op::Or:
        case Op::Xor: case Op::Nor: case Op::Slt: case Op::Sltu:
            return format("%s $%s, $%s, $%s", n, rd, rs, rt);
        case Op::Bltz: case Op::Bgez: case Op::Bltzal: case Op::Bgezal: case Op::Blez: case Op::Bgtz:
            return format("%s $%s, 0x%08x", n, rs, i.branch_target(pc));
        case Op::Beq: case Op::Bne:
            return format("%s $%s, $%s, 0x%08x", n, rs, rt, i.branch_target(pc));
        case Op::Bc2f: case Op::Bc2t:
            return format("%s 0x%08x", n, i.branch_target(pc));
        case Op::J: case Op::Jal:
            return format("%s 0x%08x", n, i.jump_target(pc));
        case Op::Addi: case Op::Addiu: case Op::Slti: case Op::Sltiu:  // sign-extended
            return format("%s $%s, $%s, %s", n, rt, rs, signed_hex(i.simm()).c_str());
        case Op::Andi: case Op::Ori: case Op::Xori:  // zero-extended
            return format("%s $%s, $%s, 0x%x", n, rt, rs, i.imm());
        case Op::Lui:
            return format("lui $%s, 0x%x", rt, i.imm());
        case Op::Lb: case Op::Lh: case Op::Lwl: case Op::Lw: case Op::Lbu: case Op::Lhu: case Op::Lwr:
        case Op::Sb: case Op::Sh: case Op::Swl: case Op::Sw: case Op::Swr:
            return format("%s $%s, %s($%s)", n, rt, signed_hex(i.simm()).c_str(), rs);
        case Op::Lwc0: case Op::Lwc1: case Op::Lwc2: case Op::Lwc3:
        case Op::Swc0: case Op::Swc1: case Op::Swc2: case Op::Swc3:  // rt is a coprocessor register
            return format("%s $%u, %s($%s)", n, i.rt(), signed_hex(i.simm()).c_str(), rs);
        case Op::Mfc0: case Op::Mtc0: case Op::Mfc2: case Op::Cfc2: case Op::Mtc2: case Op::Ctc2:
            return format("%s $%s, $%u", n, rt, i.rd());
        case Op::Rfe:
            return "rfe";
        case Op::Cop1: case Op::Cop3:
            return format("%s 0x%x", n, i.imm25());
        case Op::Gte:
            if (i.gte == GteCmd::Mvmva) {
                return format("mvmva sf=%u mx=%s v=%s cv=%s lm=%u", i.sf(), kMx[i.mx()], kV[i.v()], kCv[i.cv()], i.lm());
            }
            return format("%s sf=%u lm=%u", kGte[static_cast<size_t>(i.gte)], i.sf(), i.lm());
        case Op::Count:
            break;
    }
    return format(".word 0x%08x # unknown", word);
}

}  // namespace anqa::ps1
