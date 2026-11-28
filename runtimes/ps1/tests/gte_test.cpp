// The GTE (#89): every command, the FLAG bits, the UNR division and the register quirks, then
// the COP2 instructions through the interpreter.
//
// Expected values are worked out by hand from psx-spx "Geometry Transformation Engine (GTE)";
// the comments show the sums. Where psx-spx is silent the case follows ADR 0015 and says so.
#include "check.h"
#include "cpu/interp.h"
#include "gte/gte.h"

#include <initializer_list>

using namespace anqa::ps1;

namespace {

// Register numbers (psx-spx "GTE Data Register Summary", "GTE Control Register Summary").
enum : uint32_t {
    kVz0 = 1, kRgbc = 6, kOtz = 7, kIr0 = 8, kIr1 = 9, kIr2 = 10, kIr3 = 11, kSxy0 = 12, kSxy1 = 13,
    kSxy2 = 14, kSxyp = 15, kSz0 = 16, kSz1 = 17, kSz2 = 18, kSz3 = 19, kRgb0 = 20, kRgb1 = 21,
    kRgb2 = 22, kRes1 = 23, kMac0 = 24, kMac1 = 25, kMac2 = 26, kMac3 = 27, kIrgb = 28, kOrgb = 29,
    kLzcs = 30, kLzcr = 31,
    kRt = 32, kTr = 37, kLlm = 40, kBk = 45, kLcm = 48, kFc = 53, kOfx = 56, kOfy = 57, kH = 58,
    kDqa = 59, kDqb = 60, kZsf3 = 61, kZsf4 = 62, kFlag = 63,
};

// Command words from psx-spx's headings (COP2 imm25).
constexpr uint32_t kRtps = 0x0180001, kRtpt = 0x0280030, kNclip = 0x1400006, kOp = 0x170000C;
constexpr uint32_t kDpcs = 0x0780010, kIntpl = 0x0980011, kMvmva = 0x0400012, kNcds = 0x0E80413;
constexpr uint32_t kCdp = 0x1280414, kNcdt = 0x0F80416, kNccs = 0x108041B, kCc = 0x138041C;
constexpr uint32_t kNcs = 0x0C8041E, kNct = 0x0D80420, kSqr = 0x0A00428, kDcpl = 0x0680029;
constexpr uint32_t kDpct = 0x0F8002A, kAvsz3 = 0x158002D, kAvsz4 = 0x168002E, kGpf = 0x190003D;
constexpr uint32_t kGpl = 0x1A0003E, kNcct = 0x118043F;
constexpr uint32_t kSf = 1u << 19, kLm = 1u << 10;
constexpr uint32_t mvmva(uint32_t mx, uint32_t v, uint32_t cv) { return kMvmva | mx << 17 | v << 15 | cv << 13; }

void run(GteRegs& r, uint32_t imm25) {
    const Insn in = decode(0x4A000000 | imm25);
    CHECK(in.op == Op::Gte);
    gte_command(r, in);
}
uint32_t get(const GteRegs& r, uint32_t reg) { return gte_read(r, reg); }
uint32_t xy(int x, int y) { return (static_cast<uint32_t>(x) & 0xFFFF) | static_cast<uint32_t>(y) << 16; }

// The rotation matrix as the identity (1000h = 1.0) and V0.
void identity(GteRegs& r) {
    r[kRt] = 0x1000;      // RT11, RT12
    r[kRt + 2] = 0x1000;  // RT22, RT23
    r[kRt + 4] = 0x1000;  // RT33
}

// ----- Registers -----

void check_register_reads() {
    GteRegs r{};
    // psx-spx: 12008900h written to a signed 16-bit register reads FFFF8900h.
    for (uint32_t reg : std::initializer_list<uint32_t>{kVz0, 3u, 5u, kIr0, kIr1, kIr2, kIr3, kRt + 4, kLlm + 4, kLcm + 4, kDqa, kZsf3, kZsf4}) {
        gte_write(r, reg, 0x12008900);
        CHECK_EQ(get(r, reg), 0xFFFF8900u);
        gte_write(r, reg, 0xFFFF1234);
        CHECK_EQ(get(r, reg), 0x1234u);
    }
    // H is unsigned but reads sign-extended (psx-spx's bug); RTPS uses it unsigned (check_rtps_flags).
    gte_write(r, kH, 0x8000);
    CHECK_EQ(get(r, kH), 0xFFFF8000u);
    gte_write(r, kH, 0x7FFF);
    CHECK_EQ(get(r, kH), 0x7FFFu);
    // OTZ and SZ0-3 are unsigned 16-bit.
    for (uint32_t reg : std::initializer_list<uint32_t>{kOtz, kSz0, kSz1, kSz2, kSz3}) {
        gte_write(r, reg, 0xFFFF8001);
        CHECK_EQ(get(r, reg), 0x8001u);
    }
    // Whole words read back as written; RES1 too (psx-spx: read/write-able).
    for (uint32_t reg : std::initializer_list<uint32_t>{0u, kRgbc, kSxy0, kRgb0, kRes1, kMac0, kMac3, kLzcs, kRt, kTr, kBk + 2, kFc, kOfx, kDqb}) {
        gte_write(r, reg, 0x89ABCDEF);
        CHECK_EQ(get(r, reg), 0x89ABCDEFu);
    }
}

// SXYP mirrors SXY2; writing it moves the FIFO on, writing SXY0-2 doesn't.
void check_sxy_fifo() {
    GteRegs r{};
    gte_write(r, kSxy0, 1);
    gte_write(r, kSxy1, 2);
    gte_write(r, kSxy2, 3);
    CHECK_EQ(get(r, kSxyp), 3u);
    gte_write(r, kSxyp, 4);
    CHECK_EQ(get(r, kSxy0), 2u);
    CHECK_EQ(get(r, kSxy1), 3u);
    CHECK_EQ(get(r, kSxy2), 4u);
    CHECK_EQ(get(r, kSxyp), 4u);
    gte_write(r, kSxy2, 5);
    CHECK_EQ(get(r, kSxy0), 2u);
    CHECK_EQ(get(r, kSxy1), 3u);
    CHECK_EQ(get(r, kSxyp), 5u);
}

// IRGB sets IR1-3 to each 5-bit field times 80h; IRGB and ORGB read IR1-3 / 80h, saturated
// to 0-1Fh with no flags; ORGB is read only.
void check_irgb_orgb() {
    GteRegs r{};
    gte_write(r, kIrgb, 0x0000855F);  // R = 1Fh, G = 0Ah, B = 01h; bit 15 ignored
    CHECK_EQ(get(r, kIr1), 0xF80u);
    CHECK_EQ(get(r, kIr2), 0x500u);
    CHECK_EQ(get(r, kIr3), 0x080u);
    CHECK_EQ(get(r, kIrgb), 0x55Fu);
    CHECK_EQ(get(r, kOrgb), 0x55Fu);
    gte_write(r, kIr1, 0xFFFFFFFF);  // -1 -> 0
    gte_write(r, kIr2, 0x1000);      // 20h -> 1Fh
    gte_write(r, kIr3, 0x0F7F);      // 1Eh
    CHECK_EQ(get(r, kOrgb), 0x7BE0u);  // 0 | 1Fh << 5 | 1Eh << 10
    CHECK_EQ(get(r, kIrgb), 0x7BE0u);
    gte_write(r, kOrgb, 0x1234);
    CHECK_EQ(get(r, kOrgb), 0x7BE0u);
    CHECK_EQ(get(r, kIr1), 0xFFFFFFFFu);
    CHECK_EQ(get(r, kFlag), 0u);
}

// LZCR counts LZCS's leading zeroes, or leading ones when it's negative: 1-32. Read only.
void check_lzcs_lzcr() {
    GteRegs r{};
    const std::pair<uint32_t, uint32_t> cases[] = {
        {0, 32}, {0xFFFFFFFF, 32}, {1, 31}, {0x80000000, 1}, {0x7FFFFFFF, 1}, {0x00012345, 15}, {0xFFF00000, 12},
    };
    for (auto [s, count] : cases) {
        gte_write(r, kLzcs, s);
        CHECK_EQ(get(r, kLzcs), s);
        CHECK_EQ(get(r, kLzcr), count);
    }
    gte_write(r, kLzcr, 5);
    CHECK_EQ(get(r, kLzcr), 12u);
}

// FLAG: bits 30-12 writable, bit 31 the OR of bits 30-23 and 18-13.
void check_flag_register() {
    GteRegs r{};
    gte_write(r, kFlag, 0xFFFFFFFF);
    CHECK_EQ(get(r, kFlag), 0xFFFFF000u);
    gte_write(r, kFlag, 0x00400000);  // IR3 (bit 22) isn't an error bit
    CHECK_EQ(get(r, kFlag), 0x00400000u);
    gte_write(r, kFlag, 0x00001000);  // nor IR0 (bit 12)
    CHECK_EQ(get(r, kFlag), 0x00001000u);
    gte_write(r, kFlag, 0x00380000);  // nor the color FIFO (21-19)
    CHECK_EQ(get(r, kFlag), 0x00380000u);
    gte_write(r, kFlag, 0x00002000);  // SY2 (bit 13) is
    CHECK_EQ(get(r, kFlag), 0x80002000u);
    gte_write(r, kFlag, 0x00800000);  // and IR2 (bit 23)
    CHECK_EQ(get(r, kFlag), 0x80800000u);
    gte_write(r, kFlag, 0x00000FFF);
    CHECK_EQ(get(r, kFlag), 0u);
}

// ----- Division -----

// The table from psx-spx's formula matches its printed entries.
void check_unr_table() {
    const std::pair<uint32_t, uint32_t> entries[] = {
        {0x00, 0xFF}, {0x01, 0xFD}, {0x09, 0xEE}, {0x0F, 0xE3}, {0x40, 0x99}, {0x76, 0x5D}, {0x77, 0x5D},
        {0x80, 0x54}, {0xC0, 0x24}, {0xF4, 0x05}, {0xFD, 0x01}, {0xFE, 0x00}, {0xFF, 0x00}, {0x100, 0x00},
    };
    for (auto [i, v] : entries) CHECK_EQ(static_cast<uint32_t>(gte_unr(i)), v);
}

void check_divide() {
    bool over = false;
    CHECK_EQ(gte_divide(1000, 2000, &over), 0x8000u);  // H/SZ3 * 10000h
    CHECK_EQ(gte_divide(1000, 1000, &over), 0x10000u);
    CHECK_EQ(gte_divide(1000, 4000, &over), 0x4000u);
    CHECK_EQ(gte_divide(0, 1, &over), 0u);
    CHECK_EQ(gte_divide(1, 1, &over), 0x10000u);  // psx-spx: NNNNh/0001h, d = 20000h
    // 2/3: n = 8000h, d = 87381 after the two UNR steps; (n*d + 8000h) >> 16 rounds 43690.5 up.
    CHECK_EQ(gte_divide(2, 3, &over), 43691u);
    // psx-spx: FE3Fh/7F20h makes 20000h, saturated to 1FFFFh without the overflow flag.
    CHECK_EQ(gte_divide(0xFE3F, 0x7F20, &over), 0x1FFFFu);
    CHECK(!over);
    CHECK_EQ(gte_divide(100, 50, &over), 0x1FFFFu);  // H >= SZ3*2
    CHECK(over);
    over = false;
    CHECK_EQ(gte_divide(5, 0, &over), 0x1FFFFu);
    CHECK(over);
    over = false;
    CHECK_EQ(gte_divide(0x10001, 0x10001, &over), 0x10000u);  // 16-bit inputs: 1/1
    CHECK(!over);
}

// ----- Coordinate commands -----

// RTPS with sf=1: identity RT, TR = (10, -20, 1000), V0 = (100, 50, 1000), H = 1000.
void check_rtps() {
    GteRegs r{};
    identity(r);
    r[kTr] = 10;
    r[kTr + 1] = static_cast<uint32_t>(-20);
    r[kTr + 2] = 1000;
    r[0] = xy(100, 50);
    r[kVz0] = 1000;
    r[kH] = 1000;
    r[kOfx] = 160 << 16;
    r[kOfy] = 120 << 16;
    r[kDqa] = 0x100;
    r[kDqb] = 0x00800000;
    r[kSz0] = 1; r[kSz1] = 2; r[kSz2] = 3; r[kSz3] = 4;
    r[kSxy0] = 0x11; r[kSxy1] = 0x22; r[kSxy2] = 0x33;
    r[kFlag] = 0xFFFFF000;  // cleared by the command
    run(r, kRtps);
    CHECK_EQ(get(r, kMac1), 110u);   // 10 + 100
    CHECK_EQ(get(r, kMac2), 30u);    // -20 + 50
    CHECK_EQ(get(r, kMac3), 2000u);  // 1000 + 1000
    CHECK_EQ(get(r, kIr1), 110u);
    CHECK_EQ(get(r, kIr2), 30u);
    CHECK_EQ(get(r, kIr3), 2000u);
    CHECK_EQ(get(r, kSz0), 2u);
    CHECK_EQ(get(r, kSz1), 3u);
    CHECK_EQ(get(r, kSz2), 4u);
    CHECK_EQ(get(r, kSz3), 2000u);
    CHECK_EQ(get(r, kSxy0), 0x22u);
    CHECK_EQ(get(r, kSxy1), 0x33u);
    // H/SZ3 = 8000h: SX = (8000h*110 + A00000h) >> 16 = 215, SY = (8000h*30 + 780000h) >> 16 = 135.
    CHECK_EQ(get(r, kSxy2), xy(215, 135));
    // MAC0 = 8000h*100h + 800000h = 1000000h, IR0 = MAC0 >> 12 = 1000h (the top of its range).
    CHECK_EQ(get(r, kMac0), 0x01000000u);
    CHECK_EQ(get(r, kIr0), 0x1000u);
    CHECK_EQ(get(r, kFlag), 0u);
}

void check_rtps_flags() {
    // Too near (SZ3 = 100 <= H/2): the division saturates and sets bit 17; SX2, SY2, MAC0 and
    // IR0 saturate too. V0 = (1000, -1000, 100), DQA = 7FFFh.
    GteRegs r{};
    identity(r);
    r[0] = xy(1000, -1000);
    r[kVz0] = 100;
    r[kH] = 1000;
    r[kDqa] = 0x7FFF;
    run(r, kRtps | kSf);
    CHECK_EQ(get(r, kIr1), 1000u);
    CHECK_EQ(get(r, kIr2), static_cast<uint32_t>(-1000));
    CHECK_EQ(get(r, kSz3), 100u);
    // SX: 1FFFFh*1000 >> 16 = 1999 -> 3FFh; SY: -1FFFFh*1000 >> 16 = -2000 -> -400h.
    CHECK_EQ(get(r, kSxy2), xy(0x3FF, -0x400));
    CHECK_EQ(get(r, kMac0), 0xFFFD8001u);  // 1FFFFh*7FFFh, over 31 bits
    CHECK_EQ(get(r, kIr0), 0x1000u);
    CHECK_EQ(get(r, kFlag), 0x80037000u);  // 31, 17, 16, 14, 13, 12

    // Behind the camera with lm=1: V0 = (-5, 7, -100). IR1 saturates to 0 (bit 24); IR3 is
    // stored as 0 but its flag acts as if lm=0 (-100 fits, no bit 22); SZ3 saturates to 0 (bit
    // 18) and the division overflows. MAC0 = 1FFFFh*-8000h + 80000000h is under 31 bits (bit
    // 15) and IR0 saturates to 0 (bit 12).
    GteRegs s{};
    identity(s);
    s[0] = xy(-5, 7);
    s[kVz0] = static_cast<uint32_t>(-100);
    s[kH] = 1000;
    s[kDqa] = 0x8000;
    s[kDqb] = 0x80000000;
    run(s, kRtps | kSf | kLm);
    CHECK_EQ(get(s, kMac1), static_cast<uint32_t>(-5));
    CHECK_EQ(get(s, kMac3), static_cast<uint32_t>(-100));
    CHECK_EQ(get(s, kIr1), 0u);
    CHECK_EQ(get(s, kIr2), 7u);
    CHECK_EQ(get(s, kIr3), 0u);
    CHECK_EQ(get(s, kSz3), 0u);
    CHECK_EQ(get(s, kSxy2), xy(0, 13));  // 1FFFFh*7 >> 16
    CHECK_EQ(get(s, kMac0), 0x80008000u);
    CHECK_EQ(get(s, kIr0), 0u);
    CHECK_EQ(get(s, kFlag), 0x81069000u);  // 31, 24, 18, 17, 15, 12

    // sf=0: IR3's flag looks at MAC3 SAR 12. MAC3 = 1000h*7FFFh: IR3 saturates to 7FFFh, but
    // 7FFFh fits, so no bit 22.
    GteRegs t{};
    identity(t);
    t[kVz0] = 0x7FFF;
    run(t, kRtps & ~kSf);
    CHECK_EQ(get(t, kMac3), 0x07FFF000u);
    CHECK_EQ(get(t, kIr3), 0x7FFFu);
    CHECK_EQ(get(t, kSz3), 0x7FFFu);
    CHECK_EQ(get(t, kFlag), 0u);
    // TRZ = 8000h: MAC3 SAR 12 = 8000h is out of range, so bit 22 (not an error bit).
    GteRegs u{};
    identity(u);
    u[kTr + 2] = 0x8000;
    run(u, kRtps & ~kSf);
    CHECK_EQ(get(u, kIr3), 0x7FFFu);
    CHECK_EQ(get(u, kSz3), 0x8000u);
    CHECK_EQ(get(u, kFlag), 0x00400000u);
    // SZ3 over FFFFh: TRZ = 10000h saturates SZ3 (bit 18).
    GteRegs v{};
    identity(v);
    v[kTr + 2] = 0x10000;
    v[kH] = 1;
    run(v, kRtps | kSf);
    CHECK_EQ(get(v, kSz3), 0xFFFFu);
    CHECK_EQ(get(v, kFlag), 0x80440000u);  // 31, 22 (IR3 = 10000h), 18
}

// RTPT: V0-V2 in turn; IR0 from the last vertex only (ADR 0015). DQA = 200h would saturate
// IR0 on V0 (10000h*200h >> 12 = 2000h) but not on V2.
void check_rtpt() {
    GteRegs r{};
    identity(r);
    r[0] = xy(100, 0);
    r[1] = 1000;
    r[2] = xy(0, -50);
    r[3] = 2000;
    r[4] = xy(40, 40);
    r[5] = 4000;
    r[kH] = 1000;
    r[kDqa] = 0x200;
    r[kSz0] = 4; r[kSz1] = 5; r[kSz2] = 6; r[kSz3] = 7;
    run(r, kRtpt);
    CHECK_EQ(get(r, kSxy0), xy(100, 0));   // H/SZ = 10000h
    CHECK_EQ(get(r, kSxy1), xy(0, -25));   // 8000h*-50 >> 16
    CHECK_EQ(get(r, kSxy2), xy(10, 10));   // 4000h*40 >> 16
    CHECK_EQ(get(r, kSz0), 7u);
    CHECK_EQ(get(r, kSz1), 1000u);
    CHECK_EQ(get(r, kSz2), 2000u);
    CHECK_EQ(get(r, kSz3), 4000u);
    CHECK_EQ(get(r, kIr1), 40u);
    CHECK_EQ(get(r, kIr3), 4000u);
    CHECK_EQ(get(r, kMac0), 0x800000u);  // 4000h*200h
    CHECK_EQ(get(r, kIr0), 0x800u);
    CHECK_EQ(get(r, kFlag), 0u);
}

// NCLIP: (SX1-SX0)*(SY2-SY0) - (SX2-SX0)*(SY1-SY0), its sign the winding.
void check_nclip() {
    GteRegs r{};
    r[kSxy0] = xy(-1, -1);
    r[kSxy1] = xy(9, -1);
    r[kSxy2] = xy(-1, 9);
    run(r, kNclip);
    CHECK_EQ(get(r, kMac0), 100u);
    CHECK_EQ(get(r, kFlag), 0u);
    std::swap(r[kSxy1], r[kSxy2]);
    run(r, kNclip);
    CHECK_EQ(get(r, kMac0), static_cast<uint32_t>(-100));
    // The largest triangle: FFFFh*FFFFh is over 31 bits.
    r[kSxy0] = xy(-0x8000, -0x8000);
    r[kSxy1] = xy(0x7FFF, -0x8000);
    r[kSxy2] = xy(-0x8000, 0x7FFF);
    run(r, kNclip);
    CHECK_EQ(get(r, kMac0), 0xFFFE0001u);
    CHECK_EQ(get(r, kFlag), 0x80010000u);
    std::swap(r[kSxy1], r[kSxy2]);
    run(r, kNclip);
    CHECK_EQ(get(r, kMac0), 0x0001FFFFu);
    CHECK_EQ(get(r, kFlag), 0x80008000u);
}

void check_avsz() {
    GteRegs r{};
    r[kZsf3] = 0x155;
    r[kSz0] = 0xFFFF;  // AVSZ3 leaves SZ0 out
    r[kSz1] = 100; r[kSz2] = 200; r[kSz3] = 300;
    r[kFlag] = 0xFFFFF000;
    run(r, kAvsz3);
    CHECK_EQ(get(r, kMac0), 204600u);  // 155h*600
    CHECK_EQ(get(r, kOtz), 49u);       // 204600 >> 12
    CHECK_EQ(get(r, kFlag), 0u);
    r[kZsf3] = 0xFFFF;  // -1: OTZ saturates to 0
    run(r, kAvsz3);
    CHECK_EQ(get(r, kMac0), static_cast<uint32_t>(-600));
    CHECK_EQ(get(r, kOtz), 0u);
    CHECK_EQ(get(r, kFlag), 0x80040000u);

    GteRegs s{};
    s[kZsf4] = 0x100;
    s[kSz0] = 0xFFFF; s[kSz1] = 0xFFFF; s[kSz2] = 0xFFFF; s[kSz3] = 0xFFFF;
    run(s, kAvsz4);
    CHECK_EQ(get(s, kOtz), 0x3FFFu);  // 4*FFFFh*100h >> 12
    CHECK_EQ(get(s, kFlag), 0u);
    s[kZsf4] = 0x7FFF;  // 3FFFCh*7FFFh = 1FFFA0004h: MAC0 over 31 bits, OTZ saturated
    run(s, kAvsz4);
    CHECK_EQ(get(s, kMac0), 0xFFFA0004u);
    CHECK_EQ(get(s, kOtz), 0xFFFFu);
    CHECK_EQ(get(s, kFlag), 0x80050000u);
}

// ----- General purpose commands -----

// MVMVA: light matrix, V1, BK, sf=1, lm=1.
void check_mvmva() {
    GteRegs r{};
    r[kLlm] = 0x08001000;      // L11 = 1000h, L12 = 800h
    r[kLlm + 1] = 0;           // L13, L21
    r[kLlm + 2] = 0x0000F000;  // L22 = -1000h, L23
    r[kLlm + 3] = 0x02000100;  // L31 = 100h, L32 = 200h
    r[kLlm + 4] = 0x0300;      // L33
    r[2] = xy(0x100, 0x200);
    r[3] = 0x300;
    r[kBk] = 1;
    r[kBk + 1] = static_cast<uint32_t>(-2);
    r[kBk + 2] = 3;
    r[0] = xy(0x7777, 0x7777);  // V0 isn't used
    run(r, mvmva(1, 1, 1) | kSf | kLm);
    CHECK_EQ(get(r, kMac1), 513u);                         // 1 + 100h + 100h
    CHECK_EQ(get(r, kMac2), static_cast<uint32_t>(-514));  // -2 - 200h
    CHECK_EQ(get(r, kMac3), 227u);                         // 3 + 10h + 40h + 90h
    CHECK_EQ(get(r, kIr1), 513u);
    CHECK_EQ(get(r, kIr2), 0u);  // lm=1
    CHECK_EQ(get(r, kIr3), 227u);
    CHECK_EQ(get(r, kFlag), 0x80800000u);
}

// mx=3: psx-spx's garbage matrix [-R*10h, R*10h, IR0; RT13 x3; RT22 x3], v=3 (IR), cv=3 (none).
void check_mvmva_garbage_matrix() {
    GteRegs r{};
    r[kRgbc] = 0xFFFFFF02;  // R = 2
    r[kIr0] = 5;
    r[kRt + 1] = 3;         // RT13
    r[kRt + 2] = 0xFFFF;    // RT22 = -1
    r[kIr1] = 1; r[kIr2] = 2; r[kIr3] = 3;
    r[kTr] = 1000;          // not added (cv=3)
    run(r, mvmva(3, 3, 3));
    CHECK_EQ(get(r, kMac1), 47u);  // -20h*1 + 20h*2 + 5*3
    CHECK_EQ(get(r, kMac2), 18u);  // 3*(1+2+3)
    CHECK_EQ(get(r, kMac3), static_cast<uint32_t>(-6));
    CHECK_EQ(get(r, kIr3), static_cast<uint32_t>(-6));
    CHECK_EQ(get(r, kFlag), 0u);
}

// cv=2 (far color): psx-spx's bug keeps only Mx12*Vx2 + Mx13*Vx3. The dropped first term
// (FC1*1000h + RT11*VX0) still sets its flags: IR1's here (ADR 0015).
void check_mvmva_far_color_bug() {
    GteRegs r{};
    r[kRt] = 0x10001000;      // RT11, RT12
    r[kRt + 1] = 0x1000;      // RT13
    r[kFc] = 0x10000;
    r[0] = xy(1, 2);
    r[1] = 3;
    run(r, mvmva(0, 0, 2) | kSf);
    CHECK_EQ(get(r, kMac1), 5u);  // (1000h*2 + 1000h*3) >> 12
    CHECK_EQ(get(r, kIr1), 5u);
    CHECK_EQ(get(r, kMac2), 0u);
    CHECK_EQ(get(r, kFlag), 0x81000000u);
}

// MAC1-3 hold 44 bits: each sum past them sets bits 30-25 and wraps (ADR 0015).
void check_mac_overflow() {
    GteRegs r{};
    r[kRt] = 0x7FFF;          // RT11
    r[kRt + 1] = 0x80000000;  // RT21 = -8000h
    r[kTr] = 0x7FFFFFFF;
    r[kTr + 1] = 0x80000000;
    r[0] = 0x7FFF;            // VX0
    run(r, mvmva(0, 0, 0) | kSf);
    // 7FFFFFFFh*1000h + 7FFFh*7FFFh = 8003FFEF001h, wrapped to -7FFC0010FFFh, SAR 12.
    CHECK_EQ(get(r, kMac1), 0x8003FFEFu);
    // -80000000h*1000h - 8000h*7FFFh = -8003FFF8000h, wrapped to 7FFC0008000h, SAR 12.
    CHECK_EQ(get(r, kMac2), 0x7FFC0008u);
    CHECK_EQ(get(r, kMac3), 0u);
    CHECK_EQ(get(r, kIr1), 0xFFFF8000u);
    CHECK_EQ(get(r, kIr2), 0x7FFFu);
    CHECK_EQ(get(r, kFlag), 0xC5800000u);  // 31, 30 (MAC1+), 26 (MAC2-), 24, 23

    // The other directions: MAC1 under (-8000h*7FFFh), MAC2 and MAC3 over (7FFFh*7FFFh).
    GteRegs s{};
    s[kRt] = 0x8000;          // RT11 = -8000h
    s[kRt + 1] = 0x7FFF0000;  // RT21 = 7FFFh
    s[kRt + 3] = 0x7FFF;      // RT31 = 7FFFh
    s[kTr] = 0x80000000;
    s[kTr + 1] = 0x7FFFFFFF;
    s[kTr + 2] = 0x7FFFFFFF;
    s[0] = 0x7FFF;
    run(s, mvmva(0, 0, 0) | kSf);
    CHECK_EQ(get(s, kMac1), 0x7FFC0008u);
    CHECK_EQ(get(s, kMac2), 0x8003FFEFu);
    CHECK_EQ(get(s, kMac3), 0x8003FFEFu);
    CHECK_EQ(get(s, kIr1), 0x7FFFu);
    CHECK_EQ(get(s, kIr3), 0xFFFF8000u);
    CHECK_EQ(get(s, kFlag), 0xB9C00000u);  // 31, 29 (MAC2+), 28 (MAC3+), 27 (MAC1-), 24, 23, 22
    // MAC3 under.
    GteRegs t{};
    t[kRt + 3] = 0x8000;      // RT31 = -8000h
    t[kTr + 2] = 0x80000000;
    t[0] = 0x7FFF;
    run(t, mvmva(0, 0, 0) | kSf);
    CHECK_EQ(get(t, kMac3), 0x7FFC0008u);
    CHECK_EQ(get(t, kIr3), 0x7FFFu);
    CHECK_EQ(get(t, kFlag), 0x82400000u);  // 31, 25 (MAC3-), 22
}

void check_sqr() {
    GteRegs r{};
    r[kIr1] = 0x1000;
    r[kIr2] = static_cast<uint32_t>(-0x2000);
    r[kIr3] = 0x7FFF;
    run(r, kSqr | kSf);
    CHECK_EQ(get(r, kMac1), 0x1000u);
    CHECK_EQ(get(r, kMac2), 0x4000u);
    CHECK_EQ(get(r, kMac3), 0x3FFF0u);  // 3FFF0001h >> 12
    CHECK_EQ(get(r, kIr2), 0x4000u);
    CHECK_EQ(get(r, kIr3), 0x7FFFu);
    CHECK_EQ(get(r, kFlag), 0x00400000u);
    GteRegs s{};
    s[kIr1] = 3;
    s[kIr2] = static_cast<uint32_t>(-4);
    s[kIr3] = 5;
    run(s, kSqr);
    CHECK_EQ(get(s, kMac1), 9u);
    CHECK_EQ(get(s, kIr2), 16u);
    CHECK_EQ(get(s, kIr3), 25u);
}

// OP: IR x D with D = (RT11, RT22, RT33).
void check_op() {
    GteRegs r{};
    r[kRt] = 0x1000;
    r[kRt + 2] = 0x2000;
    r[kRt + 4] = 0x4000;
    r[kIr1] = 0x100; r[kIr2] = 0x200; r[kIr3] = 0x300;
    run(r, kOp | kSf);
    // (300h*2000h - 200h*4000h, 100h*4000h - 300h*1000h, 200h*1000h - 100h*2000h) >> 12
    CHECK_EQ(get(r, kMac1), static_cast<uint32_t>(-0x200));
    CHECK_EQ(get(r, kMac2), 0x100u);
    CHECK_EQ(get(r, kMac3), 0u);
    CHECK_EQ(get(r, kIr1), static_cast<uint32_t>(-0x200));
    CHECK_EQ(get(r, kFlag), 0u);
    r[kIr1] = 0x100; r[kIr2] = 0x200; r[kIr3] = 0x300;
    run(r, kOp | kSf | kLm);
    CHECK_EQ(get(r, kMac1), static_cast<uint32_t>(-0x200));
    CHECK_EQ(get(r, kIr1), 0u);
    CHECK_EQ(get(r, kFlag), 0x81000000u);
}

// ----- Color commands -----

// LLM = identity, LCM = 0.5 on the diagonal, BK = (100h, 200h, 300h), FC = (100h, 200h, 300h),
// V0 = (800h, 400h, -200h), V1 = (0, 1000h, 0), V2 = (200h, 200h, 200h), RGBC = R 80h, G 40h,
// B 20h, CODE 30h, IR0 = 800h (0.5).
void lighting(GteRegs& r) {
    r[kLlm] = 0x1000; r[kLlm + 2] = 0x1000; r[kLlm + 4] = 0x1000;
    r[kLcm] = 0x800; r[kLcm + 2] = 0x800; r[kLcm + 4] = 0x800;
    r[kBk] = 0x100; r[kBk + 1] = 0x200; r[kBk + 2] = 0x300;
    r[kFc] = 0x100; r[kFc + 1] = 0x200; r[kFc + 2] = 0x300;
    r[0] = xy(0x800, 0x400);
    r[1] = static_cast<uint32_t>(-0x200);
    r[2] = xy(0, 0x1000);
    r[4] = xy(0x200, 0x200);
    r[5] = 0x200;
    r[kRgbc] = 0x30204080;
    r[kIr0] = 0x800;
}

// NCS: LLM*V0 = (800h, 400h, -200h), IR3 saturated to 0 by lm=1 (bit 22); then BK + LCM*IR =
// (100h+400h, 200h+200h, 300h+0).
void check_ncs() {
    GteRegs r{};
    lighting(r);
    r[kRgb1] = 0xAABBCCDD;
    r[kRgb2] = 0x11223344;
    run(r, kNcs);
    CHECK_EQ(get(r, kMac1), 0x500u);
    CHECK_EQ(get(r, kMac2), 0x400u);
    CHECK_EQ(get(r, kMac3), 0x300u);
    CHECK_EQ(get(r, kIr3), 0x300u);
    CHECK_EQ(get(r, kRgb0), 0xAABBCCDDu);
    CHECK_EQ(get(r, kRgb1), 0x11223344u);
    CHECK_EQ(get(r, kRgb2), 0x30304050u);  // MAC/16 with CODE
    CHECK_EQ(get(r, kFlag), 0x00400000u);
}

// NCCS: then [R*IR1, G*IR2, B*IR3] SHL 4 SAR 12 = (80h*500h, 40h*400h, 20h*300h) / 256.
void check_nccs() {
    GteRegs r{};
    lighting(r);
    run(r, kNccs);
    CHECK_EQ(get(r, kMac1), 0x280u);
    CHECK_EQ(get(r, kMac2), 0x100u);
    CHECK_EQ(get(r, kMac3), 0x60u);
    CHECK_EQ(get(r, kIr1), 0x280u);
    CHECK_EQ(get(r, kRgb2), 0x30061028u);
    CHECK_EQ(get(r, kFlag), 0x00400000u);
}

// NCDS: then toward FC by IR0. IR = FC - MAC = (-180h, 100h, 2A0h), saturated as if lm=0;
// MAC = IR*IR0 + MAC = (1C0h, 180h, 1B0h) after the shift.
void check_ncds() {
    GteRegs r{};
    lighting(r);
    run(r, kNcds);
    CHECK_EQ(get(r, kMac1), 0x1C0u);
    CHECK_EQ(get(r, kMac2), 0x180u);
    CHECK_EQ(get(r, kMac3), 0x1B0u);
    CHECK_EQ(get(r, kIr1), 0x1C0u);
    CHECK_EQ(get(r, kRgb2), 0x301B181Cu);
    CHECK_EQ(get(r, kFlag), 0x00400000u);
}

// The triple forms repeat for V0, V1, V2. After LCM: V0 (500h, 400h, 300h), V1 (100h, A00h,
// 300h), V2 (200h, 300h, 400h).
void check_nct_ncct_ncdt() {
    GteRegs r{};
    lighting(r);
    run(r, kNct);
    CHECK_EQ(get(r, kRgb0), 0x30304050u);
    CHECK_EQ(get(r, kRgb1), 0x3030A010u);
    CHECK_EQ(get(r, kRgb2), 0x30403020u);
    CHECK_EQ(get(r, kMac1), 0x200u);
    CHECK_EQ(get(r, kMac3), 0x400u);
    CHECK_EQ(get(r, kFlag), 0x00400000u);

    GteRegs s{};
    lighting(s);  // times the color / 256: (280h, 100h, 60h), (80h, 280h, 60h), (100h, C0h, 80h)
    run(s, kNcct);
    CHECK_EQ(get(s, kRgb0), 0x30061028u);
    CHECK_EQ(get(s, kRgb1), 0x30062808u);
    CHECK_EQ(get(s, kRgb2), 0x30080C10u);
    CHECK_EQ(get(s, kMac1), 0x100u);
    CHECK_EQ(get(s, kMac2), 0xC0u);
    CHECK_EQ(get(s, kFlag), 0x00400000u);

    GteRegs t{};
    lighting(t);  // then halfway to FC: (MAC + FC) / 2
    run(t, kNcdt);
    CHECK_EQ(get(t, kRgb0), 0x301B181Cu);
    CHECK_EQ(get(t, kRgb1), 0x301B240Cu);
    CHECK_EQ(get(t, kRgb2), 0x301C1610u);
    CHECK_EQ(get(t, kMac2), 0x160u);
    CHECK_EQ(get(t, kFlag), 0x00400000u);
}

// CC and CDP start from IR = (1000h, 800h, 400h): BK + LCM*IR = (900h, 600h, 500h), times the
// color / 256 = (480h, 180h, A0h).
void check_cc_cdp() {
    GteRegs r{};
    lighting(r);
    r[kIr1] = 0x1000; r[kIr2] = 0x800; r[kIr3] = 0x400;
    run(r, kCc);
    CHECK_EQ(get(r, kMac1), 0x480u);
    CHECK_EQ(get(r, kMac2), 0x180u);
    CHECK_EQ(get(r, kMac3), 0xA0u);
    CHECK_EQ(get(r, kRgb2), 0x300A1848u);
    CHECK_EQ(get(r, kFlag), 0u);

    GteRegs s{};
    lighting(s);  // CDP: IR = FC - MAC = (-380h, 80h, 260h), MAC = (2C0h, 1C0h, 1D0h)
    s[kIr1] = 0x1000; s[kIr2] = 0x800; s[kIr3] = 0x400;
    run(s, kCdp);
    CHECK_EQ(get(s, kMac1), 0x2C0u);
    CHECK_EQ(get(s, kMac2), 0x1C0u);
    CHECK_EQ(get(s, kMac3), 0x1D0u);
    CHECK_EQ(get(s, kRgb2), 0x301D1C2Cu);
    CHECK_EQ(get(s, kFlag), 0u);
}

// DCPL: [R*IR1, G*IR2, B*IR3] SHL 4 = (800000h, 200000h, 80000h) from IR = (1000h, 800h,
// 400h); IR = FC - MAC = (-700h, 0, 280h); MAC = (480h, 200h, 1C0h).
void check_dcpl() {
    GteRegs r{};
    lighting(r);
    r[kIr1] = 0x1000; r[kIr2] = 0x800; r[kIr3] = 0x400;
    run(r, kDcpl);
    CHECK_EQ(get(r, kMac1), 0x480u);
    CHECK_EQ(get(r, kMac2), 0x200u);
    CHECK_EQ(get(r, kMac3), 0x1C0u);
    CHECK_EQ(get(r, kIr2), 0x200u);
    CHECK_EQ(get(r, kRgb2), 0x301C2048u);
    CHECK_EQ(get(r, kFlag), 0u);
}

// DPCS: [R,G,B] SHL 16 = (800000h, 400000h, 200000h); IR = (-700h, -200h, 100h);
// MAC = (480h, 300h, 280h).
void check_dpcs() {
    GteRegs r{};
    lighting(r);
    run(r, kDpcs);
    CHECK_EQ(get(r, kMac1), 0x480u);
    CHECK_EQ(get(r, kMac2), 0x300u);
    CHECK_EQ(get(r, kMac3), 0x280u);
    CHECK_EQ(get(r, kRgb2), 0x30283048u);
    CHECK_EQ(get(r, kFlag), 0u);
}

// DPCT reads RGB0 three times as the FIFO moves on; FC = 0 and IR0 = 0.5 halve each color.
void check_dpct() {
    GteRegs r{};
    lighting(r);
    r[kFc] = 0; r[kFc + 1] = 0; r[kFc + 2] = 0;
    r[kRgb0] = 0x11223344;
    r[kRgb1] = 0x55667788;
    r[kRgb2] = 0x99AABBCC;
    run(r, kDpct);
    CHECK_EQ(get(r, kRgb0), 0x30111922u);
    CHECK_EQ(get(r, kRgb1), 0x30333B44u);
    CHECK_EQ(get(r, kRgb2), 0x30555D66u);
    CHECK_EQ(get(r, kMac1), 0x660u);  // CCh SHL 16 / 2 SAR 12
    CHECK_EQ(get(r, kMac2), 0x5D8u);
    CHECK_EQ(get(r, kMac3), 0x550u);
    CHECK_EQ(get(r, kFlag), 0u);
}

// INTPL: IR SHL 12 toward FC = (200h, 0, 300h) by 0.5: IR = (100h, -200h, 0), MAC =
// (180h, 100h, 300h).
void check_intpl() {
    GteRegs r{};
    lighting(r);
    r[kFc] = 0x200; r[kFc + 1] = 0; r[kFc + 2] = 0x300;
    r[kIr1] = 0x100; r[kIr2] = 0x200; r[kIr3] = 0x300;
    run(r, kIntpl);
    CHECK_EQ(get(r, kMac1), 0x180u);
    CHECK_EQ(get(r, kMac2), 0x100u);
    CHECK_EQ(get(r, kMac3), 0x300u);
    CHECK_EQ(get(r, kRgb2), 0x30301018u);
    CHECK_EQ(get(r, kFlag), 0u);
}

// GPF: IR*IR0 SAR 12 with IR0 = 1.0; the color FIFO saturates to 0-FFh (bits 21-19, not
// errors).
void check_gpf() {
    GteRegs r{};
    lighting(r);
    r[kIr0] = 0x1000;
    r[kIr1] = 0x7FFF;
    r[kIr2] = static_cast<uint32_t>(-0x10);
    r[kIr3] = 0x100;
    r[kMac1] = 0x12345;  // GPF starts from 0
    run(r, kGpf | kSf);
    CHECK_EQ(get(r, kMac1), 0x7FFFu);
    CHECK_EQ(get(r, kMac2), static_cast<uint32_t>(-0x10));
    CHECK_EQ(get(r, kIr2), static_cast<uint32_t>(-0x10));  // lm=0
    CHECK_EQ(get(r, kRgb2), 0x301000FFu);
    CHECK_EQ(get(r, kFlag), 0x00300000u);
}

// GPL: (MAC SHL 12 + IR*IR0) SAR 12 = MAC + IR/2.
void check_gpl() {
    GteRegs r{};
    lighting(r);
    r[kMac1] = 1; r[kMac2] = 2; r[kMac3] = 3;
    r[kIr1] = 0x100; r[kIr2] = 0x200;
    r[kIr3] = static_cast<uint32_t>(-0x300);
    run(r, kGpl | kSf);
    CHECK_EQ(get(r, kMac1), 0x81u);
    CHECK_EQ(get(r, kMac2), 0x102u);
    CHECK_EQ(get(r, kMac3), static_cast<uint32_t>(-0x17D));
    CHECK_EQ(get(r, kRgb2), 0x30001008u);  // B saturated to 0
    CHECK_EQ(get(r, kFlag), 0x00080000u);
}

// ----- Through the interpreter -----

constexpr uint32_t kCode = 0x80001000, kData = 0x80002000;
constexpr uint32_t nop = 0;
constexpr uint32_t addu(uint32_t rd, uint32_t rs, uint32_t rt) { return rs << 21 | rt << 16 | rd << 11 | 0x21; }
constexpr uint32_t mfc2(uint32_t rt, uint32_t rd) { return 0x48000000 | rt << 16 | rd << 11; }
constexpr uint32_t cfc2(uint32_t rt, uint32_t rd) { return 0x48400000 | rt << 16 | rd << 11; }
constexpr uint32_t mtc2(uint32_t rt, uint32_t rd) { return 0x48800000 | rt << 16 | rd << 11; }
constexpr uint32_t ctc2(uint32_t rt, uint32_t rd) { return 0x48C00000 | rt << 16 | rd << 11; }
constexpr uint32_t lwc2(uint32_t rt, uint32_t off, uint32_t base) { return 0xC8000000 | base << 21 | rt << 16 | off; }
constexpr uint32_t swc2(uint32_t rt, uint32_t off, uint32_t base) { return 0xE8000000 | base << 21 | rt << 16 | off; }
constexpr uint32_t gte(uint32_t imm25) { return 0x4A000000 | imm25; }

struct Machine {
    Bus bus;
    Interpreter cpu{bus};
    CpuState& s = cpu.state();

    explicit Machine(std::initializer_list<uint32_t> code, uint32_t sr = kSrCu0 << 2) {
        put(kCode, code);
        s.pc = kCode;
        s.next_pc = kCode + 4;
        s.cop0[kSr] = sr;
    }
    void put(uint32_t addr, std::initializer_list<uint32_t> words) {
        for (uint32_t w : words) {
            CHECK(bus.write32(addr, w));
            addr += 4;
        }
    }
    uint32_t word(uint32_t addr) {
        uint32_t v = 0;
        CHECK(bus.read32(addr, &v));
        return v;
    }
};

// MTC2 and CTC2 go through the register rules; MFC2 and CFC2 land one instruction late.
void check_moves() {
    Machine m({mtc2(1, kIrgb), mfc2(2, kIr1), addu(3, 2, 0), addu(4, 2, 0),
               ctc2(5, kH - 32), cfc2(6, kH - 32), nop, addu(7, 6, 0), mfc2(8, kVz0), nop});
    m.s.gpr[1] = 0x1F;
    m.s.gpr[5] = 0x8000;
    m.s.gte[kVz0] = 0x0000FFFE;
    m.cpu.run(10);
    CHECK_EQ(m.s.gpr[8], 0xFFFFFFFEu);  // VZ0 sign-extended
    CHECK_EQ(m.s.gpr[3], 0u);      // the load delay
    CHECK_EQ(m.s.gpr[4], 0xF80u);  // IR1 from IRGB
    CHECK_EQ(m.s.gpr[7], 0xFFFF8000u);
    CHECK_EQ(m.cpu.exceptions(), 0u);
}

// LWC2 to SXYP pushes the FIFO; SWC2 stores what MFC2 would read.
void check_lwc2_swc2() {
    Machine m({lwc2(kSxyp, 0, 1), lwc2(kSxyp, 4, 1), swc2(kSxy1, 8, 1), swc2(kSxyp, 12, 1), swc2(kVz0, 16, 1)});
    m.put(kData, {0xAAAA0001, 0xBBBB0002});
    m.s.gpr[1] = kData;
    m.s.gte[kVz0] = 0x0000FFFE;
    m.cpu.run(5);
    CHECK_EQ(m.s.gte[kSxy0], 0u);
    CHECK_EQ(m.word(kData + 8), 0xAAAA0001u);
    CHECK_EQ(m.word(kData + 12), 0xBBBB0002u);
    CHECK_EQ(m.word(kData + 16), 0xFFFFFFFEu);
}

// A command word runs the command; without SR.CU2 it raises CpU and doesn't.
void check_command_word() {
    Machine m({gte(kAvsz3)});
    m.s.gte[kZsf3] = 0x1000;
    m.s.gte[kSz1] = 1; m.s.gte[kSz2] = 2; m.s.gte[kSz3] = 3;
    m.cpu.run(1);
    CHECK_EQ(m.s.gte[kOtz], 6u);
    CHECK_EQ(m.cpu.exceptions(), 0u);
    Machine n({gte(kAvsz3)}, 0);
    n.s.gte[kZsf3] = 0x1000;
    n.s.gte[kSz1] = 1;
    n.cpu.run(1);
    CHECK_EQ(n.s.gte[kOtz], 0u);
    CHECK_EQ(n.s.cop0[kCause] >> 2 & 0x1F, static_cast<uint32_t>(Exc::CpU));
}

// psx-spx: an interrupt taken at a GTE command still runs it, and EPC points at it.
void check_interrupt_at_command() {
    Machine m({gte(kAvsz3), nop}, kSrCu0 << 2 | kSrIec | 1u << 10);
    m.s.gte[kZsf3] = 0x1000;
    m.s.gte[kSz1] = 4;
    m.cpu.set_interrupt(true);
    m.cpu.run(1);
    CHECK_EQ(m.s.cop0[kCause] >> 2 & 0x1F, static_cast<uint32_t>(Exc::Int));
    CHECK_EQ(m.s.cop0[kEpc], kCode);
    CHECK_EQ(m.s.gte[kOtz], 4u);
    // Any other instruction there waits for the return.
    Machine n({mtc2(1, kSz1), nop}, kSrCu0 << 2 | kSrIec | 1u << 10);
    n.s.gpr[1] = 9;
    n.cpu.set_interrupt(true);
    n.cpu.run(1);
    CHECK_EQ(n.s.gte[kSz1], 0u);
    // Nor from where a fetch would fail: the scratchpad holds data only.
    Machine p({nop}, kSrCu0 << 2 | kSrIec | 1u << 10);
    p.put(0x1F800000, {gte(kAvsz3)});
    p.s.pc = 0x1F800000;
    p.s.next_pc = 0x1F800004;
    p.s.gte[kZsf3] = 0x1000;
    p.s.gte[kSz1] = 4;
    p.cpu.set_interrupt(true);
    p.cpu.run(1);
    CHECK_EQ(p.s.cop0[kEpc], 0x1F800000u);
    CHECK_EQ(p.s.gte[kOtz], 0u);
}

}  // namespace

int main() {
    check_register_reads();
    check_sxy_fifo();
    check_irgb_orgb();
    check_lzcs_lzcr();
    check_flag_register();
    check_unr_table();
    check_divide();
    check_rtps();
    check_rtps_flags();
    check_rtpt();
    check_nclip();
    check_avsz();
    check_mvmva();
    check_mvmva_garbage_matrix();
    check_mvmva_far_color_bug();
    check_mac_overflow();
    check_sqr();
    check_op();
    check_ncs();
    check_nccs();
    check_ncds();
    check_nct_ncct_ncdt();
    check_cc_cdp();
    check_dcpl();
    check_dpcs();
    check_dpct();
    check_intpl();
    check_gpf();
    check_gpl();
    check_moves();
    check_lwc2_swc2();
    check_command_word();
    check_interrupt_at_command();
    return check_result();
}
