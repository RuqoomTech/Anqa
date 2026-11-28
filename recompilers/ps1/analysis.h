// The PS1 recompiler's analysis (#91, ADR 0021): which words of an EXE are code, cut into
// functions and blocks. Pure code over the EXE's bytes.
//
// Functions start at the entry point, at every jal and bal target and at --entry addresses.
// A function is the code reachable from its start through branches, jumps and jump tables;
// a jump to another function's start is a tail call, so it ends there. Blocks start at the
// function's start, at every target, after every branch's delay slot, after every call (where
// it returns) and after every instruction that leaves recompiled code (mfc0, mtc0, rfe,
// syscall, break), so each of those addresses can be entered from outside.
#pragma once

#include "cpu/mips.h"

#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace anqa::ps1::recomp {

// The EXE's code and data, as loaded at `base`.
struct Image {
    uint32_t base = 0;
    std::vector<uint8_t> bytes;

    bool contains(uint32_t addr) const { return addr - base < bytes.size() && !(addr & 3) && addr - base + 4 <= bytes.size(); }
    uint32_t word(uint32_t addr) const;  // 0 outside
};

// How an instruction moves the pc.
enum class Flow : uint8_t {
    Next,       // on to the next instruction
    Branch,     // conditional, with a delay slot (bc2f and bc2t too)
    Jump,       // j
    Call,       // jal
    CallCond,   // bltzal, bgezal: link, then a call if taken
    JumpReg,    // jr (jr ra is a return)
    CallReg,    // jalr
    Trap,       // syscall, break: an exception, then on at the next instruction
    Leave,      // mfc0, mtc0, rfe: the interpreter runs it, recompiled code goes on after it
    Stop,       // invalid, or a coprocessor the PS1 lacks: the interpreter raises the exception
};
Flow flow(const Insn& in);
// For a branch: 1 always taken (beq $x,$x, bgez $0, bc2f...), 0 never, -1 it depends.
int branch_taken(const Insn& in);

// The register an instruction writes at once (0: none). Loads write theirs a slot later.
uint32_t set_reg(const Insn& in);
// The register a load (lb to lwr, mfc0, mfc2, cfc2) writes after its delay slot (0: none).
uint32_t load_reg(const Insn& in);
// Whether an instruction may read or write `reg`, from its fields: a conservative answer.
bool touches(const Insn& in, uint32_t reg);

struct Block {
    uint32_t start = 0;
    uint32_t count = 0;  // instructions, a branch's delay slot included
};

struct Function {
    uint32_t start = 0;
    uint32_t lo = 0, hi = 0;      // the span its code covers, [lo, hi)
    std::vector<Block> blocks;    // by start
    std::set<uint32_t> table_targets;  // from jump tables
};

struct Program {
    Image image;
    uint32_t entry = 0;
    std::vector<Function> functions;  // by start
    std::map<uint32_t, uint32_t> function_at;  // start -> index

    const Function* function(uint32_t start) const {
        const auto it = function_at.find(start);
        return it == function_at.end() ? nullptr : &functions[it->second];
    }
};

// From a PS-X EXE file; false with *err set if it isn't one.
bool load_exe(std::span<const uint8_t> file, Image* image, uint32_t* entry, std::string* err);

// `entries`: more function starts besides `entry`. Those outside the image are ignored.
Program analyze(Image image, uint32_t entry, const std::vector<uint32_t>& entries);

// The targets of the jump table `jr` at `pc` reads, found from the code before it (a bound
// check, the table's address, the load); empty if it doesn't look like one.
std::vector<uint32_t> jump_table(const Image& image, uint32_t pc);

}  // namespace anqa::ps1::recomp
