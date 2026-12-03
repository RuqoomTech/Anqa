// The controller and memory card port (#88): SIO0's registers, each byte of the pad and
// memory card protocols, /ACK and IRQ 7 on their cycles, the blank card's format and the
// host input mapping. Expected values are worked out by hand from psx-spx ("Controllers and
// Memory Cards", "Serial Interfaces (SIO)"). At BAUD 0088h and MODE factor 1 a bit is 136
// cycles, a byte 1088; /ACK goes low 412 cycles after a byte ends, for 100 (hw/sio.h).
#include "check.h"
#include "input.h"
#include "system.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace anqa::ps1;

namespace {

constexpr uint32_t kData = 0x1F801040, kStat = 0x1F801044, kMode = 0x1F801048, kCtrl = 0x1F80104A,
                   kBaud = 0x1F80104E, kIStat = 0x1F801070, kIMask = 0x1F801074;
// CTRL: TXEN, /JOY1 selected, the /ACK interrupt.
constexpr uint16_t kTxEn = 1u << 0, kSel = 1u << 1, kRxEn = 1u << 2, kAck = 1u << 4, kReset = 1u << 6,
                   kAckIrq = 1u << 12, kPort2 = 1u << 13;
constexpr uint32_t kRxReady = 1u << 1, kTxIdle = 1u << 2, kTxReady = 1u << 0, kAckLow = 1u << 7, kIrqBit = 1u << 9;
constexpr uint64_t kByte = 1088, kAckDelay = 412, kAckCycles = 100;

// The BIOS is all zeros: nops, so the CPU runs without touching anything.
struct Ps1 {
    std::unique_ptr<System> sys = std::make_unique<System>();

    void w8(uint32_t a, uint8_t v) { CHECK(sys->bus().write8(a, v)); }
    void w16(uint32_t a, uint16_t v) { CHECK(sys->bus().write16(a, v)); }
    void w32(uint32_t a, uint32_t v) { CHECK(sys->bus().write32(a, v)); }
    uint8_t r8(uint32_t a) {
        uint8_t v = 0;
        CHECK(sys->bus().read8(a, &v));
        return v;
    }
    uint16_t r16(uint32_t a) {
        uint16_t v = 0;
        CHECK(sys->bus().read16(a, &v));
        return v;
    }
    uint32_t r32(uint32_t a) {
        uint32_t v = 0;
        CHECK(sys->bus().read32(a, &v));
        return v;
    }
    uint32_t stat() { return r32(kStat); }
    void setup(uint16_t ctrl = kTxEn | kSel | kAckIrq) {
        w16(kBaud, 0x88);
        w16(kMode, 0x0D);  // MUL1, 8 bits
        w16(kCtrl, ctrl);
    }
    void ack_irq() {
        w32(kIStat, ~0x80u);
        w16(kCtrl, static_cast<uint16_t>(r16(kCtrl) | kAck));
    }

    // Sends one byte and checks its timing to the cycle: the reply 1088 cycles later, then
    // /ACK low 412 cycles after that for 100 (with STAT bit 9 and I_STAT bit 7 if bit 12 is
    // set), or no /ACK at all. Leaves now() at the end of the /ACK pulse (or where it would
    // have been) with the IRQ acknowledged.
    uint8_t xfer(uint8_t out, bool want_ack) {
        const uint64_t t = sys->now();
        w8(kData, out);
        CHECK_EQ(stat() & (kTxIdle | kRxReady), 0u);
        sys->run(kByte - 1);
        CHECK_EQ(stat() & kRxReady, 0u);
        sys->run(1);
        CHECK_EQ(stat() & (kTxIdle | kRxReady), kTxIdle | kRxReady);
        const uint8_t in = r8(kData);
        CHECK_EQ(stat() & kRxReady, 0u);
        sys->run(kAckDelay - 1);
        CHECK_EQ(stat() & (kAckLow | kIrqBit), 0u);
        sys->run(1);
        const bool irq_on = r16(kCtrl) & kAckIrq;
        CHECK_EQ(stat() & (kAckLow | kIrqBit), want_ack ? kAckLow | (irq_on ? kIrqBit : 0) : 0);
        CHECK_EQ(r32(kIStat) & 0x80, want_ack && irq_on ? 0x80u : 0u);
        sys->run(kAckCycles - 1);
        CHECK_EQ(stat() & kAckLow, want_ack ? kAckLow : 0);
        sys->run(1);
        CHECK_EQ(stat() & kAckLow, 0u);
        CHECK_EQ(sys->now(), t + kByte + kAckDelay + kAckCycles);
        ack_irq();
        CHECK_EQ(stat() & kIrqBit, 0u);
        return in;
    }
    // A packet: /CS low, each byte acknowledged but the last, /CS high. Returns the replies.
    std::vector<uint8_t> packet(const std::vector<uint8_t>& out, bool last_acked = false) {
        w16(kCtrl, kTxEn | kSel | kAckIrq);
        std::vector<uint8_t> in;
        for (size_t i = 0; i < out.size(); ++i) in.push_back(xfer(out[i], i + 1 < out.size() || last_acked));
        w16(kCtrl, 0);
        return in;
    }
};

// Bytes as hex, so a failed CHECK_EQ shows them.
std::string hex(const std::vector<uint8_t>& v) {
    std::string s;
    char b[4];
    for (uint8_t x : v) s += (std::snprintf(b, sizeof b, "%02x ", x), b);
    return s;
}
using Bytes = std::vector<uint8_t>;

std::vector<uint8_t> read_cmd(uint32_t sector) {
    std::vector<uint8_t> out(140, 0);
    out[0] = 0x81;
    out[1] = 0x52;
    out[4] = static_cast<uint8_t>(sector >> 8);
    out[5] = static_cast<uint8_t>(sector);
    return out;
}

std::vector<uint8_t> write_cmd(uint32_t sector, const uint8_t* data, uint8_t check_fix = 0) {
    std::vector<uint8_t> out = {0x81, 0x57, 0, 0, static_cast<uint8_t>(sector >> 8), static_cast<uint8_t>(sector)};
    uint8_t chk = out[4] ^ out[5];
    for (uint32_t i = 0; i < 128; ++i) {
        out.push_back(data[i]);
        chk ^= data[i];
    }
    out.push_back(chk ^ check_fix);
    out.insert(out.end(), {0, 0, 0});
    return out;
}

void check_pad() {
    Ps1 p;
    p.setup();
    p.sys->pad().set_buttons(Pad::kCross | Pad::kStart | Pad::kUp | Pad::kL2 | 0x0002);  // 0002h: L3, absent
    const auto in = p.packet({0x01, 0x42, 0x00, 0x00, 0x00});
    // High-Z, ID 41h 5Ah, then the switches, 0 = pressed: Start (3) and Up (4); L2 (8) and Cross (14).
    CHECK_EQ(hex(in), hex(Bytes{0xFF, 0x41, 0x5A, 0xE7, 0xBE}));
    // A command other than 42h is answered as a read.
    p.sys->pad().set_buttons(0);
    CHECK_EQ(hex(p.packet({0x01, 0x43, 0x00, 0x00, 0x00})), hex(Bytes{0xFF, 0x41, 0x5A, 0xFF, 0xFF}));
}

void check_ack_irq() {
    Ps1 p;
    p.setup(kTxEn | kSel);  // no /ACK interrupt: /ACK shows in bit 7 only
    CHECK_EQ(p.xfer(0x01, true), 0xFF);
    CHECK_EQ(p.r32(kIStat), 0u);

    // Enabled: acknowledging while /ACK is low leaves bit 9 set until /ACK goes high (a shortcut,
    // hw/sio.cpp), and makes no second edge.
    p.w16(kCtrl, kTxEn | kSel | kAckIrq);
    p.w8(kData, 0x42);
    p.sys->run(kByte + kAckDelay);
    CHECK_EQ(p.r8(kData), 0x41);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), kAckLow | kIrqBit);
    CHECK_EQ(p.r32(kIStat), 0x80u);
    p.w32(kIStat, ~0x80u);
    p.w16(kCtrl, kTxEn | kSel | kAckIrq | kAck);
    CHECK_EQ(p.stat() & kIrqBit, kIrqBit);
    CHECK_EQ(p.r16(kCtrl) & kAck, 0u);  // bit 4 isn't kept
    p.sys->run(kAckCycles - 1);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), kAckLow | kIrqBit);
    p.sys->run(1);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), 0u);
    CHECK_EQ(p.r32(kIStat), 0u);

    // Turning the interrupt on while /ACK is low raises it then: a new edge, as the kernel's pad
    // driver needs for each byte. An acknowledge in that same write comes before the edge, so
    // bit 9 stays set past /ACK going high, until the next acknowledge.
    p.w16(kCtrl, kTxEn | kSel);
    p.w8(kData, 0x00);
    p.sys->run(kByte + kAckDelay);
    CHECK_EQ(p.r8(kData), 0x5A);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), kAckLow);
    p.w16(kCtrl, kTxEn | kSel | kAckIrq | kAck);
    CHECK_EQ(p.stat() & kIrqBit, kIrqBit);
    CHECK_EQ(p.r32(kIStat), 0x80u);
    p.w32(kIStat, ~0x80u);
    p.sys->run(kAckCycles);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), kIrqBit);
    p.w16(kCtrl, kTxEn | kSel | kAckIrq | kAck);  // /ACK high now: acknowledged
    CHECK_EQ(p.stat() & kIrqBit, 0u);

    // A deferred acknowledge is dropped once bit 9 is acknowledged outright (interrupt off), so
    // the edge raised by turning it back on survives /ACK going high.
    p.w8(kData, 0x00);
    p.sys->run(kByte + kAckDelay);
    CHECK_EQ(p.r8(kData), 0xFF);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), kAckLow | kIrqBit);
    CHECK_EQ(p.r32(kIStat), 0x80u);
    p.w32(kIStat, ~0x80u);
    p.w16(kCtrl, kTxEn | kSel | kAckIrq | kAck);  // deferred
    p.w16(kCtrl, kTxEn | kSel | kAck);            // interrupt off: acknowledged now
    CHECK_EQ(p.stat() & kIrqBit, 0u);
    p.w16(kCtrl, kTxEn | kSel | kAckIrq);  // a new edge
    CHECK_EQ(p.stat() & kIrqBit, kIrqBit);
    CHECK_EQ(p.r32(kIStat), 0x80u);
    p.w32(kIStat, ~0x80u);
    // Acknowledged while low, then /CS goes high and drops /ACK: cleared then.
    p.w16(kCtrl, kTxEn | kSel | kAckIrq | kAck);
    CHECK_EQ(p.stat() & kIrqBit, kIrqBit);
    p.w16(kCtrl, kTxEn | kAckIrq);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), 0u);
    CHECK_EQ(p.r32(kIStat), 0u);
}

// IRQ 7 reaches the CPU on its cycle in one long run: the slice ends at the byte and /ACK.
void check_irq_cycle() {
    Ps1 p;
    auto& s = p.sys->cpu().state();
    s.cop0[kSr] = 1u << 22 | 1u << 10 | 1u;  // BEV, the hardware interrupt unmasked, IEc
    p.w32(kIMask, 0x80);
    p.setup();
    CHECK_EQ(p.sys->now(), 0u);
    p.w8(kData, 0x01);
    p.sys->run(5000);
    CHECK_EQ(p.sys->cpu().exceptions(), 1u);
    CHECK_EQ(s.cop0[kEpc], 0xBFC00000u + 4 * (kByte + kAckDelay));
    CHECK_EQ(s.cop0[kCause] >> 2 & 0x1F, 0u);  // Int
}

void check_no_device() {
    Ps1 p;
    p.setup();
    // Port 2 has nothing: High-Z, no /ACK, no IRQ.
    p.w16(kCtrl, kTxEn | kSel | kAckIrq | kPort2);
    CHECK_EQ(p.xfer(0x01, false), 0xFF);
    p.w8(kData, 0x01);  // no CTRL write after it (xfer's acknowledge is one)
    p.sys->run(kByte + kAckDelay + kAckCycles);
    CHECK_EQ(p.r8(kData), 0xFF);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), 0u);
    // Back to port 1 with /CS still low: a new packet, and the pad answers.
    p.w16(kCtrl, kTxEn | kSel | kAckIrq);
    CHECK_EQ(p.xfer(0x01, true), 0xFF);
    CHECK_EQ(p.xfer(0x42, true), 0x41);
    p.w16(kCtrl, 0);
    // A byte under way while /CS goes high and low again isn't an address: nobody answers it.
    p.w16(kCtrl, kTxEn | kSel | kAckIrq);
    p.w8(kData, 0x01);
    p.sys->run(500);
    p.w16(kCtrl, 0);
    p.w16(kCtrl, kTxEn | kSel | kAckIrq);
    p.sys->run(kByte - 500 + kAckDelay + kAckCycles);
    CHECK_EQ(p.r8(kData), 0xFF);
    CHECK_EQ(p.stat() & (kAckLow | kIrqBit), 0u);
    CHECK_EQ(hex(p.packet({0x01, 0x42}, true)), hex(Bytes{0xFF, 0x41}));  // the next whole byte is
    p.w16(kCtrl, 0);
    // An address nobody has on port 1.
    p.w16(kCtrl, kTxEn | kSel | kAckIrq);
    CHECK_EQ(p.xfer(0x55, false), 0xFF);
    CHECK_EQ(p.xfer(0x42, false), 0xFF);
    p.w16(kCtrl, 0);
    // A packet ends with its device's last byte: the pad answers again only after /CS.
    p.w16(kCtrl, kTxEn | kSel | kAckIrq);
    for (uint8_t b : {0x01, 0x42, 0x00, 0x00}) p.xfer(b, true);
    p.xfer(0x00, false);
    CHECK_EQ(p.xfer(0x01, false), 0xFF);
    p.w16(kCtrl, 0);
    CHECK_EQ(hex(p.packet({0x01, 0x42}, true)), hex(Bytes{0xFF, 0x41}));
    // /CS high: nothing is received, unless RXEN asks for one byte, which then clears.
    p.w16(kCtrl, kTxEn);
    p.w8(kData, 0x01);
    p.sys->run(kByte + kAckDelay + kAckCycles);
    CHECK_EQ(p.stat() & (kRxReady | kAckLow), 0u);
    p.w16(kCtrl, kTxEn | kRxEn);
    p.w8(kData, 0x01);
    p.sys->run(kByte);
    CHECK_EQ(p.stat() & kRxReady, kRxReady);
    CHECK_EQ(p.r16(kCtrl), kTxEn);
    CHECK_EQ(p.r8(kData), 0xFF);
    p.w8(kData, 0x01);
    p.sys->run(kByte);
    CHECK_EQ(p.stat() & kRxReady, 0u);
}

void check_card_read() {
    Ps1 p;
    p.setup();
    auto& data = p.sys->card().data();
    uint8_t chk = 0x01 ^ 0x23;
    for (uint32_t i = 0; i < 128; ++i) chk ^= data[0x123 * 128 + i] = static_cast<uint8_t>(i * 7 + 3);
    const auto in = p.packet(read_cmd(0x123));
    // High-Z, FLAG (08h at power-up), 5Ah 5Dh, 00h, the MSB again, 5Ch 5Dh, the sector, the
    // data, the checksum and 47h.
    std::vector<uint8_t> want = {0xFF, 0x08, 0x5A, 0x5D, 0x00, 0x01, 0x5C, 0x5D, 0x01, 0x23};
    for (uint32_t i = 0; i < 128; ++i) want.push_back(static_cast<uint8_t>(i * 7 + 3));
    want.insert(want.end(), {chk, 0x47});
    CHECK_EQ(hex(in), hex(want));
    CHECK_EQ(p.sys->card().flag(), 0x08);  // a read doesn't clear it

    // Sector 400h: confirmed as FFFFh, and the card stops there.
    auto out = read_cmd(0x400);
    out.resize(10);
    CHECK_EQ(hex(p.packet(out)), hex(Bytes{0xFF, 0x08, 0x5A, 0x5D, 0x00, 0x04, 0x5C, 0x5D, 0xFF, 0xFF}));
}

void check_card_write() {
    Ps1 p;
    p.setup();
    uint8_t data[128];
    for (uint32_t i = 0; i < 128; ++i) data[i] = static_cast<uint8_t>(0x80 + i);
    MemoryCard& card = p.sys->card();
    const auto before = card.data();

    // A bad checksum: 4Eh, nothing written, FLAG kept.
    auto in = p.packet(write_cmd(0x3FF, data, 0x01));
    CHECK_EQ(in.back(), 0x4E);
    CHECK(card.data() == before);
    CHECK(card.dirty().none());
    CHECK_EQ(card.flag(), 0x08);
    // A bad sector: FFh.
    CHECK_EQ(p.packet(write_cmd(0x400, data)).back(), 0xFF);
    CHECK(card.data() == before && card.dirty().none());

    // A good one: each byte sent is echoed one byte later, then 5Ch 5Dh 47h.
    in = p.packet(write_cmd(0x3FF, data));
    std::vector<uint8_t> want = {0xFF, 0x08, 0x5A, 0x5D, 0x00, 0x03, 0xFF};  // ..., the MSB, the LSB
    for (uint32_t i = 0; i < 128; ++i) want.push_back(data[i]);              // the last is the checksum's echo
    want.insert(want.end(), {0x5C, 0x5D, 0x47});
    CHECK_EQ(hex(in), hex(want));
    CHECK(std::equal(data, data + 128, card.data().begin() + 0x3FF * 128));
    CHECK(std::equal(before.begin(), before.begin() + 0x3FF * 128, card.data().begin()));
    CHECK_EQ(card.dirty().count(), 1u);
    CHECK(card.dirty()[0x3FF]);
    CHECK_EQ(card.flag(), 0x00);
    in = p.packet(read_cmd(0x3FF));
    CHECK_EQ(in[1], 0x00);  // FLAG
    CHECK(std::equal(data, data + 128, in.begin() + 10));
}

void check_card_id() {
    Ps1 p;
    p.setup();
    CHECK_EQ(hex(p.packet({0x81, 0x53, 0, 0, 0, 0, 0, 0, 0, 0})),
             hex(Bytes{0xFF, 0x08, 0x5A, 0x5D, 0x5C, 0x5D, 0x04, 0x00, 0x00, 0x80}));
    // Anything but R, W or S: FLAG, then nothing.
    CHECK_EQ(hex(p.packet({0x81, 0x99})), hex(Bytes{0xFF, 0x08}));
}

void check_format() {
    MemoryCard card;
    const auto& d = card.data();
    const auto frame = [&](uint32_t f) { return d.data() + f * 128; };
    CHECK_EQ(frame(0)[0], 'M');
    CHECK_EQ(frame(0)[1], 'C');
    CHECK(std::all_of(frame(0) + 2, frame(0) + 0x7F, [](uint8_t b) { return b == 0; }));
    CHECK_EQ(frame(0)[0x7F], 0x0E);  // "usually 0Eh"
    CHECK(std::equal(frame(0), frame(1), frame(63)));
    for (uint32_t f = 1; f < 16; ++f) {
        CHECK_EQ(frame(f)[0], 0xA0);
        CHECK_EQ(frame(f)[8], 0xFF);
        CHECK_EQ(frame(f)[9], 0xFF);
        CHECK_EQ(frame(f)[0x7F], 0xA0);
    }
    for (uint32_t f = 16; f < 36; ++f) {
        for (uint32_t i : {0u, 1u, 2u, 3u, 8u, 9u}) CHECK_EQ(frame(f)[i], 0xFF);
        CHECK_EQ(frame(f)[4], 0x00);
        CHECK_EQ(frame(f)[0x7F], 0x00);
    }
    CHECK(std::all_of(frame(36), frame(63), [](uint8_t b) { return b == 0xFF; }));
    CHECK(std::all_of(frame(64), d.data() + d.size(), [](uint8_t b) { return b == 0; }));
    CHECK(card.dirty().none());
    CHECK_EQ(card.flag(), 0x08);
}

void check_timing_and_fifo() {
    Ps1 p;
    p.setup();
    // The baud timer: BAUD * factor / 2, counting down from the write.
    CHECK_EQ(p.stat() >> 11, 0x44u);
    p.sys->run(1);
    CHECK_EQ(p.stat() >> 11, 0x43u);
    // MUL16: (88h * 16) AND NOT 1 = 2176 cycles a bit.
    p.w16(kMode, 0x0E);
    p.w16(kCtrl, kTxEn | kSel);
    p.w8(kData, 0x01);
    p.sys->run(8 * 2176 - 1);
    CHECK_EQ(p.stat() & kRxReady, 0u);
    p.sys->run(1);
    CHECK_EQ(p.stat() & kRxReady, kRxReady);
    CHECK_EQ(p.r8(kData), 0xFF);
    // BAUD 11h, MUL1: 16 cycles a bit. A byte written during another waits (TX not ready).
    p.w16(kMode, 0x0D);
    p.w16(kBaud, 0x11);
    p.sys->run(kAckDelay + kAckCycles);
    p.w8(kData, 0x42);
    CHECK_EQ(p.stat() & (kTxReady | kTxIdle), kTxReady);
    p.w8(kData, 0x00);
    CHECK_EQ(p.stat() & (kTxReady | kTxIdle), 0u);
    p.sys->run(128);
    CHECK_EQ(p.stat() & (kTxReady | kTxIdle | kRxReady), kTxReady | kRxReady);
    p.sys->run(127);
    CHECK_EQ(p.r8(kData), 0x41);
    CHECK_EQ(p.stat() & kRxReady, 0u);
    p.sys->run(1);
    CHECK_EQ(p.stat() & (kTxIdle | kRxReady), kTxIdle | kRxReady);
    CHECK_EQ(p.r8(kData), 0x5A);
    // An empty FIFO reads its last byte again.
    CHECK_EQ(p.r8(kData), 0x5A);

    // TXEN off: the byte waits until it's set.
    p.w16(kCtrl, 0);
    p.w16(kCtrl, kSel);
    p.w8(kData, 0x81);
    p.sys->run(1000);
    CHECK_EQ(p.stat() & (kTxReady | kTxIdle | kRxReady), 0u);
    p.w16(kCtrl, kSel | kTxEn);
    p.sys->run(128);
    CHECK_EQ(p.r8(kData), 0xFF);

    // Nine card bytes back to back, none read: 8 kept, the last entry overwritten by the ninth.
    for (uint8_t b : {0x52, 0x00, 0x00, 0x01, 0x23, 0x00, 0x00, 0x00, 0x00}) {
        p.sys->run(kAckDelay + kAckCycles);
        p.w8(kData, b);
        p.sys->run(128);
    }
    // FLAG, 5Ah, 5Dh, 00h, 01h (pre), 5Ch, 5Dh, then the MSB 01h and the LSB 23h over it.
    CHECK_EQ(p.r32(kData), 0x005D5A08u);  // the 32-bit read previews three; it pops one
    for (uint8_t b : {0x5A, 0x5D, 0x00, 0x01, 0x5C, 0x5D, 0x23}) CHECK_EQ(p.r8(kData), b);
    CHECK_EQ(p.stat() & kRxReady, 0u);

    // Reset: mode, control, the FIFO and bit 9 to 0; BAUD kept.
    p.w8(kData, 0x00);
    p.sys->run(128);
    p.w16(kCtrl, kReset);
    CHECK_EQ(p.r32(kMode), 0u);
    CHECK_EQ(p.stat() & (kRxReady | kAckLow | kIrqBit), 0u);
    CHECK_EQ(p.r16(kBaud), 0x11);
}

void check_input() {
    phal_pad pad{};
    pad.size = sizeof pad;
    pad.buttons = PHAL_BTN_SOUTH | PHAL_BTN_START | PHAL_BTN_DPAD_UP | PHAL_BTN_LEFT_SHOULDER;
    pad.axes[PHAL_AXIS_LEFT_TRIGGER] = 0.6f;
    pad.axes[PHAL_AXIS_RIGHT_TRIGGER] = 0.5f;  // not past halfway
    CHECK_EQ(pad_buttons(pad), 0u);            // not connected
    pad.connected = 1;
    CHECK_EQ(pad_buttons(pad), Pad::kCross | Pad::kStart | Pad::kUp | Pad::kL1 | Pad::kL2);
    pad.buttons = PHAL_BTN_EAST | PHAL_BTN_WEST | PHAL_BTN_NORTH | PHAL_BTN_SELECT | PHAL_BTN_RIGHT_SHOULDER |
                  PHAL_BTN_DPAD_DOWN | PHAL_BTN_DPAD_LEFT | PHAL_BTN_DPAD_RIGHT | PHAL_BTN_GUIDE;
    pad.axes[PHAL_AXIS_LEFT_TRIGGER] = 0;
    pad.axes[PHAL_AXIS_RIGHT_TRIGGER] = 1;
    CHECK_EQ(pad_buttons(pad), Pad::kCircle | Pad::kSquare | Pad::kTriangle | Pad::kSelect | Pad::kR1 | Pad::kDown |
                                   Pad::kLeft | Pad::kRight | Pad::kR2);
}

}  // namespace

int main() {
    check_pad();
    check_ack_irq();
    check_irq_cycle();
    check_no_device();
    check_card_read();
    check_card_write();
    check_card_id();
    check_format();
    check_timing_and_fifo();
    check_input();
    return check_result();
}
