// MIPS R3000A disassembly for logs and tools (#82).
#pragma once

#include "cpu/mips.h"

#include <cstdint>
#include <string>

namespace anqa::ps1 {

// One instruction as text, e.g. "addiu $sp, $sp, -0x18" or "beq $a0, $zero, 0x80010010".
// Registers use their o32 names, immediates are hex (shift amounts decimal), and branch
// and jump targets are absolute addresses for an instruction at `pc`. Word 0 is "nop".
// An unknown word gives ".word 0x12345678 # unknown".
std::string disasm(uint32_t word, uint32_t pc);

// The lowercase mnemonic of an op ("addiu", "gte" for any GTE command).
const char* op_name(Op op);

}  // namespace anqa::ps1
