#include "exe_listing.h"

#include "cpu/disasm.h"
#include "cpu/mips.h"

#include <cstdio>

namespace anqa::ps1 {

std::optional<std::string> list_exe(std::span<const uint8_t> exe, const ExeHeader& h, uint32_t count,
                                    std::string* err) {
    // parse_exe checked that t_size bytes follow the header.
    const auto word = [&](uint32_t n) {
        const uint8_t* p = exe.data() + kExeHeaderBytes + 4 * n;
        return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
    };
    const uint32_t words = h.t_size / 4;
    if (h.pc < h.t_addr || (h.pc - h.t_addr) % 4 || (h.pc - h.t_addr) / 4 >= words) {
        *err = "pc isn't a word in the loaded code";
        return std::nullopt;
    }
    uint32_t invalid = 0;
    for (uint32_t n = 0; n < words; ++n) invalid += decode(word(n)).op == Op::Invalid;
    char buf[160];
    std::snprintf(buf, sizeof buf, "code: %u words, %u don't decode (data, or instructions the decoder lacks)\n",
                  words, invalid);
    std::string out = buf;
    const uint32_t first = (h.pc - h.t_addr) / 4;
    for (uint32_t n = first; n < words && n - first < count; ++n) {
        const uint32_t pc = h.t_addr + 4 * n;
        std::snprintf(buf, sizeof buf, "  %08x  %08x  %s\n", pc, word(n), disasm(word(n), pc).c_str());
        out += buf;
    }
    return out;
}

}  // namespace anqa::ps1
