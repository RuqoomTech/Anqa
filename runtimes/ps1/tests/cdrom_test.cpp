// The CD-ROM controller (#87) through the bus, on synthetic discs built in memory (never game
// data): a 30-sector Mode 2 data track whose user bytes say which sector they are (sector 20
// is an XA audio sector), then two audio tracks with 2-second pregaps, as in the owner's
// Ridge Racer CUE. Every INT is checked on its exact cycle and not one before. The audio the
// drive sends the SPU (#90) is checked at the SPU's output, frame by frame.
#include "check.h"
#include "synth_disc.h"
#include "system.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <initializer_list>
#include <utility>

using namespace anqa::ps1;
using namespace anqa::ps1::synth;

namespace {

constexpr uint32_t kBase = 0x1F801800;
constexpr uint64_t P = Cdrom::kSectorSingle;
constexpr uint32_t kDataSectors = 30, kXaSector = 20;

const char* kCue =
    "FILE \"data.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
    "FILE \"a2.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n"
    "FILE \"a3.bin\" BINARY\n  TRACK 03 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n";

Bytes user(uint32_t lba) {
    Bytes u(kDataBytes);
    for (uint32_t i = 0; i < kDataBytes; i++) u[i] = static_cast<uint8_t>(lba * 7 + i * 3);
    return u;
}

// The raw sector: its user bytes, and the bytes after them (EDC/ECC on a real disc) filled
// too, so the data FIFO's padding byte is told apart from its neighbours.
Bytes raw(uint32_t lba) {
    Bytes s = data_sector(lba, user(lba).data(), 2, lba == kXaSector);
    for (size_t i = 24 + kDataBytes; i < s.size(); i++) s[i] = static_cast<uint8_t>(i);
    if (lba == kXaSector) s[18] = s[22] = 0x64;  // Form 2, audio, real-time
    return s;
}

enum class Kind { None, Data, Audio };

struct Rig {
    Files files;
    std::string log;  // the System's log lines
    System sys{[](void* rig, const char* line) { static_cast<Rig*>(rig)->log += line + std::string("\n"); }, this};

    explicit Rig(Kind kind) {
        if (kind == Kind::Data) {
            Bytes& d = files.bytes["data.bin"];
            for (uint32_t lba = 0; lba < kDataSectors; lba++) {
                const Bytes s = raw(lba);
                d.insert(d.end(), s.begin(), s.end());
            }
            files.bytes["a2.bin"] = audio_file(2, 160);
            files.bytes["a3.bin"] = audio_file(3, 155);
            sys.insert_disc(open_disc(files, kCue));
        } else if (kind == Kind::Audio) {
            files.bytes["a.bin"] = audio_file(1, 100);
            sys.insert_disc(open_disc(files, "FILE \"a.bin\" BINARY\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n"));
        }
        out(0, 1);
        out(2, 0x1F);  // every INT enabled
        out(0, 0);
    }

    uint64_t now() { return sys.now(); }
    void out(uint32_t port, uint8_t v) { sys.bus().write8(kBase + port, v); }
    uint8_t in(uint32_t port) {
        uint8_t v = 0;
        sys.bus().read8(kBase + port, &v);
        return v;
    }
    void send(uint8_t cmd, std::initializer_list<uint8_t> params = {}) {
        out(0, 0);
        for (uint8_t p : params) out(2, p);
        out(1, cmd);
    }
    uint8_t int_type() {
        out(0, 1);
        const uint8_t v = in(3) & 7;
        out(0, 0);
        return v;
    }
    void ack() {
        out(0, 1);
        out(3, 0x07);
        out(0, 0);
    }
    Bytes response() {
        Bytes r;
        while (in(0) & 0x20) r.push_back(in(1));
        return r;
    }
    bool irq2() { return sys.irq().read(Irq::kStat) & 4; }
    // The SPU's CD input on at 7FFFh, the main volume 7FFEh (3FFFh, direct).
    void spu_on() {
        Bus& bus = sys.bus();
        bus.write16(0x1F801DAA, 0xC001);
        for (uint32_t port : {0x1F801DB0u, 0x1F801DB2u}) bus.write16(port, 0x7FFF);
        for (uint32_t port : {0x1F801D80u, 0x1F801D82u}) bus.write16(port, 0x3FFF);
    }
    const std::vector<int16_t>& sound() { return sys.spu().output(); }
    bool silent(size_t from, size_t to) {  // frames [from, to) of the SPU's output
        return std::all_of(sound().begin() + 2 * from, sound().begin() + 2 * to, [](int16_t v) { return v == 0; });
    }

    // Runs to cycle `at`: no INT before it, INT `type` there. Returns its response, and
    // acknowledges it unless `keep`.
    Bytes expect(int line, uint64_t at, uint8_t type, bool keep = false) {
        if (at <= now()) {
            std::fprintf(stderr, "cdrom_test.cpp:%d: cycle %llu already passed\n", line, static_cast<unsigned long long>(at));
            CHECK(false);
            return {};
        }
        sys.run(at - 1 - now());
        const uint8_t early = int_type();
        sys.run(1);
        const uint8_t got = int_type();
        if (early != 0 || got != type) {
            std::fprintf(stderr, "cdrom_test.cpp:%d: INT%u a cycle early, INT%u on time (want INT%u)\n", line, early, got, type);
            CHECK(false);
        }
        Bytes r = response();
        if (!keep) ack();
        return r;
    }
    // A command answered by its first response kAckMotorOn later (the motor on).
    Bytes call(int line, uint8_t cmd, std::initializer_list<uint8_t> params = {}, uint8_t type = 3) {
        send(cmd, params);
        return expect(line, now() + Cdrom::kAckMotorOn, type);
    }
    // Setloc to `lba` and a read command; returns the cycle the seek ends, a sector period
    // before the first INT1.
    uint64_t start_read(int line, uint32_t lba, uint8_t cmd = 0x06) {
        const Msf m = lba_to_msf(lba);
        call(line, 0x02, {bcd(m.m), bcd(m.s), bcd(m.f)});
        call(line, cmd);
        return now() + Cdrom::kSeek;
    }
    Bytes data(size_t n) {
        Bytes d;
        for (size_t i = 0; i < n; i++) d.push_back(in(2));
        return d;
    }
};

void check_bytes(int line, const Bytes& got, const Bytes& want) {
    if (got == want) return;
    std::fprintf(stderr, "cdrom_test.cpp:%d: got", line);
    for (uint8_t b : got) std::fprintf(stderr, " %02x", b);
    std::fprintf(stderr, ", want");
    for (uint8_t b : want) std::fprintf(stderr, " %02x", b);
    std::fprintf(stderr, "\n");
    CHECK(false);
}
#define CHECK_BYTES(got, ...) check_bytes(__LINE__, got, Bytes __VA_ARGS__)

// The ports, the FIFOs' status bits, Getstat's timing and IRQ 2.
void test_ports() {
    Rig r(Kind::Data);
    r.out(0, 1);
    r.out(2, 0);  // every INT off for now
    CHECK_EQ(r.in(0), 0x19);  // bank 1, parameter FIFO empty and not full
    CHECK_EQ(r.in(3), 0xE0);  // HINTSTS: no INT, bits 5-7 set
    r.out(0, 0);
    CHECK_EQ(r.in(0), 0x18);
    CHECK_EQ(r.in(3), 0xE0);  // HINTMSK

    for (int i = 0; i < 17; i++) r.out(2, static_cast<uint8_t>(i));  // the 17th is dropped
    CHECK_EQ(r.in(0), 0x00);  // not empty, full
    r.out(0, 1);
    r.out(3, 0x40);  // HCLRCTL bit 6: the parameter FIFO cleared
    r.out(0, 0);
    CHECK_EQ(r.in(0), 0x18);

    // Getstat with IRQ 2 masked: the INT comes, the IRQ doesn't, until it's enabled.
    r.send(0x01);
    const uint64_t t = r.now() + Cdrom::kAckMotorOn;
    CHECK_BYTES(r.expect(__LINE__, t, 3, true), {0x02});
    CHECK(!r.irq2());
    CHECK_EQ(r.in(0) & 0x20, 0);  // the response read
    CHECK_EQ(r.in(1), 0);         // past it: 00h
    r.out(0, 1);
    r.out(2, 0x1F);
    r.out(0, 0);
    CHECK_EQ(r.in(3), 0xFF);
    CHECK(r.irq2());
    r.sys.bus().write32(0x1F801070, ~4u);  // I_STAT acknowledged
    r.ack();
    CHECK(!r.irq2());

    // Enabled: the IRQ on the INT's cycle; a 16-bit read of 1F801800h takes a response byte.
    r.send(0x01);
    const uint64_t t2 = r.now() + Cdrom::kAckMotorOn;
    r.sys.run(t2 - 1 - r.now());
    CHECK(!r.irq2());
    r.sys.run(1);
    CHECK(r.irq2());
    uint16_t v = 0;
    r.sys.bus().read16(kBase, &v);
    CHECK_EQ(v, 0x0238);  // status (bank 0, response ready), then the response's 02h
}

void test_no_disc() {
    Rig r(Kind::None);
    r.send(0x01);
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x00});  // the motor off
    r.send(0x02, {0x00, 0x02, 0x00});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 5), {0x01, 0x80});
    r.send(0x06);
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 5), {0x01, 0x80});
    r.send(0x1A);  // GetID: INT3, then INT5 "no disk"
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x00});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kGetIdSecond, 5), {0x08, 0x40, 0, 0, 0, 0, 0, 0});
    r.send(0x0A);  // Init works, the motor stays off
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckInit, 3), {0x00});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x00});
    r.send(0x19, {0x20});  // Test works too
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x94, 0x11, 0x18, 0xC0});
}

void test_id_and_errors() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x19, {0x20}), {0x94, 0x11, 0x18, 0xC0});
    CHECK_BYTES(r.call(__LINE__, 0x1A), {0x02});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kGetIdSecond, 2), {0x02, 0x00, 0x20, 0x00, 0x53, 0x43, 0x45, 0x41});

    CHECK_BYTES(r.call(__LINE__, 0x1E, {}, 5), {0x03, 0x40});  // ReadTOC: not on a vC0 drive
    CHECK_BYTES(r.call(__LINE__, 0x00, {}, 5), {0x03, 0x40});
    CHECK_BYTES(r.call(__LINE__, 0x01, {0x00}, 5), {0x03, 0x20});
    CHECK_BYTES(r.call(__LINE__, 0x02, {0x00, 0x02}, 5), {0x03, 0x20});
    CHECK_BYTES(r.call(__LINE__, 0x19, {}, 5), {0x03, 0x20});
    CHECK_BYTES(r.call(__LINE__, 0x19, {0x21}, 5), {0x03, 0x10});
    CHECK_BYTES(r.call(__LINE__, 0x19, {0x20, 0x00}, 5), {0x03, 0x10});
    CHECK_BYTES(r.call(__LINE__, 0x02, {0x00, 0x60, 0x00}, 5), {0x03, 0x10});
    CHECK_BYTES(r.call(__LINE__, 0x02, {0x00, 0x02, 0x75}, 5), {0x03, 0x10});
    CHECK_BYTES(r.call(__LINE__, 0x02, {0x0A, 0x00, 0x00}, 5), {0x03, 0x10});
    CHECK_BYTES(r.call(__LINE__, 0x14, {0x04}, 5), {0x03, 0x10});
    CHECK_BYTES(r.call(__LINE__, 0x14, {0x1A}, 5), {0x03, 0x10});
    CHECK_BYTES(r.call(__LINE__, 0x07, {}, 5), {0x03, 0x20});  // MotorOn, already on

    Rig a(Kind::Audio);
    CHECK_BYTES(a.call(__LINE__, 0x1A), {0x02});
    CHECK_BYTES(a.expect(__LINE__, a.now() + Cdrom::kGetIdSecond, 5), {0x0A, 0x90, 0, 0, 0, 0, 0, 0});
}

void test_read() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x00}), {0x02});  // 800h, single speed
    uint64_t t = r.start_read(__LINE__, 5) + P;
    CHECK_BYTES(r.expect(__LINE__, t, 1, true), {0x22});
    r.out(3, 0x80);  // BFRD
    CHECK(r.in(0) & 0x40);
    const Bytes u5 = user(5);
    CHECK(r.data(kDataBytes) == u5);
    CHECK_EQ(r.in(0) & 0x40, 0);
    CHECK_EQ(r.in(2), u5[0x7F8]);  // past the end, the byte at 800h-8
    CHECK_EQ(r.in(2), u5[0x7F8]);
    r.ack();

    t += P;  // the next sector, 16 bits at a time
    CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
    r.out(3, 0x80);
    Bytes d;
    for (uint32_t i = 0; i < kDataBytes / 2; i++) {
        uint16_t v = 0;
        r.sys.bus().read16(kBase + 2, &v);
        d.push_back(static_cast<uint8_t>(v)), d.push_back(static_cast<uint8_t>(v >> 8));
    }
    CHECK(d == user(6));
    r.out(3, 0x00);  // BFRD off: the FIFO emptied
    CHECK_EQ(r.in(0) & 0x40, 0);
    CHECK_EQ(r.in(2), 0);
    CHECK_BYTES(r.call(__LINE__, 0x10), {0x00, 0x02, 0x06, 0x02, 0x00, 0x00, 0x08, 0x00});  // GetlocL

    // An INT1 left unacknowledged holds the next sector and a new command; none is lost.
    t += P;
    CHECK_BYTES(r.expect(__LINE__, t, 1, true), {0x22});
    r.sys.run(3 * P);
    CHECK_EQ(r.int_type(), 1);
    r.send(0x01);
    r.sys.run(Cdrom::kAckMotorOn);
    CHECK_EQ(r.int_type(), 1);
    r.ack();  // the sector was due first, then Getstat, each kAfterAck after an acknowledge
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAfterAck, 1, true), {0x22});
    r.out(3, 0x80);
    const Bytes u8 = user(8);
    CHECK(r.data(4) == Bytes(u8.begin(), u8.begin() + 4));
    r.ack();
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAfterAck, 3), {0x22});

    // Pause, before the next sector: INT3 still shows reading, INT2 after psx-spx's time; no more sectors.
    CHECK_BYTES(r.call(__LINE__, 0x09), {0x22});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kPauseSingle, 2), {0x02});
    r.sys.run(3 * P);
    CHECK_EQ(r.int_type(), 0);
    CHECK_BYTES(r.call(__LINE__, 0x09), {0x02});  // already paused
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kPausePaused, 2), {0x02});
}

void test_whole_sectors_and_speed() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x20}), {0x02});  // 924h
    uint64_t t = r.start_read(__LINE__, 10, 0x1B) + P;    // ReadS
    CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
    r.out(3, 0x80);
    const Bytes s = raw(10);
    CHECK(r.data(0x924) == Bytes(s.begin() + 12, s.end()));
    CHECK_EQ(r.in(2), s[12 + 0x920]);  // past the end, the byte at 924h-4

    // Double speed: a sector every 225792 cycles, and the shorter Pause.
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x80}), {0x22});
    t = r.start_read(__LINE__, 12) + Cdrom::kSectorDouble;
    CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
    CHECK_BYTES(r.expect(__LINE__, t + Cdrom::kSectorDouble, 1), {0x22});
    CHECK_BYTES(r.call(__LINE__, 0x09), {0x22});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kPauseDouble, 2), {0x02});
}

// With XA-ADPCM on, the XA audio sector goes to the SPU, not to the CPU; off, it's read.
void test_xa_sector() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x40}), {0x02});
    uint64_t t = r.start_read(__LINE__, kXaSector - 1) + P;
    CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
    r.sys.run(t + P + 1 - r.now());  // past the XA sector: the buffer still holds the last one delivered
    r.out(3, 0x80);
    CHECK(r.data(kDataBytes) == user(kXaSector - 1));
    CHECK_BYTES(r.expect(__LINE__, t + 2 * P, 1), {0x22});
    CHECK_BYTES(r.call(__LINE__, 0x10), {0x00, 0x02, 0x21, 0x02, 0x00, 0x00, 0x08, 0x00});
    CHECK_BYTES(r.call(__LINE__, 0x09), {0x22});
    r.expect(__LINE__, r.now() + Cdrom::kPauseSingle, 2);

    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x00}), {0x02});
    t = r.start_read(__LINE__, kXaSector) + P;
    CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
    CHECK_BYTES(r.call(__LINE__, 0x10), {0x00, 0x02, 0x20, 0x02, 0x00, 0x00, 0x64, 0x00});
}

// XA-ADPCM sectors reach the SPU: with the filter on only Setfilter's file and channel, and
// never the CPU. ADPCTL bit 0 mutes XA.
void test_xa_audio() {
    for (const auto [file, channel] : {std::pair<uint8_t, uint8_t>{0, 0}, {1, 0}, {0, 1}}) {
        Rig r(Kind::Data);
        r.spu_on();
        CHECK_BYTES(r.call(__LINE__, 0x0D, {file, channel}), {0x02});
        CHECK_BYTES(r.call(__LINE__, 0x0E, {0x48}), {0x02});  // XA-ADPCM and its filter
        const uint64_t t = r.start_read(__LINE__, kXaSector - 1) + P;
        CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
        CHECK_BYTES(r.expect(__LINE__, t + 2 * P, 1), {0x22});  // sector 21: 20 went to the SPU or nowhere
        CHECK_EQ(r.silent(0, r.sound().size() / 2), file != 0 || channel != 0);
    }
    Rig m(Kind::Data);
    m.spu_on();
    m.out(0, 3);
    m.out(3, 0x01);  // XA muted
    m.out(0, 0);
    CHECK_BYTES(m.call(__LINE__, 0x0E, {0x40}), {0x02});
    const uint64_t t = m.start_read(__LINE__, kXaSector - 1) + P;
    CHECK_BYTES(m.expect(__LINE__, t, 1), {0x22});
    CHECK_BYTES(m.expect(__LINE__, t + 2 * P, 1), {0x22});
    CHECK(m.silent(0, m.sound().size() / 2));
}

// The first SPU frame made after CPU cycle `at`.
size_t frame(uint64_t at) { return static_cast<size_t>(at / Spu::kCyclesPerSample); }

// The drive's volume matrix: ATV0 (L to L), ATV1 (L to R), ATV2 (R to R), ATV3 (R to L).
using Atv = std::array<int32_t, 4>;
constexpr Atv kUnity = {0x80, 0, 0x80, 0};

// A CD-DA sector's 588 frames at the SPU's output from frame `f`, through the volume matrix
// (psx-spx: 80h is unity) and the SPU's CD and main volumes.
void check_sector(int line, const std::vector<int16_t>& out, size_t f, const Bytes& sector, const Atv& atv) {
    const auto spu = [](int32_t x) { return (std::clamp(x >> 7, -0x8000, 0x7FFF) * 0x7FFF >> 15) * 0x7FFE >> 15; };
    for (uint32_t i = 0; i < 588; ++i) {
        const int32_t sl = static_cast<int16_t>(sector[4 * i] | sector[4 * i + 1] << 8);
        const int32_t sr = static_cast<int16_t>(sector[4 * i + 2] | sector[4 * i + 3] << 8);
        const int32_t l = sl * atv[0] + sr * atv[3], r = sl * atv[1] + sr * atv[2];
        if (out.size() < 2 * (f + i + 1) || out[2 * (f + i)] != spu(l) || out[2 * (f + i) + 1] != spu(r)) {
            std::fprintf(stderr, "cdrom_test.cpp:%d: frame %u of the sector is wrong\n", line, i);
            CHECK(false);
            return;
        }
    }
}

// Play sends each sector's CD-DA to the SPU as it plays, through Mute and the volume matrix.
// Commands go right after a sector, so no INT holds one back.
void test_cd_audio() {
    Rig r(Kind::Audio);
    r.spu_on();
    CHECK_BYTES(r.call(__LINE__, 0x03, {0x01}), {0x02});
    const uint64_t t0 = r.now() + Cdrom::kSeek + P;  // sector k plays at t0 + k P
    r.sys.run(t0 + 2 * P + 1 - r.now());
    CHECK(r.silent(0, frame(t0)));
    check_sector(__LINE__, r.sound(), frame(t0), audio_sector(1, 0), kUnity);
    check_sector(__LINE__, r.sound(), frame(t0 + P), audio_sector(1, 1), kUnity);

    CHECK_BYTES(r.call(__LINE__, 0x0B), {0x82});  // Mute: sector 3 is sent silent
    r.sys.run(t0 + 4 * P + 1 - r.now());
    check_sector(__LINE__, r.sound(), frame(t0 + 2 * P), audio_sector(1, 2), kUnity);
    CHECK(r.silent(frame(t0 + 3 * P), frame(t0 + 4 * P)));

    const Atv atv = {0x00, 0x80, 0x00, 0x40};  // left to the right; the right, halved, to the left
    r.out(0, 2);
    r.out(2, atv[0]);
    r.out(3, atv[1]);
    r.out(0, 3);
    r.out(1, atv[2]);
    r.out(2, atv[3]);
    r.out(3, 0x00);  // ADPCTL: the matrix isn't applied yet
    r.out(0, 0);
    CHECK_BYTES(r.call(__LINE__, 0x0C), {0x82});  // Demute
    r.sys.run(t0 + 6 * P + 1 - r.now());
    check_sector(__LINE__, r.sound(), frame(t0 + 5 * P), audio_sector(1, 5), kUnity);
    r.out(0, 3);
    r.out(3, 0x20);  // ADPCTL: apply
    r.out(0, 0);
    r.sys.run(t0 + 8 * P + 1 - r.now());
    check_sector(__LINE__, r.sound(), frame(t0 + 7 * P), audio_sector(1, 7), atv);

    // An INT left unacknowledged holds no Play sector back: sector 9 plays on time, and the
    // head keeps its pace.
    r.send(0x01);
    r.expect(__LINE__, r.now() + Cdrom::kAckMotorOn, 3, true);  // Getstat's INT3, kept
    r.sys.run(t0 + 9 * P + P / 2 - r.now());
    r.ack();
    r.sys.run(t0 + 12 * P + 1 - r.now());
    check_sector(__LINE__, r.sound(), frame(t0 + 9 * P), audio_sector(1, 9), atv);
    check_sector(__LINE__, r.sound(), frame(t0 + 10 * P), audio_sector(1, 10), atv);
    CHECK_BYTES(r.call(__LINE__, 0x11), {0x01, 0x01, 0x00, 0x00, 0x13, 0x00, 0x02, 0x13});  // GetlocP: LBA 13

    // A data track plays as silence, though the head moves on.
    Rig d(Kind::Data);
    d.spu_on();
    CHECK_BYTES(d.call(__LINE__, 0x02, {0x00, 0x02, 0x00}), {0x02});
    CHECK_BYTES(d.call(__LINE__, 0x03), {0x02});
    d.sys.run(Cdrom::kSeek + 3 * P);
    CHECK_BYTES(d.call(__LINE__, 0x11), {0x01, 0x01, 0x00, 0x00, 0x03, 0x00, 0x02, 0x03});  // GetlocP: LBA 3
    CHECK(d.silent(0, d.sound().size() / 2));
}

void test_dma() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x00}), {0x02});
    const uint64_t t = r.start_read(__LINE__, 7) + P;
    CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
    r.out(3, 0x80);
    Bus& bus = r.sys.bus();
    uint32_t dpcr = 0;
    bus.read32(0x1F8010F0, &dpcr);
    bus.write32(0x1F8010F0, dpcr | 0x8000);  // channel 3 on
    bus.write32(0x1F8010B0, 0x1000);
    bus.write32(0x1F8010B4, 0x00010200);    // 200h words, as the BIOS reads a sector
    bus.write32(0x1F8010B8, 0x11000000);    // to RAM, sync mode 0, started
    Bytes got(kDataBytes);
    for (uint32_t i = 0; i < kDataBytes; i++) bus.read8(0x80001000 + i, &got[i]);
    CHECK(got == user(7));
    CHECK_EQ(r.in(0) & 0x40, 0);
}

// The TOC, seeks and where the head is.
void test_toc_and_seek() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x13), {0x02, 0x01, 0x03});
    CHECK_BYTES(r.call(__LINE__, 0x14, {0x00}), {0x02, 0x00, 0x06});  // the end: LBA 345, 00:06:45
    CHECK_BYTES(r.call(__LINE__, 0x14, {0x01}), {0x02, 0x00, 0x02});
    CHECK_BYTES(r.call(__LINE__, 0x14, {0x02}), {0x02, 0x00, 0x04});  // LBA 180, 00:04:30
    CHECK_BYTES(r.call(__LINE__, 0x14, {0x03}), {0x02, 0x00, 0x06});  // LBA 340, 00:06:40

    CHECK_BYTES(r.call(__LINE__, 0x02, {0x00, 0x04, 0x31}), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x15), {0x02});  // SeekL
    const uint64_t done = r.now() + Cdrom::kSeek;
    CHECK_BYTES(r.call(__LINE__, 0x01), {0x42});  // seeking
    CHECK_BYTES(r.expect(__LINE__, done, 2), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x11), {0x02, 0x01, 0x00, 0x00, 0x01, 0x00, 0x04, 0x31});  // GetlocP
    CHECK_BYTES(r.call(__LINE__, 0x02, {0x00, 0x04, 0x28}), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x16), {0x02});  // SeekP into the pregap: index 0, counting down
    r.expect(__LINE__, r.now() + Cdrom::kSeek, 2);
    CHECK_BYTES(r.call(__LINE__, 0x11), {0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x04, 0x28});
}

// Play: the status bit, the position moving, AutoPause's INT4 at the end of the track, and
// INT4 at the end of the disc without it.
void test_play() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x02}), {0x02});  // AutoPause
    CHECK_BYTES(r.call(__LINE__, 0x03, {0x02}), {0x02});
    uint64_t end = r.now() + Cdrom::kSeek + 10 * P;  // track 2 has 10 sectors after its pregap
    CHECK_BYTES(r.call(__LINE__, 0x01), {0x82});
    CHECK_BYTES(r.expect(__LINE__, end, 4), {0x02});
    // At track 3's pregap: index 0, 2 seconds before its start.
    CHECK_BYTES(r.call(__LINE__, 0x11), {0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x04, 0x40});

    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x00}), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x03, {0x03}), {0x02});
    end = r.now() + Cdrom::kSeek + 5 * P;  // track 3 has 5, then the disc ends
    CHECK_BYTES(r.expect(__LINE__, end, 4), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x11), {0x03, 0x01, 0x00, 0x00, 0x05, 0x00, 0x06, 0x45});
}

void test_motor_init_param() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x08), {0x02});  // Stop: the motor stops at INT2
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x00});
    r.send(0x01);
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x00});
    r.send(0x10);  // GetlocL with the motor off
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 5), {0x01, 0x80});
    r.send(0x07);  // MotorOn
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x00});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x02});

    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x80}), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x0D, {0x01, 0x02}), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x0F), {0x02, 0x80, 0x00, 0x01, 0x02});
    CHECK_BYTES(r.call(__LINE__, 0x0B), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x0C), {0x02});
    r.send(0x0A);  // Init: mode 20h
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckInit, 3), {0x02});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x0F), {0x02, 0x20, 0x00, 0x01, 0x02});
}

// After Stop, a read spins the motor up, taking a seek's time even without a Setloc to move
// to; and a Stop still answering when a read starts doesn't stop the motor. GetlocP says
// where the head is: the sector last read.
void test_after_stop() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x00}), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x08), {0x02});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x00});
    r.send(0x06);  // ReadN from LBA 0, the motor off
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x00});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek + P, 1), {0x22});
    CHECK_BYTES(r.call(__LINE__, 0x11), {0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00});  // GetlocP: LBA 0

    CHECK_BYTES(r.call(__LINE__, 0x08), {0x02});  // Stop, then a read before its INT2
    CHECK_BYTES(r.call(__LINE__, 0x06), {0x02});
    CHECK_BYTES(r.expect(__LINE__, r.now() + P, 1), {0x22});  // no INT2 before it, the motor on
    CHECK_BYTES(r.call(__LINE__, 0x11), {0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x02, 0x01});  // LBA 1
    CHECK_BYTES(r.expect(__LINE__, r.now() + P - Cdrom::kAckMotorOn, 1), {0x22});

    // A seek or Play after Stop spins the motor up too.
    CHECK_BYTES(r.call(__LINE__, 0x08), {0x02});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x00});
    r.send(0x15);
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x00});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x08), {0x02});
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek, 2), {0x00});
    r.send(0x03);
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kAckMotorOff, 3), {0x00});
    CHECK_BYTES(r.call(__LINE__, 0x01), {0x82});
}

// A read sent while a seek is still going starts when the seek ends, which answers no INT2.
void test_read_during_seek() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x00}), {0x02});
    CHECK_BYTES(r.call(__LINE__, 0x02, {0x00, 0x02, 0x04}), {0x02});  // LBA 4
    CHECK_BYTES(r.call(__LINE__, 0x15), {0x02});
    const uint64_t done = r.now() + Cdrom::kSeek;
    CHECK_BYTES(r.call(__LINE__, 0x06), {0x42});
    CHECK_BYTES(r.call(__LINE__, 0x01), {0x42});  // still seeking until the first sector
    CHECK_BYTES(r.expect(__LINE__, done + P, 1), {0x22});
    CHECK_BYTES(r.call(__LINE__, 0x10), {0x00, 0x02, 0x04, 0x02, 0x00, 0x00, 0x08, 0x00});
}

// A dump whose file fails mid-read (here, cut short): INT5 with a seek error, and the first
// failure logged.
void test_read_error() {
    Rig r(Kind::Data);
    CHECK_BYTES(r.call(__LINE__, 0x0E, {0x00}), {0x02});
    const uint64_t t = r.start_read(__LINE__, 2) + P;
    CHECK_BYTES(r.expect(__LINE__, t, 1), {0x22});
    r.files.bytes["data.bin"].resize(4 * kRawSectorBytes);  // sector 3 is now the last
    CHECK_BYTES(r.expect(__LINE__, t + P, 1), {0x22});
    CHECK_BYTES(r.expect(__LINE__, t + 2 * P, 5), {0x07, 0x04});
    r.out(3, 0x80);  // the buffer still holds sector 3
    CHECK(r.data(kDataBytes) == user(3));
    CHECK(r.log.find("cdrom: sector 4: ") != std::string::npos);

    r.start_read(__LINE__, 5);  // fails again, logged only once
    CHECK_BYTES(r.expect(__LINE__, r.now() + Cdrom::kSeek + P, 5), {0x07, 0x04});
    CHECK_EQ(r.log.find("cdrom:"), r.log.rfind("cdrom:"));
}

}  // namespace

int main() {
    test_ports();
    test_no_disc();
    test_id_and_errors();
    test_read();
    test_whole_sectors_and_speed();
    test_xa_sector();
    test_xa_audio();
    test_cd_audio();
    test_dma();
    test_toc_and_seek();
    test_play();
    test_motor_init_param();
    test_after_stop();
    test_read_during_seek();
    test_read_error();
    return check_result();
}
