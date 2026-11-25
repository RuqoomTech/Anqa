// The listing behind ps1_info --disasm (#82): a PS-X EXE's code from its pc, disassembled.
#pragma once

#include "disc/boot.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace anqa::ps1 {

// For an EXE that parse_exe accepted as `h`: a line counting the code words and those that
// don't decode, then up to `count` lines "  <address>  <word>  <disasm>" from pc on, stopping
// at the end of the code. Fails if pc isn't a word inside the loaded code.
std::optional<std::string> list_exe(std::span<const uint8_t> exe, const ExeHeader& h, uint32_t count,
                                    std::string* err);

}  // namespace anqa::ps1
