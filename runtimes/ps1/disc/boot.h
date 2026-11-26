// What the BIOS reads to boot a PS1 disc (#81): SYSTEM.CNF and the PS-X EXE header.
// From psx-spx. Pure code.
#pragma once

#include "disc/disc.h"
#include "disc/iso9660.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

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

// The EXE a disc boots (#87): SYSTEM.CNF's BOOT file, or PSX.EXE;1 without SYSTEM.CNF.
struct BootExe {
    bool cnf_found;           // false: SYSTEM.CNF is missing, cnf has the defaults
    std::string cnf_missing;  // why, when it is
    SystemCnf cnf;
    IsoEntry entry;
    std::vector<uint8_t> file;
    ExeHeader header;
};
std::optional<BootExe> find_boot_exe(Disc& disc, std::string* err);

// Whether the CPU at `pc` runs the boot EXE: pc in its load range, in any segment, and the
// EXE's first 64 words from its entry point in RAM, read by `word(address)`. The BIOS shell
// runs from RAM in that range too, before it loads the EXE over itself.
template <class Word>
bool runs_exe(const BootExe& b, uint32_t pc, Word word) {
    const ExeHeader& h = b.header;
    const uint32_t start = h.t_addr & 0x1FFFFFFF, at = pc & 0x1FFFFFFF, entry = (h.pc & 0x1FFFFFFF) - start;
    if (at < start || at - start >= h.t_size || entry >= h.t_size) return false;
    for (uint32_t off = entry; off < h.t_size && off < entry + 256; off += 4) {
        const uint8_t* p = &b.file[kExeHeaderBytes + off];
        if (word(h.t_addr + off) != (p[0] | p[1] << 8 | p[2] << 16 | uint32_t{p[3]} << 24)) return false;
    }
    return true;
}

}  // namespace anqa::ps1
