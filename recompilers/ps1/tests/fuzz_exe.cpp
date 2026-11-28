// ps1_fuzz_exe <seed> <out.exe> (#91): a random PS-X EXE for the recompiler's differential
// test, the same for the same seed. ps1_system_test --recompiled runs it interpreted and
// recompiled and the two must end alike.
//
// The program: an exception handler copied to 80000080h (an interrupt is acknowledged and
// returns to EPC; an overflow, a misaligned access, syscall or break returns past the
// instruction), timer 2's IRQ every few hundred to few thousand cycles in most programs, SR
// with the GTE usable, random registers, then a loop over random blocks: ALU, multiply and
// divide, every load and store on a data area, the GTE's moves and commands, reads and writes
// of I_STAT, I_MASK and timer 2 (unmasking it can raise its IRQ inside the access), stores
// with the cache isolated, and blocks ending in forward branches, jumps, jal, bal or jalr to
// leaf subroutines, each with a random delay slot. Load delay hazards are made on purpose: a
// load the next instruction overwrites, a load before an I/O access, a load in a delay slot
// that the target's first instruction reads, and a load in a subroutine's return slot that
// the code after the call reads. DMA channel 6 finishes inside the write that starts it, so
// its IRQ comes there: in blocks, with a load in flight, and in return slots; and in half
// the programs it clears a word of the code just ahead at the end, which must then run as
// what it now is.
// Delay slots never raise exceptions, so the handler has no branch delay case for them (an
// interrupt there returns to the branch, as it should). Ends at crt0's halt word.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <vector>

namespace {

constexpr uint32_t kBase = 0x80010000, kData = 0x80100000;
// Never random destinations: a temporary, the loop counter, the handler's k0 and k1, the I/O
// base (1F801000h), I_MASK's timer 2 and DMA bits and the data base.
constexpr uint32_t kTemp = 24, kCounter = 25, kIo = 28, kMask = 29, kDataReg = 30;
constexpr uint32_t kGte[] = {0x01, 0x06, 0x0C, 0x10, 0x11, 0x12, 0x13, 0x14, 0x16, 0x1B, 0x1C,
                             0x1E, 0x20, 0x28, 0x29, 0x2A, 0x2D, 0x2E, 0x30, 0x3D, 0x3E, 0x3F};

uint32_t rtype(uint32_t rs, uint32_t rt, uint32_t rd, uint32_t sa, uint32_t fn) {
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn;
}
uint32_t itype(uint32_t op, uint32_t rs, uint32_t rt, uint32_t imm) { return op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF); }
uint32_t mtc0_sr(uint32_t rt) { return 0x40806000 | rt << 16; }

enum class End { None, Branch, Jump, Call, CallCond, CallReg };

struct Block {
    std::vector<uint32_t> body;
    End end = End::None;
    uint32_t branch = 0;  // the branch word without its offset, or the jal/bal/jalr's sub
    uint32_t target = 0;  // a later block's index (n: the loop's end)
    uint32_t delay = 0;
};

struct Gen {
    std::mt19937 rng;
    explicit Gen(uint32_t seed) : rng(seed) {}

    uint32_t r(uint32_t n) { return rng() % n; }
    uint32_t dst() { return 1 + r(23); }  // 1-23
    uint32_t src() { return r(32); }
    uint32_t other(uint32_t not_this) {  // a destination that isn't `not_this`
        for (;;) {
            const uint32_t d = dst();
            if (d != not_this) return d;
        }
    }

    // One instruction; `safe`: none that raises an exception (for delay slots).
    uint32_t plain(bool safe) {
        static constexpr uint32_t kAlu[] = {0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B};
        static constexpr uint32_t kLoads[] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26};
        static constexpr uint32_t kStores[] = {0x28, 0x29, 0x2A, 0x2B, 0x2E};
        const uint32_t pick = r(safe ? 94 : 104);
        if (pick < 20) return rtype(src(), src(), dst(), 0, kAlu[r(8)]);
        if (pick < 26) return rtype(0, src(), dst(), r(32), std::array<uint32_t, 3>{0, 2, 3}[r(3)]);
        if (pick < 30) return rtype(src(), src(), dst(), 0, std::array<uint32_t, 3>{4, 6, 7}[r(3)]);
        if (pick < 40) return itype(9 + r(6), src(), dst(), rng());  // addiu .. xori
        if (pick < 43) return itype(0x0F, 0, dst(), rng());          // lui
        if (pick < 47) return rtype(src(), src(), 0, 0, 0x18 + r(4));  // mult, multu, div, divu
        if (pick < 51) return r(2) ? rtype(0, 0, dst(), 0, 0x10 + 2 * r(2)) : rtype(src(), 0, 0, 0, 0x11 + 2 * r(2));
        if (pick < 63) {  // loads; lwl and lwr at any byte
            const uint32_t op = kLoads[r(7)], size = op == 0x20 || op == 0x24 ? 1 : op == 0x21 || op == 0x25 ? 2 : 4;
            const bool any = op == 0x22 || op == 0x26;
            return itype(op, kDataReg, dst(), any ? r(1024) : r(1024 / size) * size);
        }
        if (pick < 73) {
            const uint32_t op = kStores[r(5)], size = op == 0x28 ? 1 : op == 0x29 ? 2 : 4;
            const bool any = op == 0x2A || op == 0x2E;
            return itype(op, kDataReg, src(), any ? r(1024) : r(1024 / size) * size);
        }
        if (pick < 77) return 0x48000000 | std::array<uint32_t, 4>{0, 2, 4, 6}[r(4)] << 21 | dst() << 16 | r(32) << 11;
        if (pick < 82) return 0x4A000000 | r(1u << 15) << 10 | kGte[r(sizeof kGte / 4)];
        if (pick < 86) return itype(0x32 + 8 * r(2), kDataReg, r(32), r(256) * 4);  // lwc2, swc2
        if (pick < 90) return 0;
        // I/O, through the runtime: I_STAT, I_MASK, timer 2's counter; an acknowledge, I_MASK
        // off or on.
        if (pick < 93) {
            static constexpr uint32_t kReads[][2] = {{0x23, 0x70}, {0x23, 0x74}, {0x25, 0x120}};
            const auto& rd = kReads[r(3)];
            return itype(rd[0], kIo, dst(), rd[1]);
        }
        if (pick < 94) {
            static constexpr uint32_t kWrites[][2] = {{0, 0x70}, {0, 0x74}, {kMask, 0x74}};
            const auto& wr = kWrites[r(3)];
            return itype(0x2B, kIo, wr[0], wr[1]);
        }
        // Exceptions: add, addi, sub overflow; a misaligned word; syscall; break.
        if (pick < 98) return r(3) == 2 ? itype(8, src(), dst(), rng()) : rtype(src(), src(), dst(), 0, 0x20 + 2 * r(2));
        if (pick < 101) return itype(r(2) ? 0x23 : 0x2B, kDataReg, src(), r(256) * 4 + 1 + r(3));
        return rtype(0, 0, 0, 0, 0x0C + r(2)) | r(1u << 20) << 6;
    }

    // An I/O access through the runtime: a read of I_STAT or timer 2, or I_MASK off or on.
    uint32_t io() {
        switch (r(4)) {
            case 0: return itype(0x23, kIo, dst(), 0x70);
            case 1: return itype(0x25, kIo, dst(), 0x120);
            case 2: return itype(0x2B, kIo, 0, 0x74);
            default: return itype(0x2B, kIo, kMask, 0x74);
        }
    }

    // Puts `v` in kTemp: lui, ori.
    void constant(std::vector<uint32_t>& w, uint32_t v) {
        w.push_back(itype(0x0F, 0, kTemp, v >> 16));
        w.push_back(itype(0x0D, kTemp, kTemp, v));
    }

    // DMA channel 6 (an ordering table, `count` words back from `madr`) set up with its IRQ on
    // and its flag acknowledged, and kTemp holding the CHCR word that starts it: the caller
    // stores that. Returns the index of MADR's lui in `w`.
    size_t otc(std::vector<uint32_t>& w, uint32_t madr, uint32_t count) {
        constant(w, 0x40C00000);  // DICR: channel 6's flag acknowledged, its IRQ, the master enable
        w.push_back(itype(0x2B, kIo, kTemp, 0xF4));
        const size_t lui = w.size();
        constant(w, madr);
        w.push_back(itype(0x2B, kIo, kTemp, 0xE0));
        w.push_back(itype(0x0D, 0, kTemp, count));
        w.push_back(itype(0x2B, kIo, kTemp, 0xE4));
        constant(w, 0x11000002);  // CHCR: start, trigger, backwards
        return lui;
    }

    std::vector<uint32_t> program() {
        const uint32_t blocks = 24 + r(24), subs = 3;
        const bool irq = r(4) != 0;
        const uint32_t sr = irq ? 0x40000401 : 0x40000000;  // COP2 usable; IM2 and IEc with IRQs
        // The handler, stored word by word at 80000080h: an interrupt (Cause's code 0) is
        // acknowledged in I_STAT and returns to EPC; anything else returns to EPC + 4.
        const uint32_t handler[] = {
            0x401A6800, 0, itype(0x0C, 26, 26, 0x7C), itype(4, 26, 0, 6), 0,  // mfc0 Cause; andi; beq irq
            0x401A7000, 0, 0x275A0004, 0x03400008, 0x42000010,                // EPC + 4; jr; rfe
            itype(0x0F, 0, 27, 0x1F80), itype(0x2B, 27, 0, 0x1070),            // irq: sw $0, I_STAT
            0x401A7000, 0, 0x03400008, 0x42000010};                            // EPC; jr; rfe
        std::vector<uint32_t> w;
        for (uint32_t i = 0; i < sizeof handler / 4; ++i) {
            w.push_back(itype(0x0F, 0, 1, handler[i] >> 16));
            w.push_back(itype(0x0D, 1, 1, handler[i]));
            w.push_back(itype(0x0F, 0, 2, 0x8000));
            w.push_back(itype(0x2B, 2, 1, 0x80 + 4 * i));
        }
        w.push_back(itype(0x0F, 0, kIo, 0x1F80));
        w.push_back(itype(0x0D, kIo, kIo, 0x1000));
        w.push_back(itype(0x0D, 0, kMask, 0x48));
        constant(w, 0x0F654321);  // DPCR: channel 6 on
        w.push_back(itype(0x2B, kIo, kTemp, 0xF0));
        if (irq) {  // timer 2: reset at the target, IRQ there, repeatedly; I_MASK: timer 2
            w.push_back(itype(0x0D, 0, 1, 150 + r(1500)));
            w.push_back(itype(0x29, kIo, 1, 0x128));
            w.push_back(itype(0x0D, 0, 1, 0x58));
            w.push_back(itype(0x29, kIo, 1, 0x124));
            w.push_back(itype(0x2B, kIo, kMask, 0x74));
        }
        constant(w, sr);
        w.push_back(mtc0_sr(kTemp));
        w.push_back(itype(0x0F, 0, kDataReg, kData >> 16));
        w.push_back(itype(0x09, 0, kCounter, 16 + r(48)));
        for (uint32_t reg = 1; reg <= 23; ++reg) {
            w.push_back(itype(0x0F, 0, reg, rng()));
            w.push_back(itype(0x0D, reg, reg, rng()));
        }
        std::vector<uint32_t> ret_load(subs);  // the register a sub's return slot loads (0: none)
        for (auto& l : ret_load) l = r(2) ? dst() : 0;
        std::vector<Block> bs(blocks);
        for (uint32_t i = 0; i < blocks; ++i) {
            Block& b = bs[i];
            if (r(12) == 0) {  // stores with the cache isolated (and IRQs off): they don't reach RAM
                constant(b.body, (sr & ~1u) | 0x10000);
                b.body.push_back(mtc0_sr(kTemp));
                for (uint32_t k = 1 + r(3); k; --k) b.body.push_back(itype(0x2B - r(2) * 3, kDataReg, src(), r(256) * 4));
                constant(b.body, sr);
                b.body.push_back(mtc0_sr(kTemp));
            }
            for (uint32_t k = r(8); k; --k) b.body.push_back(plain(false));
            if (r(3) == 0) {  // a load, then an instruction that overwrites its register or an I/O access
                const uint32_t d = dst(), overwrite = rtype(src(), src(), d, 0, 0x21);
                const auto at = b.body.begin() + r(static_cast<uint32_t>(b.body.size()) + 1);
                b.body.insert(at, {itype(0x23, kDataReg, d, r(256) * 4), r(2) ? overwrite : io()});
            }
            const uint32_t kind = r(10);
            b.delay = plain(true);
            b.target = i + 1 + r(std::min(3u, blocks - i));  // near, so most blocks run
            if (kind < 3) {
                b.end = End::Branch;
                static constexpr uint32_t kOps[] = {4, 5, 6, 7};  // beq, bne, blez, bgtz; and bltz, bgez
                b.branch = r(3) ? itype(kOps[r(4)], src(), r(4) == 0 ? 0 : src(), 0) : itype(1, src(), r(2), 0);
                if ((b.branch >> 26) >= 6) b.branch &= ~(31u << 16);  // blez, bgtz: rt 0
            } else if (kind < 4) {
                b.end = End::Jump;
            } else if (kind < 6) {
                b.end = End::Call;
                b.branch = r(subs);
            } else if (kind < 7) {
                b.end = End::CallCond;
                b.branch = r(subs);
            } else if (kind < 8) {
                b.end = End::CallReg;
                b.branch = r(subs);
            }
        }
        // Load delay hazards on purpose: a load in a branch's or jump's delay slot that the
        // target's first instruction reads; after a call to a sub whose return slot loads,
        // two instructions that read that register (the first sees the old value, the second
        // the new one).
        for (uint32_t i = 0; i < blocks; ++i) {
            Block& b = bs[i];
            const bool calls = b.end == End::Call || b.end == End::CallCond || b.end == End::CallReg;
            if ((b.end == End::Branch || b.end == End::Jump) && b.target < blocks && r(3) == 0) {
                const uint32_t d = dst();
                b.delay = itype(0x23, kDataReg, d, r(256) * 4);
                auto& t = bs[b.target].body;
                t.insert(t.begin(), rtype(d, src(), other(d), 0, 0x21));
            } else if (b.end == End::CallCond && r(2)) {  // a load the call or the way on must land
                const uint32_t d = dst();
                b.delay = itype(0x23, kDataReg, d, r(256) * 4);
                auto& t = bs[i + 1 < blocks ? i + 1 : i].body;  // stored where the way on goes
                t.insert(t.begin(), {0, itype(0x2B, kDataReg, d, r(256) * 4)});
            } else if (calls && ret_load[b.branch] && i + 1 < blocks) {
                const uint32_t x = ret_load[b.branch];
                auto& t = bs[i + 1].body;
                t.insert(t.begin(), {rtype(x, src(), other(x), 0, 0x21), rtype(x, src(), other(x), 0, 0x21)});
            }
        }
        // DMA, which finishes inside the write that starts it: an ordering table whose IRQ is
        // raised there, with a load in flight.
        for (uint32_t i = 0; i < blocks; ++i) {
            Block& b = bs[i];
            if (r(8) == 0) {
                otc(b.body, kData + 0x3FC, 16);
                b.body.push_back(itype(0x23, kDataReg, dst(), r(256) * 4));
                b.body.push_back(itype(0x2B, kIo, kTemp, 0xE8));
            }
        }
        // Layout: blocks, then the loop's end and the halt, then the subroutines.
        const uint32_t start = kBase + 4 * static_cast<uint32_t>(w.size());
        std::vector<uint32_t> addr(blocks + 1);
        uint32_t at = start;
        for (uint32_t i = 0; i < blocks; ++i) {
            addr[i] = at;
            const Block& b = bs[i];
            at += 4 * static_cast<uint32_t>(b.body.size() + (b.end == End::CallReg ? 4 : b.end == End::None ? 0 : 2));
        }
        // After the loop, in half the programs, DMA clears the word just ahead of the pc
        // (0x00FFFFFF, a reserved instruction): what runs there must be that, not what was
        // recompiled.
        std::vector<uint32_t> end;
        if (r(2)) {
            const size_t lui = otc(end, 0, 1);
            end.push_back(itype(0x2B, kIo, kTemp, 0xE8));
            const uint32_t x = at + 4 * static_cast<uint32_t>(3 + end.size());
            end[lui] = itype(0x0F, 0, kTemp, x >> 16);
            end[lui + 1] = itype(0x0D, kTemp, kTemp, x);
            end.push_back(itype(0x09, kCounter, kCounter, 1));  // cleared before it runs
        }
        addr[blocks] = at;  // the loop's end: 3 words, `end`, then the halt's 2
        std::vector<std::vector<uint32_t>> sub(subs);
        std::vector<uint32_t> sub_addr(subs);
        uint32_t s_at = at + 4 * static_cast<uint32_t>(5 + end.size());
        for (uint32_t k = 0; k < subs; ++k) {
            for (uint32_t n = 1 + r(5); n; --n) sub[k].push_back(plain(false));
            // The return slot: a load, the DMA start (its IRQ raised there) or anything safe.
            const bool dma = !ret_load[k] && r(2);
            if (dma) otc(sub[k], kData + 0x3FC, 16);
            sub[k].push_back(0x03E00008);  // jr ra
            sub[k].push_back(ret_load[k] ? itype(0x23, kDataReg, ret_load[k], r(256) * 4)
                             : dma       ? itype(0x2B, kIo, kTemp, 0xE8)
                                         : plain(true));
            sub_addr[k] = s_at;
            s_at += 4 * static_cast<uint32_t>(sub[k].size());
        }
        for (uint32_t i = 0; i < blocks; ++i) {
            const Block& b = bs[i];
            w.insert(w.end(), b.body.begin(), b.body.end());
            const uint32_t pc = addr[i] + 4 * static_cast<uint32_t>(b.body.size());
            const auto offset = [&](uint32_t to, uint32_t from) { return ((to - from - 4) >> 2) & 0xFFFF; };
            switch (b.end) {
                case End::None: break;
                case End::Branch: w.push_back(b.branch | offset(addr[b.target], pc)); w.push_back(b.delay); break;
                case End::Jump: w.push_back(0x08000000 | (addr[b.target] >> 2 & 0x3FFFFFF)); w.push_back(b.delay); break;
                case End::Call: w.push_back(0x0C000000 | (sub_addr[b.branch] >> 2 & 0x3FFFFFF)); w.push_back(b.delay); break;
                case End::CallCond:
                    w.push_back(itype(1, src(), 0x10 + r(2), offset(sub_addr[b.branch], pc)));
                    w.push_back(b.delay);
                    break;
                case End::CallReg:
                    w.push_back(itype(0x0F, 0, kTemp, sub_addr[b.branch] >> 16));
                    w.push_back(itype(0x0D, kTemp, kTemp, sub_addr[b.branch]));
                    w.push_back(rtype(kTemp, 0, 31, 0, 9));  // jalr ra, $24
                    w.push_back(b.delay);
                    break;
            }
        }
        w.push_back(itype(0x09, kCounter, kCounter, 0xFFFF));                         // addiu -1
        w.push_back(itype(7, kCounter, 0, ((start - addr[blocks] - 8) >> 2) & 0xFFFF));  // bgtz: again
        w.push_back(0);
        w.insert(w.end(), end.begin(), end.end());
        w.push_back(0x1000FFFF);  // crt0's halt: b .
        w.push_back(0);
        for (const auto& s : sub) w.insert(w.end(), s.begin(), s.end());
        return w;
    }
};

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: ps1_fuzz_exe <seed> <out.exe>\n");
        return 2;
    }
    Gen g(static_cast<uint32_t>(std::strtoul(argv[1], nullptr, 10)));
    std::vector<uint32_t> code = g.program();
    code.resize((code.size() + 511) / 512 * 512);  // a multiple of 2 KB
    std::vector<uint8_t> exe(0x800, 0);
    const char magic[] = "PS-X EXE";
    std::copy(magic, magic + 8, exe.begin());
    const auto put = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) exe[at + i] = static_cast<uint8_t>(v >> 8 * i);
    };
    put(0x10, kBase);
    put(0x18, kBase);
    put(0x1C, static_cast<uint32_t>(code.size() * 4));
    for (const uint32_t v : code) {
        exe.resize(exe.size() + 4);
        put(exe.size() - 4, v);
    }
    std::ofstream out(argv[2], std::ios::binary);
    out.write(reinterpret_cast<const char*>(exe.data()), static_cast<std::streamsize>(exe.size()));
    return out ? 0 : 1;
}
