// list_exe, the listing behind ps1_info --disasm (#82), on small EXEs built here.
#include "check.h"
#include "disc/boot.h"
#include "exe_listing.h"

#include <cstring>
#include <string>
#include <vector>

using namespace anqa::ps1;

namespace {

void put32(uint8_t* p, uint32_t v) { p[0] = v & 0xFF, p[1] = v >> 8 & 0xFF, p[2] = v >> 16 & 0xFF, p[3] = v >> 24; }

// A PS-X EXE loading `code` at 0x80010000 with entry point `pc`.
std::vector<uint8_t> exe(const std::vector<uint32_t>& code, uint32_t pc) {
    std::vector<uint8_t> e(kExeHeaderBytes + 4 * code.size());
    std::memcpy(e.data(), "PS-X EXE", 8);
    put32(&e[0x10], pc);
    put32(&e[0x18], 0x80010000);
    put32(&e[0x1C], static_cast<uint32_t>(4 * code.size()));
    for (size_t n = 0; n < code.size(); ++n) put32(&e[kExeHeaderBytes + 4 * n], code[n]);
    return e;
}

std::optional<std::string> list(const std::vector<uint8_t>& file, uint32_t count, std::string* err) {
    const auto h = parse_exe(file, err);
    CHECK(h.has_value());
    if (!h) return std::nullopt;
    return list_exe(file, *h, count, err);
}

}  // namespace

int main() {
    // lui, a word that doesn't decode, addiu, jr, nop
    const std::vector<uint32_t> code = {0x3c088001, 0x0000003f, 0x25080010, 0x03e00008, 0x00000000};
    std::string err;

    // From pc, two lines; the count covers the whole code.
    auto out = list(exe(code, 0x80010008), 2, &err);
    CHECK_EQ(out.value_or(""), std::string("code: 5 words, 1 don't decode (data, or instructions the decoder lacks)\n"
                                           "  80010008  25080010  addiu $t0, $t0, 0x10\n"
                                           "  8001000c  03e00008  jr $ra\n"));

    // A count past the end stops at the last word.
    out = list(exe(code, 0x8001000c), 100, &err);
    CHECK_EQ(out.value_or(""), std::string("code: 5 words, 1 don't decode (data, or instructions the decoder lacks)\n"
                                           "  8001000c  03e00008  jr $ra\n"
                                           "  80010010  00000000  nop\n"));

    // The first word, and an unknown one.
    out = list(exe(code, 0x80010000), 2, &err);
    CHECK(out && out->find("  80010000  3c088001  lui $t0, 0x8001\n"
                           "  80010004  0000003f  .word 0x0000003f # unknown\n") != std::string::npos);

    // pc outside the code: below it, at its end, far past it.
    for (uint32_t pc : {0x8000fffcu, 0x80010014u, 0x80080000u}) {
        err.clear();
        CHECK(!list(exe(code, pc), 4, &err));
        CHECK_EQ(err, std::string("pc isn't a word in the loaded code"));
    }
    return check_result();
}
