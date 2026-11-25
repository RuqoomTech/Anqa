// What the BIOS reads to boot a PS1 disc (#81): SYSTEM.CNF and the PS-X EXE header.
// From psx-spx. Pure code.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace anqa::ps1 {

struct SystemCnf {
    std::string boot = "PSX.EXE;1";  // ISO path, "cdrom:\" removed, '\' kept as the separator
    uint32_t tcb = 4;                // psx-spx defaults when a line is missing
    uint32_t event = 0x10;
    uint32_t stack = 0x801FFF00;
};

// SYSTEM.CNF's text: KEY = value lines, any case, values of TCB, EVENT and STACK in hex.
// Other lines and keys are ignored; a NUL or 0x1A byte ends the text.
std::optional<SystemCnf> parse_system_cnf(std::string_view text, std::string* err);

struct ExeHeader {
    uint32_t pc, gp;
    uint32_t t_addr, t_size;  // loaded from offset 0x800 of the file
    uint32_t d_addr, d_size;
    uint32_t b_addr, b_size;  // cleared
    uint32_t s_addr, s_size;  // stack base and offset, if s_addr isn't 0
};

constexpr uint32_t kExeHeaderBytes = 0x800;

// The header of a PS-X EXE file. Checks the magic, that the code fits the file and the
// 2 MB of RAM, and that pc is word-aligned.
std::optional<ExeHeader> parse_exe(std::span<const uint8_t> file, std::string* err);

}  // namespace anqa::ps1
