// The PS1 system (#85): interrupts, timers, DMA, the GPU's ports and video timing.
//
//   ps1_system_test                          each device through the bus, one case each
//   ps1_system_test [--dump <dir>] <prog.exe> <prog.src>...
//                                            also runs each test program (tools/ps1_testprogs)
//                                            on the whole system and checks the words it leaves
//                                            at 0x801F0000 against its "expect <slot> <value>"
//                                            lines. A gpu_<name> program's display must match
//                                            $ANQA_GOLDEN_DIR/ps1_gpu_<name>.txt; --dump also
//                                            writes it to <dir>/<program>.ppm, to look at
//   ps1_system_test --recompiled <prog.exe> <prog.src | -> <module.so>...
//                                            runs each program interpreted and with its
//                                            recompiled module (#91): both must pass and end in
//                                            the same CPU state, cycle and memory. "-": a
//                                            random program, with no expected values
//
// Expected values are worked out by hand from psx-spx. Cycle counts on the video clock come
// from its NTSC figures (53.693175 MHz, 3413 cycles a scanline, 263 scanlines) over the CPU's
// 33.8688 MHz, and blanking at GP1(06h) and GP1(07h)'s reset ranges: the first CPU cycle at
// which the video clock reaches video cycle v is ceil(v * 33868800 / 53693175).
#include "check.h"
#include "golden.h"
#include "system.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <dlfcn.h>

using namespace anqa::ps1;

namespace {

std::vector<std::string> lines;
const char* dump_dir;  // --dump
void capture(void*, const char* message) { lines.emplace_back(message); }
std::vector<std::string> infos;
void capture_info(void*, const char* message) { infos.emplace_back(message); }

// I/O ports.
constexpr uint32_t kIStat = 0x1F801070, kIMask = 0x1F801074;
constexpr uint32_t kTimer0 = 0x1F801100, kTimer1 = 0x1F801110, kTimer2 = 0x1F801120;  // + 0 count, 4 mode, 8 target
constexpr uint32_t kDmaGpu = 0x1F8010A0, kDmaOtc = 0x1F8010E0;  // + 0 MADR, 4 BCR, 8 CHCR
constexpr uint32_t kDpcr = 0x1F8010F0, kDicr = 0x1F8010F4;
constexpr uint32_t kGp0 = 0x1F801810, kGp1 = 0x1F801814;

// Cycles from reset (video cycle 0) to video cycle v, from the formula above.
constexpr uint64_t kHblankEnd0 = 323;     // v = 512: line 0's HBlank ends
constexpr uint64_t kHblankStart0 = 1938;  // v = 3072: line 0's HBlank starts
constexpr uint64_t kLine17 = 36599;       // v = 17 * 3413
constexpr uint64_t kLine18 = 38752;       // v = 18 * 3413
constexpr uint64_t kVblank1 = 551134;     // v = 256 * 3413: the first VBlank starts
constexpr uint64_t kVblank2 = 1117338;    // v = (256 + 263) * 3413

struct Ps1 {
    System sys{capture, nullptr};

    Ps1() { lines.clear(); }
    void w32(uint32_t addr, uint32_t v) { CHECK(sys.bus().write32(addr, v)); }
    void w16(uint32_t addr, uint16_t v) { CHECK(sys.bus().write16(addr, v)); }
    uint32_t r32(uint32_t addr) {
        uint32_t v = 0;
        CHECK(sys.bus().read32(addr, &v));
        return v;
    }
    uint32_t stat() { return r32(kIStat); }
    bool line_up() { return sys.cpu().state().cop0[kCause] & kCauseHardware; }
};

// The BIOS here is all zeros: nops, so the CPU runs without touching anything.

void check_video_timing() {
    Ps1 p;
    CHECK_EQ(p.sys.frames(), 0u);
    p.sys.run_frame();
    CHECK_EQ(p.sys.now(), kVblank1);
    CHECK_EQ(p.sys.frames(), 1u);
    CHECK_EQ(p.stat(), 1u);  // VBlank
    p.sys.run_frame();
    CHECK_EQ(p.sys.now(), kVblank2);  // 566204 cycles a frame: 59.82 Hz
    CHECK_EQ(p.sys.frames(), 2u);
}

void check_interrupt_controller() {
    Ps1 p;
    p.sys.run_frame();  // VBlank: I_STAT bit 0
    CHECK(!p.line_up());  // masked
    p.w32(kIMask, 0xFFFFFFFF);
    CHECK_EQ(p.r32(kIMask), 0x7FFu);
    CHECK(p.line_up());
    p.w32(kIStat, 0xFFFFFFFF);  // 1 leaves a bit alone
    CHECK_EQ(p.stat(), 1u);
    p.w16(kIStat, 0xFFFE);  // 0 acknowledges
    CHECK_EQ(p.stat(), 0u);
    CHECK(!p.line_up());  // not a latch: it follows I_STAT AND I_MASK
    p.sys.run_frame();
    CHECK(p.line_up());
    p.w32(kIMask, 0);
    CHECK(!p.line_up());
}

void check_timer_free_run() {
    Ps1 p;
    p.w32(kTimer2 + 4, 0);  // system clock, no sync
    p.sys.run(1000);
    CHECK_EQ(p.r32(kTimer2), 1000u);
    p.w32(kTimer2 + 4, 0x200);  // the system clock / 8
    p.sys.run(800);
    CHECK_EQ(p.r32(kTimer2), 100u);
    CHECK_EQ(p.r32(kTimer2 + 4) & 0x400, 0x400u);  // bit 10 set by the mode write
}

void check_timer_target_and_ffff() {
    Ps1 p;
    p.w32(kTimer2 + 8, 9);
    p.w32(kTimer2 + 4, 0x008);  // reset after the target: 0..9, ten values a lap
    p.sys.run(25);
    CHECK_EQ(p.r32(kTimer2), 5u);
    CHECK_EQ(p.r32(kTimer2 + 4) & 0x1800, 0x800u);  // reached the target
    CHECK_EQ(p.r32(kTimer2 + 4) & 0x1800, 0u);      // cleared by the read
    p.w32(kTimer2 + 4, 0);  // up to FFFFh instead
    p.w32(kTimer2, 0xFFF0);
    p.sys.run(0x20);
    CHECK_EQ(p.r32(kTimer2), 0x10u);
    CHECK_EQ(p.r32(kTimer2 + 4) & 0x1800, 0x1800u);  // FFFFh, then the target 9 after the wrap

    // Whole laps in one sync still set the target flag: from FFF0h to FFFFh and 0 (16 ticks),
    // 20 laps of 0..10, then 0..5. 241 cycles is before the first blanking edge, so one slice.
    Ps1 q;
    q.w32(kTimer2 + 8, 10);
    q.w32(kTimer2 + 4, 0x008);
    q.w32(kTimer2, 0xFFF0);
    q.sys.run(16 + 20 * 11 + 5);
    CHECK_EQ(q.r32(kTimer2), 5u);
    CHECK_EQ(q.r32(kTimer2 + 4) & 0x1800, 0x1800u);
}

void check_timer_irqs() {
    Ps1 p;
    constexpr uint32_t kT2 = 1u << 6;
    p.w32(kTimer2 + 8, 99);
    p.w32(kTimer2 + 4, 0x058);  // reset at the target, IRQ there, repeatedly, as a pulse
    p.sys.run(98);
    CHECK_EQ(p.stat(), 0u);
    p.sys.run(1);  // the counter reads 99
    CHECK_EQ(p.stat(), kT2);
    p.w32(kIStat, 0);
    p.sys.run(100);
    CHECK_EQ(p.stat(), kT2);  // again a lap later
    p.w32(kIStat, 0);
    p.w32(kTimer2 + 4, 0x018);  // the same, once
    p.sys.run(99);
    CHECK_EQ(p.stat(), kT2);
    p.w32(kIStat, 0);
    p.sys.run(300);
    CHECK_EQ(p.stat(), 0u);
    p.w32(kTimer2 + 4, 0x0D8);  // repeatedly, toggling bit 10: an IRQ every second time
    p.sys.run(99);
    CHECK_EQ(p.stat(), kT2);
    CHECK_EQ(p.r32(kTimer2 + 4) & 0x400, 0u);
    p.w32(kIStat, 0);
    p.sys.run(100);
    CHECK_EQ(p.stat(), 0u);
    CHECK_EQ(p.r32(kTimer2 + 4) & 0x400, 0x400u);
    p.sys.run(100);
    CHECK_EQ(p.stat(), kT2);
}

void check_timer_clocks() {
    {
        Ps1 p;
        p.w32(kTimer0 + 4, 0x100);  // the dot clock, at cycle 0
        p.sys.run(56448);  // video cycle 89488 (56448 is 451584 / 8): 8948 dots of 10 (256 wide)
        CHECK_EQ(p.r32(kTimer0), 8948u);
    }
    {
        Ps1 p;
        p.w32(kTimer0 + 4, 0x100);
        p.sys.run(28239);  // video cycle 44768: 4476 dots of 10, and 8 cycles into the next
        p.w32(kGp1, 0x08000001);  // 320 wide: that dot ends at 8, so dots count from 44760
        p.sys.run(28209);  // to video cycle 89488: (89488 - 44760) / 8 = 5591 dots of 8
        CHECK_EQ(p.r32(kTimer0), 4476u + 5591u);
    }
    {
        Ps1 p;
        p.w32(kTimer1 + 4, 0x100);  // HBlank: lines 0-255 start one before the first VBlank
        p.sys.run_frame();
        CHECK_EQ(p.r32(kTimer1), 256u);
    }
    {
        Ps1 p;
        p.w32(kTimer2 + 4, 0x001);  // sync mode 0: timer 2 stops
        p.sys.run(100);
        CHECK_EQ(p.r32(kTimer2), 0u);
        p.w32(kTimer2 + 4, 0x003);  // sync mode 1: free run
        p.sys.run(100);
        CHECK_EQ(p.r32(kTimer2), 100u);
    }
}

// Timer 0 synced to HBlank (cycle 0 is in line 0's HBlank, which ends at kHblankEnd0 and
// starts again at kHblankStart0); timer 1 to VBlank.
void check_timer_sync() {
    {
        Ps1 p;
        p.w32(kTimer0 + 4, 0x001);  // 0: paused in HBlank
        p.sys.run(kHblankEnd0 + 100);
        CHECK_EQ(p.r32(kTimer0), 100u);
    }
    {
        Ps1 p;
        p.w32(kTimer0 + 4, 0x003);  // 1: reset at HBlank's start
        p.sys.run(kHblankStart0);
        CHECK_EQ(p.r32(kTimer0), 0u);
        p.sys.run(10);
        CHECK_EQ(p.r32(kTimer0), 10u);
    }
    {
        Ps1 p;
        p.w32(kTimer0 + 4, 0x005);  // 2: reset at HBlank's start, paused outside it
        p.sys.run(kHblankEnd0 + 50);
        CHECK_EQ(p.r32(kTimer0), kHblankEnd0);
        p.sys.run(kHblankStart0 + 7 - p.sys.now());
        CHECK_EQ(p.r32(kTimer0), 7u);
    }
    {
        Ps1 p;
        p.w32(kTimer0 + 4, 0x007);  // 3: paused until an HBlank starts, then free
        p.sys.run(kHblankStart0 + 40);
        CHECK_EQ(p.r32(kTimer0), 40u);
        p.sys.run(10000);  // through more HBlanks
        CHECK_EQ(p.r32(kTimer0), 10040u);
    }
    {
        Ps1 p;
        p.w32(kTimer1 + 4, 0x003);  // timer 1, 1: reset at VBlank's start
        p.sys.run_frame();
        CHECK_EQ(p.r32(kTimer1), 0u);
        p.sys.run(5);
        CHECK_EQ(p.r32(kTimer1), 5u);
    }
}

void check_dma_ordering_table() {
    Ps1 p;
    p.w32(kDmaOtc, 0x8012300C);  // psx-spx's example: 4 entries ending at 8012300Ch
    p.w32(kDmaOtc + 4, 4);
    p.w32(kDmaOtc + 8, 0x11000002);
    CHECK_EQ(p.r32(0x8012300C), 0u);  // DPCR's reset value leaves channel 6 off
    CHECK_EQ(p.r32(kDmaOtc + 8), 0x11000002u);
    CHECK_EQ(p.r32(kDpcr), 0x07654321u);
    p.w32(kDpcr, 0x0F654321);  // on: the started transfer runs
    CHECK_EQ(p.r32(0x8012300C), 0x00123008u);
    CHECK_EQ(p.r32(0x80123008), 0x00123004u);
    CHECK_EQ(p.r32(0x80123004), 0x00123000u);
    CHECK_EQ(p.r32(0x80123000), 0x00FFFFFFu);
    CHECK_EQ(p.r32(0x80122FFC), 0u);
    CHECK_EQ(p.r32(kDmaOtc + 8), 0x00000002u);  // done; bit 1 always reads 1
}

void check_dma_gpu_and_dicr() {
    Ps1 p;
    p.w32(kDpcr, 0x07654B21);  // channel 2 on
    p.w32(kDicr, 0x00840000);  // its IRQ and the master enable
    p.w32(0x1000, 0xE1000123);
    for (uint32_t i = 1; i < 8; ++i) p.w32(0x1000 + 4 * i, i);
    p.w32(kDmaGpu, 0x1000);
    p.w32(kDmaGpu + 4, 0x00020004);  // 2 blocks of 4 words
    p.w32(kDmaGpu + 8, 0x01000201);  // RAM to GPU, slice mode, start
    CHECK_EQ(p.sys.gpu().gp0_words(), 8u);
    CHECK_EQ(p.r32(kDmaGpu + 8), 0x00000201u);
    CHECK_EQ(lines.size(), 1u);
    CHECK_EQ(lines.empty() ? "" : lines[0], std::string("gpu: first command GP0(E1h), word 0xe1000123, in frame 0"));
    CHECK_EQ(p.r32(kDicr), 0x84840000u);  // channel 2's flag and the master flag
    CHECK_EQ(p.stat(), 1u << 3);
    p.w32(kDicr, 0x04840000);  // acknowledge the flag
    CHECK_EQ(p.r32(kDicr), 0x00840000u);
    // A linked list: two nodes, 2 words then 1, the second ending with FFFFFFh.
    p.w32(0x2000, 0x02002010);
    p.w32(0x2010, 0x01FFFFFF);
    p.w32(kDmaGpu, 0x2000);
    p.w32(kDmaGpu + 4, 0);
    p.w32(kIStat, 0);
    p.w32(kDmaGpu + 8, 0x01000401);
    CHECK_EQ(p.sys.gpu().gp0_words(), 11u);
    CHECK_EQ(p.stat(), 1u << 3);
    p.w32(kDicr, 0x04840000);
    p.w32(kIStat, 0);
    p.w32(kDicr, 0x00008000);  // the force bit sets the master flag (an IRQ); the enables are off
    CHECK_EQ(p.r32(kDicr), 0x80008000u);
    CHECK_EQ(p.stat(), 1u << 3);
    p.w32(kDicr, 0);
    p.w32(kIStat, 0);
    p.w32(kDmaGpu + 8, 0x01000401);  // without the master enable no flag is set
    CHECK_EQ(p.r32(kDicr), 0u);
    CHECK_EQ(p.stat(), 0u);
}

void check_gpu_status() {
    Ps1 p;
    CHECK_EQ(p.r32(kGp1), 0x14802000u);  // cycle 0 is in VBlank: bit 31 is 0
    p.w32(kGp1, 0x04000001);  // DMA direction 1: bit 25 too
    CHECK_EQ(p.r32(kGp1), 0x36802000u);
    p.w32(kGp1, 0x08000024);  // 480 lines, interlaced: bits 19 and 22
    CHECK_EQ(p.r32(kGp1), 0x36C82000u);
    p.w32(kGp1, 0);  // reset
    CHECK_EQ(p.r32(kGp1), 0x14802000u);
    p.sys.run(kLine17);  // odd lines set bit 31 outside VBlank
    CHECK_EQ(p.r32(kGp1) >> 31, 1u);
    p.sys.run(kLine18 - kLine17);
    CHECK_EQ(p.r32(kGp1) >> 31, 0u);
    CHECK_EQ(p.sys.gpu().gp1_commands(), 3u);
    p.w32(kGp0, 0x12345678);
    CHECK_EQ(p.sys.gpu().gp0_words(), 1u);
    CHECK_EQ(lines.empty() ? "" : lines[0], std::string("gpu: first command GP1(04h), word 0x04000001, in frame 0"));

    // With an info logger the first command goes there, not to the log.
    lines.clear();
    infos.clear();
    System q(capture, nullptr, capture_info);
    CHECK(q.bus().write32(kGp1, 0x04000001));
    CHECK(lines.empty());
    CHECK_EQ(infos.size(), 1u);
}

// --- Test programs ---

constexpr uint32_t kResults = 0x801F0000, kSlots = 64;  // __results in ps1.ld
constexpr uint32_t kHalt = 0x1000FFFF;                  // crt0's last loop: b . (beq $0, $0, -1)
constexpr uint64_t kMaxCycles = 1000000;
constexpr uint64_t kChunk = 1000;  // cycles between checks for the end; slices end on their own

uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
    return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
}

// A GPU program's display (ADR 0013: the same pixels on every platform) against its golden
// hash, the FNV-1a 64 of its RGBA8 pixels like anqa_run --golden's.
void check_display(System& sys, const std::string& name) {
    const Gpu& gpu = sys.gpu();
    const uint32_t w = gpu.display_width(), h = gpu.display_height();
    std::vector<uint8_t> rgba(size_t{w} * h * 4);
    gpu.display_rgba(rgba.data());
    const uint64_t hash = golden::fnv1a64(rgba.data(), rgba.size());
    if (dump_dir) {
        std::ofstream ppm(std::string(dump_dir) + "/" + name + ".ppm", std::ios::binary);
        ppm << "P6\n" << w << " " << h << "\n255\n";
        for (size_t i = 0; i < rgba.size(); i += 4) ppm.write(reinterpret_cast<const char*>(&rgba[i]), 3);
        CHECK(ppm.good());
    }
    const char* dir = std::getenv("ANQA_GOLDEN_DIR");
    uint64_t want = 0;
    const std::string path = std::string(dir ? dir : ".") + "/ps1_" + name + ".txt";
    const bool have = golden::read(path.c_str(), &want);
    if (!have || hash != want) {
        std::fprintf(stderr, "%s: display %ux%u hash %016llx, golden %s\n", name.c_str(), w, h,
                     static_cast<unsigned long long>(hash), have ? "differs" : ("missing: " + path).c_str());
    }
    CHECK(have && hash == want);
}

// How a run ended, to compare an interpreted run with a recompiled one.
struct Snapshot {
    CpuState cpu{};
    uint64_t exceptions = 0, recompiled = 0;
    std::vector<uint8_t> ram, scratchpad;
};

// Loads the EXE's body at its load address and runs it from its entry, in kernel mode with
// exceptions to 80000080h, until crt0's closing loop. It runs in chunks, so the slices are the
// system's own (an I/O write ending one early included); past the end it only loops. With `m`,
// its recompiled code runs wherever it can. Code it lacks (an exception handler only the vector
// jumps to) is interpreted and logged; only programs named *_smc and random ones (no `src`)
// may change recompiled code.
Snapshot run_program(const char* exe_path, const char* src_path, const ps1_module* m = nullptr) {
    Snapshot out;
    const bool expects = std::strcmp(src_path, "-") != 0;  // "-": a random program (ps1_fuzz_exe), none
    std::ifstream exe_file(exe_path, std::ios::binary), src(expects ? src_path : exe_path);
    CHECK(exe_file && src);
    if (!exe_file || !src) return out;
    const std::vector<uint8_t> exe{std::istreambuf_iterator<char>(exe_file), {}};
    CHECK(exe.size() > 0x800);
    if (exe.size() <= 0x800) return out;
    const uint32_t pc = le32(exe, 0x10), load = le32(exe, 0x18);

    Ps1 p;
    std::string err;
    // Twice: a module replacing another must leave the bus stamping code pages.
    if (m && !(p.sys.use_module(m, &err) && p.sys.use_module(m, &err))) std::fprintf(stderr, "%s: module: %s\n", exe_path, err.c_str());
    CHECK(!m || p.sys.recompiled());
    CpuState& s = p.sys.cpu().state();
    const std::string name = std::filesystem::path(exe_path).stem().string();
    const auto missed = [] {
        for (const std::string& l : lines)
            if (l.find("no recompiled code") != std::string::npos) return true;
        return false;
    };
    if (name == "minimal") {  // both ways alike: code run before the EXE is there isn't logged
        p.w32(0x80100000, 0x1000FFFF);  // b . (and its delay slot, 0: nop)
        s.pc = 0x80100000;
        s.next_pc = s.pc + 4;
        p.sys.run(10000);
        CHECK(!missed());
    }
    for (size_t i = 0x800; i < exe.size(); ++i) CHECK(p.sys.bus().write8(load + static_cast<uint32_t>(i - 0x800), exe[i]));
    s.pc = pc;
    s.next_pc = pc + 4;
    s.cop0[kSr] = 0;
    const auto at = [&](uint32_t addr) {
        uint32_t w = 0;
        return p.sys.bus().read32(addr, &w) && w == kHalt;
    };
    while (p.sys.now() < kMaxCycles && !at(s.pc) && !at(s.pc - 4)) p.sys.run(kChunk);  // or its delay slot
    if (p.sys.now() >= kMaxCycles) std::fprintf(stderr, "%s: didn't reach crt0's end in %llu cycles (pc 0x%08x)\n",
                                                exe_path, static_cast<unsigned long long>(kMaxCycles), s.pc);
    CHECK(p.sys.now() < kMaxCycles);

    std::map<uint32_t, uint32_t> want;  // slot -> value
    for (std::string line; expects && std::getline(src, line);) {
        size_t at = line.find("# expect ");
        if (at == std::string::npos) at = line.find("// expect ");
        if (at == std::string::npos) continue;
        unsigned slot = 0, value = 0;
        const bool parsed = std::sscanf(line.c_str() + line.find("expect ", at), "expect %u %x", &slot, &value) == 2;
        CHECK(parsed && slot < kSlots && !want.count(slot));
        if (parsed && slot < kSlots) want[slot] = value;
    }
    CHECK(!expects || !want.empty());
    for (uint32_t slot = 0; expects && slot < kSlots; ++slot) {
        const uint32_t got = p.r32(kResults + 4 * slot);
        const auto it = want.find(slot);
        const uint32_t expected = it == want.end() ? 0 : it->second;  // unlisted slots stay 0
        if (got != expected) std::fprintf(stderr, "%s: slot %u is 0x%08x, want 0x%08x\n", src_path, slot, got, expected);
        CHECK_EQ(got, expected);
    }
    const bool smc = name.size() > 4 && name.compare(name.size() - 4, 4, "_smc") == 0;
    bool changed = false;
    // Bus notes are expected (bus errors are tested); CPU notes aren't, but in random programs,
    // which make load hazards on purpose.
    // Recompiled code changes in *_smc programs and random ones (DMA over code).
    for (const std::string& l : lines) {
        const bool cpu = expects && l.rfind("cpu:", 0) == 0;
        const bool stale = l.find("isn't what was recompiled") != std::string::npos;
        if (cpu || (stale && !smc && expects)) std::fprintf(stderr, "%s: %s\n", exe_path, l.c_str());
        CHECK(!cpu && (smc || !expects || !stale));
        changed |= stale;
    }
    if (m && smc) CHECK(changed && missed());  // the code it changed or copied is interpreted, and says so
    if (name.rfind("gpu_", 0) == 0) check_display(p.sys, name);
    out.cpu = s;
    out.exceptions = p.sys.cpu().exceptions();
    out.recompiled = m && p.sys.recompiled() ? p.sys.recompiled()->recompiled_cycles() : 0;
    out.ram.assign(p.sys.bus().ram(), p.sys.bus().ram() + kRamBytes);
    out.scratchpad.assign(p.sys.bus().scratchpad(), p.sys.bus().scratchpad() + kScratchpadBytes);
    return out;
}

// The two runs ended alike: every register, the cycle, the exceptions taken, the memory.
void check_same(const char* exe_path, const Snapshot& a, const Snapshot& b) {
    const CpuState &x = a.cpu, &y = b.cpu;
    const auto field = [&](const char* what, uint64_t u, uint64_t v) {
        if (u != v) std::fprintf(stderr, "%s: recompiled run differs: %s 0x%llx, interpreted 0x%llx\n", exe_path, what,
                                 static_cast<unsigned long long>(v), static_cast<unsigned long long>(u));
        CHECK_EQ(v, u);
    };
    char name[16];
    for (uint32_t i = 0; i < 32; ++i) field((std::snprintf(name, sizeof name, "r%u", i), name), x.gpr[i], y.gpr[i]);
    for (uint32_t i = 0; i < 32; ++i) field((std::snprintf(name, sizeof name, "cop0 %u", i), name), x.cop0[i], y.cop0[i]);
    for (uint32_t i = 0; i < 64; ++i) field((std::snprintf(name, sizeof name, "gte %u", i), name), x.gte[i], y.gte[i]);
    field("pc", x.pc, y.pc);
    field("next_pc", x.next_pc, y.next_pc);
    field("delay_slot", x.delay_slot, y.delay_slot);
    field("hi", x.hi, y.hi);
    field("lo", x.lo, y.lo);
    field("load_reg", x.load_reg, y.load_reg);
    if (x.load_reg) field("load_value", x.load_value, y.load_value);  // stale while no load is in flight
    field("cycles", x.cycles, y.cycles);
    field("exceptions", a.exceptions, b.exceptions);
    if (a.ram != b.ram || a.scratchpad != b.scratchpad) std::fprintf(stderr, "%s: recompiled run differs: memory\n", exe_path);
    CHECK(a.ram == b.ram);
    CHECK(a.scratchpad == b.scratchpad);
}

const ps1_module* open_module(const char* path) {
    void* h = dlopen(path, RTLD_NOW | RTLD_LOCAL);  // kept open for the test's life
    const auto fn = h ? reinterpret_cast<ps1_module_fn>(dlsym(h, PS1_MODULE_SYMBOL)) : nullptr;
    if (!fn) std::fprintf(stderr, "%s: %s\n", path, dlerror());
    CHECK(fn != nullptr);
    return fn ? fn() : nullptr;
}

// Both ways (#91), and recompiled code must have run some of it.
void run_recompiled(const char* exe_path, const char* src_path, const char* module_path) {
    const ps1_module* m = open_module(module_path);
    if (!m) return;
    const Snapshot a = run_program(exe_path, src_path), b = run_program(exe_path, src_path, m);
    check_same(exe_path, a, b);
    const std::string name = std::filesystem::path(exe_path).stem().string();
    const uint64_t share = b.cpu.cycles ? b.recompiled * 100 / b.cpu.cycles : 0;
    std::printf("%s: %llu%% of %llu cycles recompiled\n", name.c_str(), static_cast<unsigned long long>(share),
                static_cast<unsigned long long>(b.cpu.cycles));
    CHECK(b.recompiled > 0);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "--recompiled") {
        if ((argc - 2) % 3 != 0) {
            std::fprintf(stderr, "usage: ps1_system_test --recompiled [<program.exe> <program source> <module.so>]...\n");
            return 2;
        }
        for (int i = 2; i + 2 < argc; i += 3) run_recompiled(argv[i], argv[i + 1], argv[i + 2]);
        return check_result();
    }
    int first = 1;
    if (argc >= 3 && std::string(argv[1]) == "--dump") dump_dir = argv[2], first = 3;
    if ((argc - first) % 2 != 0) {
        std::fprintf(stderr, "usage: ps1_system_test [--dump <dir>] [<program.exe> <program source>]...\n");
        return 2;
    }
    check_video_timing();
    check_interrupt_controller();
    check_timer_free_run();
    check_timer_target_and_ffff();
    check_timer_irqs();
    check_timer_clocks();
    check_timer_sync();
    check_dma_ordering_table();
    check_dma_gpu_and_dicr();
    check_gpu_status();
    for (int i = first; i + 1 < argc; i += 2) run_program(argv[i], argv[i + 1]);
    return check_result();
}
