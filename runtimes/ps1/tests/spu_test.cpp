// The SPU (#90, ADR 0017) and XA-ADPCM decoding. Every expected value was worked out from
// psx-spx's formulas and tables alone ("Sound Processing Unit (SPU)", "CDROM XA Audio ADPCM
// Compression"), not from this code. Most voice checks read voice 1's capture buffer
// (1F801800h in sound RAM: one sample after the ADSR envelope per 44100 Hz tick), with the
// envelope held at 4000h, so a sample there is the interpolated one halved.
#include "check.h"
#include "hw/spu.h"
#include "hw/spu_tables.h"
#include "hw/xa.h"
#include "system.h"

#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

using namespace anqa::ps1;

namespace {

constexpr uint32_t kMainVol = 0xD80, kReverbVol = 0xD84, kKeyOn = 0xD88, kKeyOff = 0xD8C, kPmon = 0xD90,
                   kNoise = 0xD94, kEndx = 0xD9C, kEsa = 0xDA2, kIrqAddr = 0xDA4, kTransferAddr = 0xDA6,
                   kFifo = 0xDA8, kCtrl = 0xDAA, kRamCtrl = 0xDAC, kStat = 0xDAE, kCdVol = 0xDB0, kMainCur = 0xDB8,
                   kReverb = 0xDC0, kVoiceCur = 0xE00;
uint32_t voice(uint32_t v, uint32_t field) { return 0xC00 + v * 0x10 + field; }
enum Field : uint32_t { kVolL = 0, kVolR = 2, kPitch = 4, kStart = 6, kAdsr1 = 8, kAdsr2 = 0xA, kEnvx = 0xC, kLoop = 0xE };

void check_seq(int line, const std::vector<int>& got, std::initializer_list<int> want) {
    if (got == std::vector<int>(want)) return;
    std::fprintf(stderr, "spu_test.cpp:%d: got", line);
    for (int v : got) std::fprintf(stderr, " %d", v);
    std::fprintf(stderr, ", want");
    for (int v : want) std::fprintf(stderr, " %d", v);
    std::fprintf(stderr, "\n");
    CHECK(false);
}
#define CHECK_SEQ(got, ...) check_seq(__LINE__, got, __VA_ARGS__)

struct Rig {
    Irq irq;
    Spu spu{irq};
    uint64_t t = 0;

    void w(uint32_t port, uint16_t v) { spu.write(port & ~3u, uint32_t{v} << (port & 2) * 8, 0xFFFFu << (port & 2) * 8); }
    uint16_t r(uint32_t port) {
        return static_cast<uint16_t>(spu.read(port & ~3u, 0xFFFFu << (port & 2) * 8) >> (port & 2) * 8);
    }
    int16_t rs(uint32_t port) { return static_cast<int16_t>(r(port)); }
    void run(uint32_t samples) {
        t += samples * Spu::kCyclesPerSample;
        spu.sync(t);
    }
    int ram16(uint32_t a) { return static_cast<int16_t>(spu.ram()[a] | spu.ram()[a + 1] << 8); }
    void set16(uint32_t a, uint16_t v) {
        spu.ram()[a] = static_cast<uint8_t>(v);
        spu.ram()[a + 1] = static_cast<uint8_t>(v >> 8);
    }
    void block(uint32_t addr, std::initializer_list<uint8_t> bytes) {
        uint32_t i = 0;
        for (uint8_t b : bytes) spu.ram()[addr + i++] = b;
    }
    // Keys voice `v` on at `addr`, its envelope held at 4000h (attack rate all ones).
    void play(uint32_t v, uint32_t addr, uint16_t pitch = 0x1000) {
        w(voice(v, kPitch), pitch);
        w(voice(v, kStart), static_cast<uint16_t>(addr / 8));
        w(voice(v, kAdsr1), 0x7F00);
        w(v < 16 ? kKeyOn : kKeyOn + 2, static_cast<uint16_t>(1u << v % 16));
        w(voice(v, kEnvx), 0x4000);
    }
    std::vector<int> captured(uint32_t base, uint32_t n) {
        std::vector<int> c;
        for (uint32_t k = 0; k < n; ++k) c.push_back(ram16(base + 2 * k));
        return c;
    }
    std::vector<int> voice1(uint32_t n) { return captured(0x800, n); }
    bool irq9() { return irq.read(Irq::kStat) & (1u << 9); }
};

// psx-spx: each four Gauss weights sum to 7F7Fh-7F81h; spot values of the other tables.
void test_tables() {
    for (uint32_t i = 0; i < 256; ++i) {
        const int sum = kGauss[i] + kGauss[0xFF - i] + kGauss[0x100 + i] + kGauss[0x1FF - i];
        CHECK(sum >= 0x7F7F && sum <= 0x7F81);
    }
    CHECK_EQ(kGauss[0], -1);
    CHECK_EQ(kGauss[0x1FF], 0x59B3);
    CHECK_EQ(kReverbFir[19], 0x4000);
    CHECK_EQ(kReverbFir[38], -1);
    CHECK_EQ(kZigzag[0][14], -0x0A78);
    CHECK_EQ(kZigzag[6][28], 0);
}

// Each filter and shift, from one nonzero nibble: the decoded samples go through the
// interpolation (at pitch 1000h, index 0: 12C7h, 59B3h, 1307h, -1 from oldest to newest).
void test_adpcm() {
    struct Case {
        uint8_t header, data;
        std::initializer_list<int> want;
    };
    const Case cases[] = {
        {0x10, 0x01, {-1, 303, 1719, 1912, 1792, 1681, 1575, 1477}},       // filter 1: 4096, 3840, 3600 ...
        {0x20, 0x01, {-1, 303, 1981, 3613, 4883, 5839, 6524, 6979}},       // filter 2: 4096, 7360, 9897 ...
        {0x30, 0x01, {-1, 303, 1900, 2949, 2882, 1879, 399, -1004}},       // filter 3
        {0x40, 0x07, {-1, 2130, 12480, 16018, 16242, 15738, 14774, 13408}},  // filter 4, saturating at 7FFFh
        {0x04, 0x87, {-1, 133, 475, -587, -151, 0, 0, 0}},                 // shift 4: 7 and -8 as 1792, -2048
        {0x0D, 0x07, {-1, 4, 19, 4, 0, 0, 0, 0}},                          // shift 13 acts as 9: 56
    };
    for (const Case& c : cases) {
        Rig r;
        r.block(0x1000, {c.header, 0, c.data});
        r.play(1, 0x1000);
        r.run(8);
        check_seq(__LINE__ - 1, r.voice1(8), c.want);
    }
    // Between samples: pitch 800h, so every other tick the Gauss index is 80h.
    Rig r;
    r.block(0x1000, {0x10, 0, 0x01});
    r.play(1, 0x1000, 0x800);
    r.run(8);
    CHECK_SEQ(r.voice1(8), {-1, 26, 303, 1021, 1719, 1947, 1912, 1852});
}

// Loop start, end and repeat; end without repeat; ENDX and LSAX; pitch above 4000h.
void test_loops() {
    for (uint16_t pitch : {uint16_t{0x4000}, uint16_t{0x8000}}) {  // 8000h plays as 4000h: 7 ticks a block
        Rig r;
        r.block(0x1000, {0x00, 0x04});  // loop start
        r.block(0x1010, {0x00, 0x03});  // end, repeat
        r.play(1, 0x1000, pitch);
        r.run(13);
        CHECK_EQ(r.r(kEndx), 0);
        CHECK_EQ(r.r(voice(1, kLoop)), 0x200);
        r.run(1);
        CHECK_EQ(r.r(kEndx), 2);
        CHECK_EQ(r.r(voice(1, kEnvx)), 0x4000);  // still playing, back at 1000h
        r.w(kKeyOn, 2);
        CHECK_EQ(r.r(kEndx), 0);  // cleared by key on
    }
    Rig r;
    r.block(0x1020, {0x00, 0x01});  // end, no repeat: release at level 0
    r.play(1, 0x1020, 0x4000);
    r.w(voice(1, kLoop), 0x300);    // where it jumps to
    r.block(0x1800, {0x00, 0x00});
    r.run(6);
    CHECK_EQ(r.r(kEndx), 0);
    CHECK_EQ(r.r(voice(1, kEnvx)), 0x4000);
    r.run(1);
    CHECK_EQ(r.r(kEndx), 2);
    CHECK_EQ(r.r(voice(1, kEnvx)), 0);
    CHECK_EQ(r.r(voice(1, kLoop)), 0x300);  // no loop start in either block
}

// ENVX through attack, decay, sustain and release.
void test_adsr() {
    Rig r;
    // Attack linear shift 0 step 0; decay shift 4 to sustain level 7 (4000h); sustain linear
    // decreasing shift 8 step 0; release exponential shift 10.
    r.w(voice(1, kAdsr1), 0x0047);
    r.w(voice(1, kAdsr2), 0x482A);
    r.w(kKeyOn, 2);
    std::vector<int> got;
    uint32_t at = 0;
    for (uint32_t tick : {1u, 2u, 3u, 4u, 5u, 10u, 20u, 50u, 100u, 150u}) {
        r.run(tick - at);
        at = tick;
        got.push_back(r.rs(voice(1, kEnvx)));
    }
    CHECK_SEQ(got, {14336, 28672, 32767, 31744, 30752, 26241, 19107, 14705, 11505, 8305});
    r.w(kKeyOff, 2);
    got.clear();
    for (uint32_t tick : {151u, 152u, 160u, 200u, 300u}) {
        r.run(tick - at);
        at = tick;
        got.push_back(r.rs(voice(1, kEnvx)));
    }
    CHECK_SEQ(got, {8301, 8297, 8265, 8126, 7826});

    // Exponential attack, shift 8: +56 a tick, then +14 once above 6000h.
    Rig e;
    e.w(voice(1, kAdsr1), 0xA000);
    e.w(kKeyOn, 2);
    got.clear();
    at = 0;
    for (uint32_t tick : {1u, 100u, 438u, 439u, 440u, 441u}) {
        e.run(tick - at);
        at = tick;
        got.push_back(e.rs(voice(1, kEnvx)));
    }
    CHECK_SEQ(got, {56, 5600, 24528, 24584, 24598, 24612});

    // Sustain and release rates of all ones never step: sustain level 1 (800h) holds.
    Rig f;
    f.w(voice(1, kAdsr1), 0x0000);
    f.w(voice(1, kAdsr2), 0x7FDF);
    f.w(kKeyOn, 2);
    f.run(10);
    CHECK_EQ(f.rs(voice(1, kEnvx)), 2048);
    f.w(kKeyOff, 2);
    f.run(40);
    CHECK_EQ(f.rs(voice(1, kEnvx)), 2048);
}

// Volume sweeps, read back as the current volume; direct volumes are the value times two.
void test_sweep() {
    Rig r;
    r.w(voice(1, kVolL), 0x8020);  // linear increase, shift 8 step 0: +56 a tick up to 7FFFh
    r.w(voice(1, kVolR), 0x3FFF);
    r.w(kMainVol, 0x1234);
    r.run(1);
    CHECK_EQ(r.rs(kVoiceCur + 4), 56);
    CHECK_EQ(r.rs(kVoiceCur + 6), 0x7FFE);
    CHECK_EQ(r.r(kMainCur), 0x2468);
    r.run(1);
    CHECK_EQ(r.rs(kVoiceCur + 4), 112);
    r.run(583);
    CHECK_EQ(r.rs(kVoiceCur + 4), 32760);
    r.run(1);
    CHECK_EQ(r.rs(kVoiceCur + 4), 32767);
    r.run(100);
    CHECK_EQ(r.rs(kVoiceCur + 4), 32767);
    // Exponential decrease, shift 9, from 7FFEh.
    r.w(voice(1, kVolR), 0xE024);
    std::vector<int> got;
    uint32_t at = 0;
    for (uint32_t tick : {1u, 2u, 10u, 50u}) {
        r.run(tick - at);
        at = tick;
        got.push_back(r.rs(kVoiceCur + 6));
    }
    CHECK_SEQ(got, {32735, 32704, 32456, 31233});
}

void test_noise() {
    Rig r;
    r.w(kCtrl, 0xFC00);  // noise shift 15 step 0: a new bit every tick
    r.w(kNoise, 2);
    r.play(1, 0x1000);
    r.run(24);
    CHECK_SEQ(r.voice1(24), {0, 1, 3, 7, 15, 31, 63, 127, 255, 511, 1023, 2047, 4094, 8189, 16378, -12, -24, -47,
                             -93, -185, -369, -737, -1473, -2946});
    Rig s;
    s.w(kCtrl, 0xF500);  // shift 13 step 1
    s.w(kNoise, 2);
    s.play(1, 0x1000);
    s.run(24);
    CHECK_SEQ(s.voice1(24), {0, 0, 0, 1, 1, 1, 3, 3, 3, 7, 7, 7, 15, 15, 15, 15, 31, 31, 31, 63, 63, 63, 127, 127});
}

// Voice 1's pitch scaled by voice 0's output: it reaches its block's end on tick 27, not 28.
void test_pmon() {
    for (bool on : {true, false}) {
        Rig r;
        r.block(0x1000, {0x00, 0x00, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11});
        r.block(0x2000, {0x00, 0x03});
        if (on) r.w(kPmon, 2);
        r.play(0, 0x1000);  // 4096 every sample: from tick 4 its output is 2038, so voice 1 steps 4350
        r.play(1, 0x2000);
        r.run(on ? 26 : 27);
        CHECK_EQ(r.r(kEndx) & 2, 0);
        r.run(1);
        CHECK_EQ(r.r(kEndx) & 2, 2);
    }
}

void test_registers() {
    Rig r;
    r.w(voice(5, kVolL), 0x1234);
    r.w(voice(23, kPitch), 0x0ABC);
    r.w(voice(2, kEnvx), 0x5555);
    r.w(voice(2, kLoop), 0x0123);
    r.w(0xDA0, 0xBEEF);  // psx-spx: unused, but read/write
    CHECK_EQ(r.r(voice(5, kVolL)), 0x1234);
    CHECK_EQ(r.r(voice(23, kPitch)), 0x0ABC);
    CHECK_EQ(r.r(voice(2, kEnvx)), 0x5555);
    CHECK_EQ(r.r(voice(2, kLoop)), 0x0123);
    CHECK_EQ(r.r(0xDA0), 0xBEEF);

    r.w(kCtrl, 0xC035);  // SPUSTAT: SPUCNT bits 0-5, bit 7 as bit 5, bit 9 for DMA read
    CHECK_EQ(r.r(kStat), 0x02B5);
    r.w(kCtrl, 0xC022);
    CHECK_EQ(r.r(kStat), 0x01A2);
    r.w(kCtrl, 0xC000);
    r.w(kRamCtrl, 0x0004);
    r.run(0xFF);
    CHECK_EQ(r.r(kStat), 0x0000);
    r.run(1);
    CHECK_EQ(r.r(kStat), 0x0800);  // writing the capture buffers' second half

    // 8-bit writes: to an odd address ignored, to an even one a 16-bit write.
    r.w(kIrqAddr, 0xABCD);
    r.spu.write(kIrqAddr, 0x12u << 8, 0xFF00);
    CHECK_EQ(r.r(kIrqAddr), 0xABCD);
    r.spu.write(kIrqAddr, 0x34, 0xFF);
    CHECK_EQ(r.r(kIrqAddr), 0x0034);

    // One 32-bit key on: voices 0 and 17; voice 18 stays off. Then 17 released.
    for (uint32_t i : {0u, 17u, 18u}) r.w(voice(i, kAdsr2), 0x0001);  // release linear shift 1
    r.spu.write(kKeyOn, 1u | 2u << 16, 0xFFFFFFFF);
    r.run(1);
    CHECK_EQ(r.r(voice(0, kEnvx)), 14336);
    CHECK_EQ(r.r(voice(17, kEnvx)), 14336);
    CHECK_EQ(r.r(voice(18, kEnvx)), 0);
    r.w(kKeyOff + 2, 2);
    r.run(1);
    CHECK_EQ(r.r(voice(0, kEnvx)), 28672);
    CHECK_EQ(r.r(voice(17, kEnvx)), 14336 - (8 << 10));  // release: -8 shifted by 11 - 1
}

// The FIFO, DMA and the IRQ on transfers, voices and capture writes.
void test_transfers_and_irq() {
    Rig r;
    r.w(kTransferAddr, 0x200);  // byte 1000h
    for (uint16_t v : {0x1111, 0x2222, 0x3333}) r.w(kFifo, v);
    CHECK_EQ(r.ram16(0x1000), 0);
    r.w(kCtrl, 0xC010);  // manual write
    CHECK_EQ(r.ram16(0x1000), 0x1111);
    CHECK_EQ(r.ram16(0x1004), 0x3333);
    r.w(kFifo, 0x4444);
    r.w(kCtrl, 0xC010);  // the next block goes on where the last ended
    CHECK_EQ(r.ram16(0x1006), 0x4444);
    for (uint32_t i = 0; i < 33; ++i) r.w(kFifo, static_cast<uint16_t>(0x100 + i));  // the 33rd is dropped
    r.w(kCtrl, 0xC010);
    CHECK_EQ(r.ram16(0x1008 + 2 * 31), 0x11F);
    CHECK_EQ(r.ram16(0x1008 + 2 * 32), 0);

    r.w(kTransferAddr, 0x400);  // DMA: halfwords low first
    r.spu.dma_write(0xBBBBAAAA);
    r.spu.dma_write(0xDDDDCCCC);
    CHECK_EQ(r.ram16(0x2000) & 0xFFFF, 0xAAAA);
    CHECK_EQ(r.ram16(0x2006) & 0xFFFF, 0xDDDD);
    r.w(kTransferAddr, 0x400);
    CHECK_EQ(r.spu.dma_read(), 0xBBBBAAAAu);

    // IRQ 9 when a transfer writes the IRQ address, only with SPUCNT bits 15 and 6.
    r.w(kIrqAddr, 0x201);  // byte 1008h
    r.w(kCtrl, 0x4040);    // IRQ on, SPU off
    r.w(kTransferAddr, 0x200);
    for (int i = 0; i < 8; ++i) r.w(kFifo, 0);
    r.w(kCtrl, 0x4050);
    CHECK(!r.irq9());
    r.w(kCtrl, 0xC040);
    r.w(kTransferAddr, 0x200);
    for (int i = 0; i < 4; ++i) r.w(kFifo, 0);
    r.w(kCtrl, 0xC050);
    CHECK(!r.irq9());  // 1000h-1007h
    for (int i = 0; i < 4; ++i) r.w(kFifo, 0);
    r.w(kCtrl, 0xC050);
    CHECK(r.irq9());
    CHECK_EQ(r.r(kStat) & 0x40, 0x40);
    r.w(kCtrl, 0xC000);  // acknowledged
    CHECK_EQ(r.r(kStat) & 0x40, 0);

    // A voice reading the block that holds the IRQ address; the next block doesn't.
    Rig v;
    v.w(kCtrl, 0xC040);
    v.w(kIrqAddr, 0x3008 / 8);
    v.play(1, 0x3010);
    CHECK(!v.irq9());
    v.play(2, 0x3000);
    CHECK(v.irq9());

    // Capture writes, only with RAM control bits 2-3 set: voice 1's slot 4 is at 0808h.
    for (uint16_t ram_ctrl : {uint16_t{0}, uint16_t{4}}) {
        Rig c;
        c.w(kRamCtrl, ram_ctrl);
        c.w(kIrqAddr, 0x0808 / 8);
        c.w(kCtrl, 0xC040);
        c.run(4);
        CHECK(!c.irq9());
        c.run(1);
        CHECK_EQ(c.irq9(), ram_ctrl != 0);
    }
}

// The CD input: mixed by its volume and the main volume, captured before either.
void test_cd_mix() {
    Rig r;
    r.w(kCtrl, 0xC001);
    r.w(kCdVol, 0x4000);
    r.w(kCdVol + 2, 0x2000);
    r.w(kMainVol, 0x3FFF);
    r.w(kMainVol + 2, 0x3FFF);
    r.spu.cd_input(12345, -12345);
    r.spu.cd_input(0x7FFF, -0x8000);
    r.run(3);
    const std::vector<int> out(r.spu.output().begin(), r.spu.output().end());
    CHECK_SEQ(out, {6171, -3087, 16382, -8192, 0, 0});
    CHECK_SEQ(r.captured(0x000, 3), {12345, 0x7FFF, 0});
    CHECK_SEQ(r.captured(0x400, 3), {-12345, -0x8000, 0});

    r.spu.output().clear();
    r.w(kCtrl, 0xC000);  // CD input off: silent, still captured
    r.spu.cd_input(1000, 2000);
    r.run(1);
    CHECK_SEQ(std::vector<int>(r.spu.output().begin(), r.spu.output().end()), {0, 0});
    CHECK_EQ(r.ram16(0x006), 1000);

    // A voice: its sample by its volume, then by the main volume; SPUCNT bit 14 mutes it.
    Rig v;
    v.w(kMainVol, 0x3FFF);
    v.w(kMainVol + 2, 0x3FFF);
    v.w(voice(1, kVolL), 0x3FFF);
    v.w(voice(1, kVolR), 0x2000);
    v.block(0x1000, {0x10, 0, 0x01});
    v.w(kCtrl, 0xC000);
    v.play(1, 0x1000);
    v.run(4);
    const std::vector<int> c = v.voice1(4);
    for (uint32_t k = 0; k < 4; ++k) {
        CHECK_EQ(v.spu.output()[2 * k], (c[k] * 0x7FFE >> 15) * 0x7FFE >> 15);
        CHECK_EQ(v.spu.output()[2 * k + 1], (c[k] * 0x4000 >> 15) * 0x7FFE >> 15);
    }
    v.w(kCtrl, 0x8000);
    v.run(1);
    CHECK_EQ(v.spu.output()[8], 0);
    CHECK(v.voice1(5)[4] != 0);
}

// Reverb out of a work area filled with 4000h (writes off), resampled to 44100 Hz: 16383 and
// 16381 by turns once the filter is full.
void test_reverb_output() {
    Rig r;
    r.w(kEsa, 0x1000);  // the work area from byte 8000h
    for (uint32_t a = 0x8000; a < Spu::kRamBytes; a += 2) r.set16(a, 0x4000);
    r.w(kReverbVol, 0x7FFF);
    r.w(kReverbVol + 2, 0x7FFF);
    r.w(kCtrl, 0xC000);
    r.run(46);
    std::vector<int> left, right;
    for (uint32_t k = 0; k < 46; ++k) {
        left.push_back(r.spu.output()[2 * k]);
        right.push_back(r.spu.output()[2 * k + 1]);
    }
    CHECK_SEQ(std::vector<int>(left.begin(), left.begin() + 4), {0, -1, 0, 0});
    CHECK_SEQ(std::vector<int>(left.begin() + 38, left.end()), {16383, 16381, 16383, 16381, 16383, 16381, 16383, 16381});
    CHECK(right == left);
    CHECK_EQ(r.ram16(0x8000), 0x4000);  // nothing written
    CHECK_EQ(r.ram16(0x8040), 0x4000);
}

// Reverb writes: mLSAME 800h bytes ahead of the buffer address, fed by the CD input at 4000h
// through vLIN and vIIR (both 7FFFh); each step's value lands 2 bytes after the last.
void test_reverb_trail() {
    Rig r;
    r.w(kEsa, 0x1000);
    r.w(kReverb + 2 * 10, 0x100);   // mLSAME
    r.w(kReverb + 2 * 2, 0x7FFF);   // vIIR
    r.w(kReverb + 2 * 30, 0x7FFF);  // vLIN
    r.w(kCdVol, 0x7FFF);
    r.w(kCtrl, 0xC085);  // reverb writes on, CD input to the mix and to reverb
    for (int i = 0; i < 200; ++i) r.spu.cd_input(0x4000, 0);
    r.run(200);
    CHECK_SEQ(r.captured(0x8800, 12), {-1, -1, -5, 10, -39, 92, -214, 450, -1028, 12284, 17407, 15928});
    CHECK_SEQ(r.captured(0x8800 + 2 * 20, 4), {16380, 16380, 16380, 16380});
    CHECK_SEQ(r.captured(0x8800 + 2 * 90, 4), {16380, 16380, 16380, 16380});
    CHECK_EQ(r.ram16(0x8800 + 2 * 100), 0);  // not reached yet
}

// DMA channel 4 through the system: RAM to sound RAM and back.
void test_dma() {
    std::string log;
    System sys([](void* l, const char* line) { *static_cast<std::string*>(l) += line; }, &log);
    Bus& bus = sys.bus();
    for (uint32_t i = 0; i < 32; ++i) bus.write32(0x80001000 + 4 * i, 0x01000100u * i + 0x00020001u);
    uint32_t dpcr = 0;
    bus.read32(0x1F8010F0, &dpcr);
    bus.write32(0x1F8010F0, dpcr | 0x80000);  // channel 4 on
    bus.write16(0x1F801DAA, 0xC020);          // DMA write
    bus.write16(0x1F801DA6, 0x0400);          // byte 2000h
    bus.write32(0x1F8010C0, 0x1000);
    bus.write32(0x1F8010C4, 0x00020010);      // 2 blocks of 10h words
    bus.write32(0x1F8010C8, 0x01000201);      // from RAM, sync mode 1, started
    const auto& ram = sys.spu().ram();
    CHECK_EQ(ram[0x2000] | ram[0x2001] << 8, 0x0001);
    CHECK_EQ(ram[0x2002] | ram[0x2003] << 8, 0x0002);
    CHECK_EQ(ram[0x207C] | ram[0x207D] << 8, 0x1F01);  // the last word, 1F021F01h
    CHECK_EQ(ram[0x2080] | ram[0x2081] << 8, 0);
    bus.write16(0x1F801DAA, 0xC030);  // DMA read
    bus.write16(0x1F801DA6, 0x0400);
    bus.write32(0x1F8010C0, 0x3000);
    bus.write32(0x1F8010C8, 0x01000200);
    for (uint32_t i = 0; i < 32; ++i) {
        uint32_t v = 0;
        bus.read32(0x80003000 + 4 * i, &v);
        CHECK_EQ(v, 0x01000100u * i + 0x00020001u);
    }
    CHECK(log.find("no device") == std::string::npos);
    uint16_t stat = 0;
    bus.read16(0x1F801DAE, &stat);
    CHECK_EQ(stat, 0x2B0);
}

// XA-ADPCM sectors: stereo 4-bit at 37800 Hz, mono 8-bit at 18900 Hz, and filter 1 carried
// across blocks, through the zigzag resampler (which starts empty).
void test_xa() {
    std::vector<uint8_t> raw(2352, 0);
    raw[19] = 0x01;  // stereo, 37800 Hz, 4-bit
    for (uint32_t g = 0; g < 18; ++g) {
        for (uint32_t j = 0; j < 112; ++j) raw[24 + g * 128 + 16 + j] = 0xF1;  // left 1 (1000h), right -1
    }
    XaDecoder xa;
    std::vector<int16_t> out;
    xa.decode(raw.data(), &out);
    CHECK_EQ(out.size(), 2u * 2352);
    std::vector<int> got(out.begin(), out.begin() + 14);
    CHECK_SEQ(got, {0, 0, 0, 0, 0, 0, -1, 1, 0, 0, 5, -5, -4, 4});
    CHECK_SEQ(std::vector<int>(out.begin() + 40, out.begin() + 46), {3711, -3711, 3709, -3709, 3716, -3716});
    CHECK_SEQ(std::vector<int>(out.end() - 4, out.end()), {3713, -3713, 3713, -3713});

    raw.assign(2352, 0);
    raw[19] = 0x14;  // mono, 18900 Hz, 8-bit
    for (uint32_t g = 0; g < 18; ++g) {
        for (uint32_t j = 0; j < 112; ++j) raw[24 + g * 128 + 16 + j] = 0x10;  // 1000h
    }
    XaDecoder xa8;
    out.clear();
    xa8.decode(raw.data(), &out);
    CHECK_EQ(out.size(), 2u * 4704);
    CHECK_SEQ(std::vector<int>(out.end() - 4, out.end()), {3713, 3713, 3713, 3713});
    CHECK_EQ(out[0], 0);

    raw.assign(2352, 0);
    raw[19] = 0x14;  // mono, 18900 Hz, 8-bit: only block 1 of each group, 1000h
    for (uint32_t g = 0; g < 18; ++g) {
        for (uint32_t j = 0; j < 28; ++j) raw[24 + g * 128 + 16 + 1 + j * 4] = 0x10;
    }
    XaDecoder xb;
    out.clear();
    xb.decode(raw.data(), &out);
    CHECK_EQ(out.size(), 2u * 4704);
    got.clear();
    for (uint32_t f = 0; f < 200; f += 10) got.push_back(out[2 * f]);
    CHECK_SEQ(got, {0, 0, 0, 0, 0, 0, 0, -5, 3697, 3713, 3711, 3713, 3715, 3708, 3611, -4, 0, 0, 0, 0});

    raw.assign(2352, 0);
    raw[19] = 0x00;  // mono, 37800 Hz, 4-bit
    for (uint32_t g = 0; g < 18; ++g) {
        for (uint32_t h = 4; h < 12; ++h) raw[24 + g * 128 + h] = 0x10;  // filter 1, shift 0
    }
    raw[24 + 16] = 0x01;  // the first sample: 1000h
    XaDecoder xa1;
    out.clear();
    xa1.decode(raw.data(), &out);
    CHECK_EQ(out.size(), 2u * 4704);
    got.clear();
    for (uint32_t f = 0; f < 40; f += 4) got.push_back(out[2 * f]);
    CHECK_SEQ(got, {0, 1, 26, 2208, 3004, 2449, 1966, 1573, 1258, 1014});
}

}  // namespace

int main() {
    test_tables();
    test_adpcm();
    test_loops();
    test_adsr();
    test_sweep();
    test_noise();
    test_pmon();
    test_registers();
    test_transfers_and_irq();
    test_cd_mix();
    test_reverb_output();
    test_reverb_trail();
    test_dma();
    test_xa();
    return check_result();
}
