// The PS1 MIPS decoder and disassembler (#82).
//
//   ps1_mips_test                      decodes every opcode, rs, rt and funct combination and
//                                      checks that each op is reachable, plus the encodings
//                                      the decoder must refuse and the GTE's ignored bits
//   ps1_mips_test <cases.bin> <cases.S>  also checks disasm() against every line of the cases
//                                      file (assembled by tools/ps1_testprogs), and that the
//                                      cases cover every op
#include "check.h"
#include "cpu/disasm.h"
#include "cpu/mips.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace anqa::ps1;

namespace {

constexpr size_t kOps = static_cast<size_t>(Op::Count);
constexpr uint32_t kBase = 0x80010000;  // where the cases are linked

static_assert(decode(0x27bdffe8).op == Op::Addiu);  // addiu $sp, $sp, -0x18
static_assert(decode(0x03e00008).op == Op::Jr);
static_assert(decode(0x42000010).op == Op::Rfe);
static_assert(decode(0x4a180001).gte == GteCmd::Rtps);

std::array<bool, kOps> sweep() {
    std::array<bool, kOps> seen{};
    // rd and sa (or the low half of an immediate) zero, and not.
    constexpr uint32_t kLow[] = {0, 0x0800, 0x0040, 0xffc0};
    for (uint32_t op = 0; op < 64; ++op)
        for (uint32_t rs = 0; rs < 32; ++rs)
            for (uint32_t rt = 0; rt < 32; ++rt)
                for (uint32_t low : kLow)
                    for (uint32_t fn = 0; fn < 64; ++fn) {
                        const uint32_t w = op << 26 | rs << 21 | rt << 16 | low | fn;
                        const Insn i = decode(w);
                        CHECK(i.word == w);
                        CHECK(static_cast<size_t>(i.op) < kOps);
                        CHECK((i.op == Op::Gte) == (i.gte != GteCmd::None));
                        seen[static_cast<size_t>(i.op)] = true;
                    }
    for (size_t op = 0; op < kOps; ++op) {
        if (!seen[op]) std::fprintf(stderr, "op %s is never decoded\n", op_name(static_cast<Op>(op)));
        CHECK(seen[op]);
    }
    return seen;
}

// Encodings psx-spx doesn't list for the R3000A, and must-be-zero fields that aren't.
void check_invalid() {
    constexpr uint32_t kInvalid[] = {
        0x00000001, 0x00000005, 0x0000000e, 0x00000014, 0x0000002c, 0x00000030, 0x00000034,  // funct
        0x00200000,              // sll with rs
        0x00000044,              // sllv with sa
        0x03e00808, 0x03e10008,  // jr with rd, with rt
        0x0320f849,              // jalr with sa
        0x00001050, 0x00201010,  // mfhi with sa, with rs
        0x00800811,              // mthi with rd
        0x00851018,              // mult with rd
        0x00851061,              // addu with sa
        0x04820000, 0x048c0000, 0x04920000, 0x04830000,  // REGIMM rt 02h, 0Ch, 12h, 03h
        0x18010000, 0x1c010000,  // blez, bgtz with rt
        0x3c220001,              // lui with rs
        0x42000001, 0x42000002, 0x42000006, 0x42000008, 0x42000018, 0x42000011, 0x42100010,  // COP0 commands
        0x40200000, 0x40400000, 0x40c00000, 0x41000000,  // COP0 rs 01h, 02h (cfc0), 06h (ctc0), 08h (bc0)
        0x40026001, 0x40846810,  // mfc0, mtc0 with low bits
        0x48200000, 0x48600000, 0x48a00000, 0x48e00000,  // COP2 rs 01h, 03h, 05h, 07h
        0x48020001, 0x48421840, 0x48840100, 0x48c4f801,  // COP2 moves with low bits
        0x49020000, 0x49e00000,  // bc2 with rt 2, COP2 rs 0Fh
        0x4a000000, 0x4a000002, 0x4a000015, 0x4a00001a, 0x4a00003c,  // unknown GTE commands
        0x50000000, 0x5c000000, 0x9c000000, 0xb0000000, 0xbc000000, 0xd0000000, 0xdc000000,
        0xf0000000, 0xfc000000,  // MIPS II and III opcodes
    };
    for (uint32_t w : kInvalid) {
        const Insn i = decode(w);
        if (i.op != Op::Invalid) std::fprintf(stderr, "0x%08x decodes as %s\n", w, op_name(i.op));
        CHECK(i.op == Op::Invalid);
        char want[40];
        std::snprintf(want, sizeof want, ".word 0x%08x # unknown", w);
        CHECK_EQ(disasm(w, kBase), std::string(want));
    }
}

// psx-spx: bits 6-9, 11-12 and 20-24 of a GTE command are ignored.
void check_gte_ignored_bits() {
    for (uint32_t cmd = 0; cmd < 64; ++cmd) {
        const uint32_t base = 0x4a000000 | 0x000fe400 | cmd;  // sf, mx, v, cv, lm all set
        const Insn want = decode(base);
        CHECK((want.gte == GteCmd::None) == (gte_cmd(cmd) == GteCmd::None));
        for (uint32_t bits = 0; bits < 1u << 11; ++bits) {
            const uint32_t ignored = (bits & 0xf) << 6 | (bits >> 4 & 3) << 11 | (bits >> 6) << 20;
            const Insn i = decode(base | ignored);
            CHECK(i.op == want.op && i.gte == want.gte);
            if (want.op == Op::Gte) CHECK_EQ(disasm(base | ignored, kBase), disasm(base, kBase));
        }
    }
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

// "{pc}", "{pc+0x10}", "{pc-0x20}" -> the address.
std::string fill_pc(std::string text, uint32_t pc) {
    for (size_t at; (at = text.find("{pc")) != std::string::npos;) {
        const size_t end = text.find('}', at);
        if (end == std::string::npos) break;
        const std::string off = text.substr(at + 3, end - at - 3);
        uint32_t v = pc;
        if (!off.empty()) {
            const uint32_t n = static_cast<uint32_t>(std::strtoul(off.c_str() + 1, nullptr, 16));
            v = off[0] == '-' ? pc - n : pc + n;
        }
        char buf[16];
        std::snprintf(buf, sizeof buf, "0x%08x", v);
        text.replace(at, end - at + 1, buf);
    }
    return text;
}

void check_cases(const char* bin_path, const char* src_path) {
    std::ifstream bin(bin_path, std::ios::binary), src(src_path);
    CHECK(bin && src);
    if (!bin || !src) return;
    std::vector<uint32_t> words;
    for (uint8_t b[4]; bin.read(reinterpret_cast<char*>(b), 4);)
        words.push_back(b[0] | b[1] << 8 | b[2] << 16 | static_cast<uint32_t>(b[3]) << 24);

    std::vector<std::string> wants;
    for (std::string line; std::getline(src, line);) {
        const std::string code = trim(line.substr(0, line.find('#')));
        if (code.empty() || (code[0] == '.' && code.rfind(".word", 0) != 0)) continue;
        const size_t want = line.find("# want:");
        wants.push_back(want == std::string::npos ? code : trim(line.substr(want + 7)));
    }
    CHECK_EQ(words.size(), wants.size());

    std::array<bool, kOps> covered{};
    for (size_t n = 0; n < words.size() && n < wants.size(); ++n) {
        const uint32_t pc = kBase + static_cast<uint32_t>(4 * n);
        const std::string got = disasm(words[n], pc), want = fill_pc(wants[n], pc);
        if (got != want) std::fprintf(stderr, "case %zu, word 0x%08x:\n", n + 1, words[n]);
        CHECK_EQ(got, want);
        covered[static_cast<size_t>(decode(words[n]).op)] = true;
    }
    for (size_t op = 0; op < kOps; ++op) {
        if (!covered[op]) std::fprintf(stderr, "no case for %s\n", op_name(static_cast<Op>(op)));
        CHECK(covered[op]);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 1 && argc != 3) {
        std::fprintf(stderr, "usage: ps1_mips_test [<cases.bin> <cases.S>]\n");
        return 2;
    }
    sweep();
    check_invalid();
    check_gte_ignored_bits();
    if (argc == 3) check_cases(argv[1], argv[2]);
    return check_result();
}
