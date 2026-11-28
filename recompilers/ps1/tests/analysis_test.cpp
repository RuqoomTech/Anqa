// The recompiler's analysis (#91, ADR 0021) on small programs built here: what each
// instruction does to the flow and the registers, functions and their blocks, tail calls,
// jump tables, and loading an EXE.
#include "analysis.h"
#include "check.h"
#include "disc/boot.h"

#include <cstring>
#include <string>
#include <vector>

using namespace anqa::ps1;
using namespace anqa::ps1::recomp;

namespace {

constexpr uint32_t kBase = 0x80010000;

uint32_t rtype(uint32_t rs, uint32_t rt, uint32_t rd, uint32_t sa, uint32_t fn) {
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn;
}
uint32_t itype(uint32_t op, uint32_t rs, uint32_t rt, uint32_t imm) { return op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF); }
uint32_t jal(uint32_t to) { return 0x0C000000 | (to >> 2 & 0x3FFFFFF); }
uint32_t j(uint32_t to) { return 0x08000000 | (to >> 2 & 0x3FFFFFF); }
uint32_t beq(uint32_t rs, uint32_t rt, uint32_t at, uint32_t to) { return itype(4, rs, rt, (to - at - 4) >> 2); }
constexpr uint32_t kNop = 0, kJrRa = 0x03E00008, kSyscall = 0x0000000C, kMtc0Sr = 0x40816000;

// `words` placed from kBase: index i at kBase + 4i.
Image image(const std::vector<uint32_t>& words) {
    Image img;
    img.base = kBase;
    img.bytes.resize(4 * words.size());
    for (size_t i = 0; i < words.size(); ++i) {
        for (int b = 0; b < 4; ++b) img.bytes[4 * i + b] = static_cast<uint8_t>(words[i] >> 8 * b);
    }
    return img;
}

std::vector<uint32_t> starts(const Function& f) {
    std::vector<uint32_t> s;
    for (const Block& b : f.blocks) s.push_back(b.start - kBase);
    return s;
}
std::vector<uint32_t> counts(const Function& f) {
    std::vector<uint32_t> s;
    for (const Block& b : f.blocks) s.push_back(b.count);
    return s;
}

void instructions() {
    const Insn addu = decode(rtype(1, 2, 3, 0, 0x21));
    CHECK(flow(addu) == Flow::Next);
    CHECK_EQ(set_reg(addu), 3u);
    CHECK_EQ(load_reg(addu), 0u);
    CHECK(touches(addu, 1) && touches(addu, 2) && touches(addu, 3));
    CHECK(!touches(addu, 4) && !touches(addu, 0));

    const Insn lw = decode(itype(0x23, 4, 5, 0));
    CHECK(flow(lw) == Flow::Next);
    CHECK_EQ(set_reg(lw), 0u);  // a slot later
    CHECK_EQ(load_reg(lw), 5u);
    CHECK_EQ(load_reg(decode(0x40026000)), 2u);  // mfc0 $2, SR
    CHECK_EQ(load_reg(decode(0x48020800)), 2u);  // mfc2 $2, $1
    CHECK_EQ(load_reg(decode(0x48420800)), 2u);  // cfc2 $2, $1
    CHECK_EQ(load_reg(decode(itype(0x2B, 4, 5, 0))), 0u);  // sw

    CHECK(flow(decode(jal(kBase))) == Flow::Call);
    CHECK_EQ(set_reg(decode(jal(kBase))), 31u);
    CHECK(flow(decode(j(kBase))) == Flow::Jump);
    CHECK(flow(decode(kJrRa)) == Flow::JumpReg);
    const Insn jalr = decode(rtype(2, 0, 31, 0, 9));
    CHECK(flow(jalr) == Flow::CallReg);
    CHECK_EQ(set_reg(jalr), 31u);
    CHECK(flow(decode(kSyscall)) == Flow::Trap);
    CHECK(flow(decode(0x0000000D)) == Flow::Trap);  // break
    CHECK(flow(decode(kMtc0Sr)) == Flow::Leave);
    CHECK(flow(decode(0x40026000)) == Flow::Leave);  // mfc0
    CHECK(flow(decode(0x42000010)) == Flow::Leave);  // rfe
    CHECK(flow(decode(0xFC000000)) == Flow::Stop);   // invalid
    CHECK(flow(decode(0x44000000)) == Flow::Stop);   // COP1
    CHECK(flow(decode(itype(0x31, 0, 0, 0))) == Flow::Stop);  // lwc1
    CHECK(flow(decode(itype(0x32, 0, 0, 0))) == Flow::Next);  // lwc2: the GTE's

    // Branches, and the ones that always or never go.
    const Insn bltzal0 = decode(itype(1, 0, 0x10, 1)), bgezal0 = decode(itype(1, 0, 0x11, 1));
    CHECK(flow(bltzal0) == Flow::CallCond && flow(bgezal0) == Flow::CallCond);
    CHECK_EQ(set_reg(bltzal0), 31u);
    CHECK_EQ(branch_taken(bltzal0), 0);
    CHECK_EQ(branch_taken(bgezal0), 1);
    CHECK_EQ(branch_taken(decode(itype(4, 1, 1, 1))), 1);   // beq $1, $1
    CHECK_EQ(branch_taken(decode(itype(5, 1, 1, 1))), 0);   // bne $1, $1
    CHECK_EQ(branch_taken(decode(itype(4, 1, 2, 1))), -1);  // beq $1, $2
    CHECK_EQ(branch_taken(decode(itype(1, 0, 1, 1))), 1);   // bgez $0
    CHECK_EQ(branch_taken(decode(itype(1, 0, 0, 1))), 0);   // bltz $0
    CHECK_EQ(branch_taken(decode(itype(6, 0, 0, 1))), 1);   // blez $0
    CHECK_EQ(branch_taken(decode(itype(7, 0, 0, 1))), 0);   // bgtz $0
    CHECK_EQ(branch_taken(decode(itype(7, 3, 0, 1))), -1);  // bgtz $3
    CHECK(flow(decode(0x49000001)) == Flow::Branch);        // bc2f
    CHECK_EQ(branch_taken(decode(0x49000001)), 1);
    CHECK_EQ(branch_taken(decode(0x49010001)), 0);          // bc2t
}

// Three functions: A (the entry) calls S, S calls T, and A ends in a jump to T: a tail call,
// so T's code isn't A's. Blocks after calls, branches, syscall and mtc0.
void functions() {
    std::vector<uint32_t> w(0x60 / 4, kNop);
    w[0x00 / 4] = jal(kBase + 0x40);
    w[0x08 / 4] = beq(1, 2, kBase + 0x08, kBase + 0x14);
    w[0x10 / 4] = itype(9, 3, 3, 1);  // addiu
    w[0x14 / 4] = kSyscall;
    w[0x18 / 4] = j(kBase + 0x50);
    w[0x20 / 4] = 0xFC000000;  // never reached: past the jump
    w[0x40 / 4] = jal(kBase + 0x50);
    w[0x48 / 4] = kJrRa;
    w[0x50 / 4] = kMtc0Sr;
    w[0x54 / 4] = kJrRa;
    const Program p = analyze(image(w), kBase, {});
    CHECK_EQ(p.functions.size(), 3u);
    const Function* a = p.function(kBase);
    const Function* s = p.function(kBase + 0x40);
    const Function* t = p.function(kBase + 0x50);
    CHECK(a && s && t);
    if (!a || !s || !t) return;
    CHECK(starts(*a) == (std::vector<uint32_t>{0x00, 0x08, 0x10, 0x14, 0x18}));
    CHECK(counts(*a) == (std::vector<uint32_t>{2, 2, 1, 1, 2}));
    CHECK_EQ(a->lo, kBase);
    CHECK_EQ(a->hi, kBase + 0x20);
    CHECK(starts(*s) == (std::vector<uint32_t>{0x40, 0x48}));
    CHECK(starts(*t) == (std::vector<uint32_t>{0x50, 0x54}));
    CHECK(counts(*t) == (std::vector<uint32_t>{1, 2}));
    CHECK(p.function(kBase + 0x20) == nullptr);

    // Without the call to T, the jump goes into code of A's own.
    w[0x40 / 4] = kNop;
    const Program q = analyze(image(w), kBase, {});
    CHECK_EQ(q.functions.size(), 2u);
    if (const Function* qa = q.function(kBase)) {
        CHECK(starts(*qa) == (std::vector<uint32_t>{0x00, 0x08, 0x10, 0x14, 0x18, 0x50, 0x54}));
        CHECK_EQ(qa->hi, kBase + 0x5C);
    }
    // --entry adds functions; one outside the image or misaligned is ignored.
    const Program r = analyze(image(w), kBase, {kBase + 0x50, kBase + 0x1000, kBase + 2});
    CHECK_EQ(r.functions.size(), 3u);
    CHECK(r.function(kBase + 0x50) != nullptr);
}

// A switch's jump table: a bound check, the table's address, the index added, the load, jr.
void jump_tables() {
    std::vector<uint32_t> w(0x120 / 4, kNop);
    w[0x00 / 4] = itype(0x0B, 4, 1, 3);  // sltiu $1, $4, 3
    w[0x04 / 4] = beq(1, 0, kBase + 0x04, kBase + 0x30);
    w[0x08 / 4] = rtype(0, 4, 4, 2, 0);  // sll $4, $4, 2
    w[0x0C / 4] = itype(0x0F, 0, 2, 0x8001);  // lui $2, 0x8001
    w[0x10 / 4] = itype(0x09, 2, 2, 0x0100);  // addiu $2, $2, 0x100: the table
    w[0x14 / 4] = rtype(2, 4, 2, 0, 0x21);    // addu $2, $2, $4
    w[0x18 / 4] = itype(0x23, 2, 2, 0);       // lw $2, 0($2)
    w[0x20 / 4] = rtype(2, 0, 0, 0, 8);       // jr $2
    w[0x30 / 4] = kJrRa;                      // the default
    for (const uint32_t c : {0x40u, 0x48u, 0x50u, 0x58u}) w[c / 4] = kJrRa;
    w[0x100 / 4] = kBase + 0x40;
    w[0x104 / 4] = kBase + 0x48;
    w[0x108 / 4] = kBase + 0x50;
    w[0x10C / 4] = kBase + 0x58;  // past the bound
    CHECK(jump_table(image(w), kBase + 0x20) == (std::vector<uint32_t>{kBase + 0x40, kBase + 0x48, kBase + 0x50}));
    const Program p = analyze(image(w), kBase, {});
    if (const Function* f = p.function(kBase)) {
        CHECK(f->table_targets == (std::set<uint32_t>{kBase + 0x40, kBase + 0x48, kBase + 0x50}));
        CHECK(starts(*f) == (std::vector<uint32_t>{0x00, 0x0C, 0x30, 0x40, 0x48, 0x50}));
    } else {
        CHECK(false);
    }
    // No bound check: the table runs to the first word that isn't a code address.
    w[0x00 / 4] = kNop;
    CHECK_EQ(jump_table(image(w), kBase + 0x20).size(), 4u);
    // A jr whose register isn't loaded, or is set by something else, isn't a table.
    CHECK(jump_table(image(w), kBase + 0x30).empty());
    w[0x1C / 4] = itype(0x09, 0, 2, 0x40);  // addiu $2, $0, 0x40 after the load
    CHECK(jump_table(image(w), kBase + 0x20).empty());
}

void exe_files() {
    std::vector<uint8_t> e(kExeHeaderBytes + 8, 0);
    std::memcpy(e.data(), "PS-X EXE", 8);
    const auto put = [&](size_t at, uint32_t v) {
        for (int b = 0; b < 4; ++b) e[at + b] = static_cast<uint8_t>(v >> 8 * b);
    };
    put(0x10, kBase + 4);
    put(0x18, kBase);
    put(0x1C, 8);
    put(kExeHeaderBytes + 4, kJrRa);
    Image img;
    uint32_t entry = 0;
    std::string err;
    CHECK(load_exe(e, &img, &entry, &err));
    CHECK_EQ(img.base, kBase);
    CHECK_EQ(img.bytes.size(), 8u);
    CHECK_EQ(entry, kBase + 4);
    CHECK_EQ(img.word(kBase + 4), kJrRa);
    CHECK_EQ(img.word(kBase + 8), 0u);  // outside
    CHECK(img.contains(kBase + 4) && !img.contains(kBase + 2) && !img.contains(kBase + 8) && !img.contains(kBase - 4));
    e[0] = 'X';
    CHECK(!load_exe(e, &img, &entry, &err));
    CHECK(!err.empty());
}

}  // namespace

int main() {
    instructions();
    functions();
    jump_tables();
    exe_files();
    return check_result();
}
