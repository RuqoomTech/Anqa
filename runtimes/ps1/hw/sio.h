// The PS1's controller and memory card port, SIO0 (#88), from psx-spx "Controllers and Memory
// Cards" and "Serial Interfaces (SIO)": at 1F801040h the data (TX and an 8-byte RX FIFO), 44h
// the status, 48h the mode, 4Ah the control and 4Eh the baud rate reload. A byte goes out and
// one comes back at the same time, 8 bits of (BAUD * factor) AND NOT 1 cycles each. A device
// that wants the next byte pulls /ACK low a while after it, which raises IRQ 7 when the
// control register's bit 12 enables it.
//
// Events (a byte's end, /ACK going low and high) are processed lazily: sync(now) before
// reading or writing, and the caller ends its CPU slices at next_event().
#pragma once

#include "hw/irq.h"

#include <array>
#include <cstdint>

namespace anqa::ps1 {

// A pad or memory card on a port. The first byte after /CS goes low is an address (psx-spx:
// 01h a controller, 81h a memory card); the device it names answers that packet.
class SioDevice {
public:
    virtual uint8_t address() const = 0;
    virtual void select() = 0;  // a packet starts with this device's address byte
    // One byte of the packet, the address byte first: the reply, and whether the device pulls
    // /ACK after it (wants another byte). After a false the device is silent until select().
    virtual uint8_t exchange(uint8_t in, bool* ack) = 0;

protected:
    ~SioDevice() = default;
};

class Sio {
public:
    // psx-spx gives no /ACK delay in cycles; a memory card's IRQ 7 comes about 1500 cycles
    // after a byte's first bit at the usual 1088-cycle byte, so 412 after its end, for every
    // device. The kernel ignores an /ACK in the first 100 or so cycles after a byte.
    static constexpr uint64_t kAckDelay = 412;
    static constexpr uint64_t kAckCycles = 100;  // "around 100 clk cycles" low

    explicit Sio(Irq& irq) : irq_(irq) {}

    static bool claims(uint32_t reg) { return reg >= 0x040 && reg < 0x050; }
    uint32_t read(uint32_t reg, uint64_t now);  // after sync(now)
    void write(uint32_t reg, uint32_t value, uint32_t bytes, uint64_t now);  // after sync(now)

    // Up to cycle `now`: bytes that ended, /ACK edges, IRQ 7.
    void sync(uint64_t now);
    uint64_t next_event() const;  // UINT64_MAX if none

    // The devices on port 0 (/JOY1) or 1 (/JOY2); nullptr = none.
    void connect(uint32_t port, SioDevice* pad, SioDevice* card) { ports_[port] = {pad, card}; }

private:
    static constexpr uint64_t kNever = UINT64_MAX;

    uint64_t byte_cycles() const;
    void start(uint64_t now);  // the held byte goes out, if it can
    void end_byte(uint64_t at);
    void deselect();
    void update_irq();

    Irq& irq_;
    std::array<std::array<SioDevice*, 2>, 2> ports_{};
    uint16_t mode_ = 0, ctrl_ = 0, baud_ = 0;
    uint64_t baud_at_ = 0;  // the cycle BAUD was last written: its timer reloads then
    std::array<uint8_t, 8> rx_{};
    uint32_t rx_head_ = 0, rx_count_ = 0;
    uint8_t rx_last_ = 0;          // the last byte received: what an empty FIFO reads
    bool held_ = false;            // a byte waits in TX
    bool held_go_ = false;         // TXEN was set when it was written (psx-spx: that counts too)
    uint8_t held_byte_ = 0, out_byte_ = 0;
    uint64_t byte_end_ = kNever;   // the byte under way ends here
    uint64_t ack_low_ = kNever, ack_high_ = kNever;
    bool ack_ = false;             // /ACK is low
    bool irq_flag_ = false;        // STAT bit 9
    bool ack_pending_ = false;     // bit 9 was acknowledged while /ACK was low: cleared as it goes high
    bool first_ = true;            // the next byte is a packet's address
    bool stale_ = false;           // /CS went high during the byte under way: no device hears it
    SioDevice* active_ = nullptr;  // the device answering this packet
};

}  // namespace anqa::ps1
