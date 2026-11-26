#include "gte/gte.h"

#include <algorithm>
#include <bit>
#include <climits>

// Where psx-spx is silent, our choices (ADR 0015): MAC1-3 are 44 bits inside a command, checked
// and wrapped after every sum; IR, SZ3, OTZ, SX2/SY2, IR0 and the color FIFO saturate from those
// 44-bit (or MAC0's 64-bit) values, not from the 32 bits MACn keep; psx-spx's divisions
// ("MAC1/16", "MAC0/10000h") are arithmetic shifts; RTPT works out IR0 for its last vertex
// only; MVMVA with cv=2 (far color) sets the flags of the term it drops, IR per lm.

namespace anqa::ps1 {
namespace {

// Register numbers (psx-spx "GTE Data Register Summary", "GTE Control Register Summary").
enum : uint32_t {
    kRgbc = 6, kOtz = 7, kIr0 = 8, kIr1 = 9, kSxy0 = 12, kSxy1 = 13, kSxy2 = 14, kSxyp = 15,
    kSz0 = 16, kRgb0 = 20, kRgb1 = 21, kRgb2 = 22, kMac0 = 24, kMac1 = 25, kIrgb = 28, kOrgb = 29,
    kLzcs = 30, kLzcr = 31,
    kRt = 32, kTr = 37, kLlm = 40, kBk = 45, kLcm = 48, kFc = 53, kOfx = 56, kOfy = 57, kH = 58,
    kDqa = 59, kDqb = 60, kZsf3 = 61, kZsf4 = 62, kFlag = 63,
};

// FLAG bits (psx-spx "GTE Saturation"); index 0-2 is MAC1-3, IR1-3 or R, G, B.
constexpr uint32_t kMacPos[3] = {1u << 30, 1u << 29, 1u << 28};
constexpr uint32_t kMacNeg[3] = {1u << 27, 1u << 26, 1u << 25};
constexpr uint32_t kIrSat[3] = {1u << 24, 1u << 23, 1u << 22};
constexpr uint32_t kColorSat[3] = {1u << 21, 1u << 20, 1u << 19};
constexpr uint32_t kSzSat = 1u << 18, kDivOverflow = 1u << 17, kMac0Pos = 1u << 16, kMac0Neg = 1u << 15;
constexpr uint32_t kSx2Sat = 1u << 14, kSy2Sat = 1u << 13, kIr0Sat = 1u << 12;
constexpr uint32_t kFlagError = 1u << 31, kFlagErrorBits = 0x7F87E000;  // bits 30-23 and 18-13
constexpr uint32_t kFlagWritable = 0x7FFFF000;

// psx-spx: unr_table[i] = max(0, (40000h/(i+100h)+1)/2 - 101h).
constexpr std::array<uint8_t, 0x101> make_unr() {
    std::array<uint8_t, 0x101> t{};
    for (int i = 0; i <= 0x100; ++i) t[i] = static_cast<uint8_t>(std::max(0, (0x40000 / (i + 0x100) + 1) / 2 - 0x101));
    return t;
}
constexpr auto kUnr = make_unr();

int32_t lo(uint32_t v) { return static_cast<int16_t>(v); }
int32_t hi(uint32_t v) { return static_cast<int16_t>(v >> 16); }
uint32_t with_error(uint32_t flag) { return flag | (flag & kFlagErrorBits ? kFlagError : 0); }

using Vec = std::array<int64_t, 3>;
using Matrix = std::array<int64_t, 9>;

// One command: the registers, its sf and lm bits, and the FLAG it builds.
struct Cmd {
    GteRegs& r;
    int shift;  // sf*12
    bool lm;
    uint32_t flag = 0;

    // psx-spx "Matrix Registers": element k is the low or high half of register base + k/2.
    Matrix matrix(uint32_t base) const {
        Matrix m{};
        for (uint32_t k = 0; k < 9; ++k) m[k] = k & 1 ? hi(r[base + k / 2]) : lo(r[base + k / 2]);
        return m;
    }
    Vec vector(uint32_t n) const {  // V0-V2, or 3 for [IR1,IR2,IR3]
        if (n == 3) return {lo(r[kIr1]), lo(r[kIr1 + 1]), lo(r[kIr1 + 2])};
        return {lo(r[2 * n]), hi(r[2 * n]), lo(r[2 * n + 1])};
    }
    Vec ir() const { return vector(3); }
    Vec words(uint32_t base) const {
        return {static_cast<int32_t>(r[base]), static_cast<int32_t>(r[base + 1]), static_cast<int32_t>(r[base + 2])};
    }
    Vec color(uint32_t reg) const { return {r[reg] & 0xFF, r[reg] >> 8 & 0xFF, r[reg] >> 16 & 0xFF}; }

    int64_t saturate(int64_t v, int64_t min, int64_t max, uint32_t bit) {
        if (v < min || v > max) flag |= bit;
        return std::clamp(v, min, max);
    }
    // MAC1-3 inside a command: 44 bits, flagged and wrapped after every sum.
    int64_t mac(int i, int64_t v) {
        if (v > (int64_t{1} << 43) - 1) flag |= kMacPos[i];
        if (v < -(int64_t{1} << 43)) flag |= kMacNeg[i];
        return static_cast<int64_t>(static_cast<uint64_t>(v) << 20) >> 20;
    }
    int64_t mac0(int64_t v) {
        if (v > INT32_MAX) flag |= kMac0Pos;
        if (v < INT32_MIN) flag |= kMac0Neg;
        r[kMac0] = static_cast<uint32_t>(v);
        return v;
    }
    void set_ir(int i, int64_t v, bool lm_) { r[kIr1 + i] = static_cast<uint32_t>(saturate(v, lm_ ? 0 : -0x8000, 0x7FFF, kIrSat[i])); }
    // [MAC1,MAC2,MAC3] = v SAR (sf*12), [IR1,IR2,IR3] = [MAC1,MAC2,MAC3].
    Vec store(Vec v) {
        for (int i = 0; i < 3; ++i) {
            v[i] >>= shift;
            r[kMac1 + i] = static_cast<uint32_t>(v[i]);
            set_ir(i, v[i], lm);
        }
        return v;
    }
    // T*1000h + M*V, row by row, before the shift. MVMVA's cv=2 drops each row's first sum
    // after it has set its flags.
    Vec transform(const Matrix& m, const Vec& v, const Vec& t, bool fc_bug = false) {
        Vec out{};
        for (int i = 0; i < 3; ++i) {
            int64_t s = mac(i, t[i] * 0x1000 + m[3 * i] * v[0]);
            if (fc_bug) {
                saturate(s >> shift, lm ? 0 : -0x8000, 0x7FFF, kIrSat[i]);
                s = 0;
            }
            s = mac(i, s + m[3 * i + 1] * v[1]);
            out[i] = mac(i, s + m[3 * i + 2] * v[2]);
        }
        return out;
    }
    // Color FIFO = [MAC1/16, MAC2/16, MAC3/16, CODE], the older entries moved down.
    void push_color(const Vec& v) {
        uint32_t c = r[kRgbc] & 0xFF000000;
        for (int i = 0; i < 3; ++i) c |= static_cast<uint32_t>(saturate(v[i] >> 4, 0, 0xFF, kColorSat[i])) << 8 * i;
        r[kRgb0] = r[kRgb1];
        r[kRgb1] = r[kRgb2];
        r[kRgb2] = c;
    }
    // psx-spx "Details on MAC+(FC-MAC)*IR0", on MAC before its shift; that IR is saturated as
    // if lm=0.
    Vec toward_far_color(const Vec& m) {
        const Vec fc = words(kFc);
        const int64_t ir0 = lo(r[kIr0]);
        Vec out{};
        for (int i = 0; i < 3; ++i) {
            set_ir(i, mac(i, fc[i] * 0x1000 - m[i]) >> shift, false);
            out[i] = mac(i, lo(r[kIr1 + i]) * ir0 + m[i]);
        }
        return out;
    }
    // [R*IR1, G*IR2, B*IR3] SHL 4.
    Vec color_times_ir() const {
        const Vec c = color(kRgbc), v = ir();
        return {c[0] * v[0] * 16, c[1] * v[1] * 16, c[2] * v[2] * 16};
    }
    // NCx's first two steps: (LLM*Vn) SAR sf*12, then (BK*1000h + LCM*IR) SAR sf*12.
    Vec light(uint32_t n) {
        store(transform(matrix(kLlm), vector(n), Vec{}));
        return store(transform(matrix(kLcm), ir(), words(kBk)));
    }

    // RTPS on vertex n; RTPT runs it on V0-V2 with `last` on V2.
    void rtp(uint32_t n, bool last) {
        const Vec v = transform(matrix(kRt), vector(n), words(kTr));
        // psx-spx: IR3 is stored per lm, but its flag is checked as if lm=0, on MAC3 SAR 12
        // whatever sf is.
        const uint32_t ir3_flag = flag & kIrSat[2];
        store(v);
        flag = (flag & ~kIrSat[2]) | ir3_flag;
        if (v[2] >> 12 < -0x8000 || v[2] >> 12 > 0x7FFF) flag |= kIrSat[2];

        const int64_t z = saturate(v[2] >> 12, 0, 0xFFFF, kSzSat);
        r[kSz0] = r[kSz0 + 1];
        r[kSz0 + 1] = r[kSz0 + 2];
        r[kSz0 + 2] = r[kSz0 + 3];
        r[kSz0 + 3] = static_cast<uint32_t>(z);
        bool overflow = false;
        const int64_t q = gte_divide(r[kH] & 0xFFFF, static_cast<uint32_t>(z), &overflow);
        if (overflow) flag |= kDivOverflow;
        const int64_t x = saturate(mac0(q * lo(r[kIr1]) + static_cast<int32_t>(r[kOfx])) >> 16, -0x400, 0x3FF, kSx2Sat);
        const int64_t y = saturate(mac0(q * lo(r[kIr1 + 1]) + static_cast<int32_t>(r[kOfy])) >> 16, -0x400, 0x3FF, kSy2Sat);
        r[kSxy0] = r[kSxy1];
        r[kSxy1] = r[kSxy2];
        r[kSxy2] = (static_cast<uint32_t>(x) & 0xFFFF) | static_cast<uint32_t>(y) << 16;
        if (last) {
            const int64_t dq = mac0(q * lo(r[kDqa]) + static_cast<int32_t>(r[kDqb]));
            r[kIr0] = static_cast<uint32_t>(saturate(dq >> 12, 0, 0x1000, kIr0Sat));
        }
    }
    void avsz(uint32_t zsf, uint32_t first) {
        int64_t sum = 0;
        for (uint32_t k = first; k < 4; ++k) sum += r[kSz0 + k] & 0xFFFF;
        r[kOtz] = static_cast<uint32_t>(saturate(mac0(lo(r[zsf]) * sum) >> 12, 0, 0xFFFF, kSzSat));
    }
    void depth_cue(uint32_t reg) {  // DPCS from RGBC, DPCT from RGB0
        const Vec c = color(reg);
        push_color(store(toward_far_color({c[0] << 16, c[1] << 16, c[2] << 16})));
    }
};

}  // namespace

uint8_t gte_unr(uint32_t i) { return i < kUnr.size() ? kUnr[i] : 0; }

// psx-spx "GTE Division Inaccuracy".
uint32_t gte_divide(uint32_t h, uint32_t sz3, bool* overflow) {
    h &= 0xFFFF;  // both are 16-bit registers
    sz3 &= 0xFFFF;
    if (h >= sz3 * 2) {
        *overflow = true;
        return 0x1FFFF;
    }
    const int z = std::countl_zero(static_cast<uint16_t>(sz3));
    const uint64_t n = uint64_t{h} << z;
    uint32_t d = sz3 << z;
    const uint32_t u = kUnr[(d - 0x7FC0) >> 7] + 0x101u;
    d = (0x2000080 - d * u) >> 8;
    d = (0x0000080 + d * u) >> 8;
    return static_cast<uint32_t>(std::min<uint64_t>(0x1FFFF, (n * d + 0x8000) >> 16));
}

uint32_t gte_read(const GteRegs& r, uint32_t reg) {
    switch (reg) {
        // Signed 16-bit registers read sign-extended; H too, though it's unsigned (psx-spx's bug).
        case 1: case 3: case 5: case kIr0: case kIr1: case kIr1 + 1: case kIr1 + 2:
        case kRt + 4: case kLlm + 4: case kLcm + 4: case kH: case kDqa: case kZsf3: case kZsf4:
            return static_cast<uint32_t>(lo(r[reg]));
        case kOtz: case kSz0: case kSz0 + 1: case kSz0 + 2: case kSz0 + 3: return r[reg] & 0xFFFF;
        case kSxyp: return r[kSxy2];
        case kIrgb:
        case kOrgb: {  // IR1-3 divided by 80h, saturated to 0-1Fh, no flags
            uint32_t v = 0;
            for (uint32_t i = 0; i < 3; ++i) v |= static_cast<uint32_t>(std::clamp(lo(r[kIr1 + i]) >> 7, 0, 0x1F)) << 5 * i;
            return v;
        }
        case kLzcr: {  // leading zeroes of a positive LZCS, leading ones of a negative one
            const uint32_t s = r[kLzcs];
            return static_cast<uint32_t>(std::countl_zero(s & 0x80000000 ? ~s : s));
        }
        default: return r[reg];
    }
}

void gte_write(GteRegs& r, uint32_t reg, uint32_t v) {
    switch (reg) {
        case kSxyp:  // moves the FIFO on
            r[kSxy0] = r[kSxy1];
            r[kSxy1] = r[kSxy2];
            r[kSxy2] = v;
            break;
        case kIrgb:
            r[kIrgb] = v;
            for (uint32_t i = 0; i < 3; ++i) r[kIr1 + i] = (v >> 5 * i & 0x1F) * 0x80;
            break;
        case kOrgb:
        case kLzcr: break;  // read only
        case kFlag: r[kFlag] = with_error(v & kFlagWritable); break;
        default: r[reg] = v; break;
    }
}

void gte_command(GteRegs& r, const Insn& in) {
    Cmd c{r, in.sf() ? 12 : 0, in.lm() != 0};
    switch (in.gte) {
        case GteCmd::None: return;
        case GteCmd::Rtps: c.rtp(0, true); break;
        case GteCmd::Rtpt: c.rtp(0, false); c.rtp(1, false); c.rtp(2, true); break;
        case GteCmd::Nclip: {
            const int64_t x0 = lo(r[kSxy0]), y0 = hi(r[kSxy0]), x1 = lo(r[kSxy1]), y1 = hi(r[kSxy1]);
            const int64_t x2 = lo(r[kSxy2]), y2 = hi(r[kSxy2]);
            c.mac0(x0 * y1 + x1 * y2 + x2 * y0 - x0 * y2 - x1 * y0 - x2 * y1);
            break;
        }
        case GteCmd::Avsz3: c.avsz(kZsf3, 1); break;
        case GteCmd::Avsz4: c.avsz(kZsf4, 0); break;
        case GteCmd::Mvmva: {
            Matrix m;
            if (in.mx() == 3) {  // psx-spx's garbage matrix
                const int64_t red = r[kRgbc] & 0xFF, rt13 = lo(r[kRt + 1]), rt22 = lo(r[kRt + 2]);
                m = {-red * 16, red * 16, lo(r[kIr0]), rt13, rt13, rt13, rt22, rt22, rt22};
            } else {
                m = c.matrix(kRt + 8 * in.mx());
            }
            const Vec t = in.cv() == 3 ? Vec{} : c.words(kTr + 8 * in.cv());
            c.store(c.transform(m, c.vector(in.v()), t, in.cv() == 2));
            break;
        }
        case GteCmd::Sqr: {
            const Vec v = c.ir();
            c.store({v[0] * v[0], v[1] * v[1], v[2] * v[2]});
            break;
        }
        case GteCmd::Op: {  // IR x [RT11, RT22, RT33]
            const Vec v = c.ir();
            const int64_t d1 = lo(r[kRt]), d2 = lo(r[kRt + 2]), d3 = lo(r[kRt + 4]);
            c.store({v[2] * d2 - v[1] * d3, v[0] * d3 - v[2] * d1, v[1] * d1 - v[0] * d2});
            break;
        }
        case GteCmd::Ncs: c.push_color(c.light(0)); break;
        case GteCmd::Nct: for (uint32_t n = 0; n < 3; ++n) c.push_color(c.light(n)); break;
        case GteCmd::Nccs: c.light(0); c.push_color(c.store(c.color_times_ir())); break;
        case GteCmd::Ncct:
            for (uint32_t n = 0; n < 3; ++n) {
                c.light(n);
                c.push_color(c.store(c.color_times_ir()));
            }
            break;
        case GteCmd::Ncds: c.light(0); c.push_color(c.store(c.toward_far_color(c.color_times_ir()))); break;
        case GteCmd::Ncdt:
            for (uint32_t n = 0; n < 3; ++n) {
                c.light(n);
                c.push_color(c.store(c.toward_far_color(c.color_times_ir())));
            }
            break;
        case GteCmd::Cc:
            c.store(c.transform(c.matrix(kLcm), c.ir(), c.words(kBk)));
            c.push_color(c.store(c.color_times_ir()));
            break;
        case GteCmd::Cdp:
            c.store(c.transform(c.matrix(kLcm), c.ir(), c.words(kBk)));
            c.push_color(c.store(c.toward_far_color(c.color_times_ir())));
            break;
        case GteCmd::Dcpl: c.push_color(c.store(c.toward_far_color(c.color_times_ir()))); break;
        case GteCmd::Dpcs: c.depth_cue(kRgbc); break;
        case GteCmd::Dpct: for (int n = 0; n < 3; ++n) c.depth_cue(kRgb0); break;
        case GteCmd::Intpl: {
            const Vec v = c.ir();
            c.push_color(c.store(c.toward_far_color({v[0] * 0x1000, v[1] * 0x1000, v[2] * 0x1000})));
            break;
        }
        case GteCmd::Gpf:
        case GteCmd::Gpl: {
            const Vec v = c.ir();
            const int64_t ir0 = lo(r[kIr0]);
            Vec m{};
            for (int i = 0; i < 3; ++i) {
                const int64_t base = in.gte == GteCmd::Gpl ? int64_t{static_cast<int32_t>(r[kMac1 + i])} * (int64_t{1} << c.shift) : 0;
                m[i] = c.mac(i, base + v[i] * ir0);
            }
            c.push_color(c.store(m));
            break;
        }
    }
    r[kFlag] = with_error(c.flag);
}

}  // namespace anqa::ps1
