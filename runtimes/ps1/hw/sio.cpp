#include "hw/sio.h"

#include <algorithm>

namespace anqa::ps1 {
namespace {

// Control register bits (psx-spx "Serial Interfaces (SIO)").
constexpr uint16_t kTxEnable = 1u << 0, kSelect = 1u << 1, kRxEnable = 1u << 2, kAcknowledge = 1u << 4,
                   kReset = 1u << 6, kAckIrq = 1u << 12, kPort2 = 1u << 13;
// Bits 4 and 6 act on the write and aren't kept; 14-15 are always 0.
constexpr uint16_t kCtrlBits = 0x3FAF;
constexpr uint16_t kModeBits = 0x013F;  // bits 6-7 and 9-15 are always 0 on SIO0

uint16_t merge(uint16_t old, uint32_t value, uint32_t mask) { return static_cast<uint16_t>((old & ~mask) | (value & mask)); }

}  // namespace

uint64_t Sio::byte_cycles() const {
    const uint32_t factor = (mode_ & 3) == 2 ? 16 : (mode_ & 3) == 3 ? 64 : 1;  // 0 and 1: MUL1
    return 8 * std::max<uint64_t>((uint64_t{baud_} * factor) & ~uint64_t{1}, 1);
}

uint32_t Sio::read(uint32_t reg, uint64_t now) {
    switch (reg) {
        case 0x040: {  // the oldest RX byte, and the next three as a preview
            if (rx_count_ == 0) return rx_last_;  // psx-spx: an empty FIFO repeats the last byte
            uint32_t v = 0;
            for (uint32_t i = 0; i < 4; ++i) v |= uint32_t{rx_[(rx_head_ + i) % rx_.size()]} << (8 * i);
            // shortcut: every read pops one byte; psx-spx's 32-bit read pops four, but the bus
            // doesn't say the width (psx-spx advises 8-bit reads).
            rx_head_ = (rx_head_ + 1) % rx_.size();
            --rx_count_;
            return v;
        }
        case 0x044: {
            uint32_t v = (held_ ? 0 : 1u << 0) | (rx_count_ ? 1u << 1 : 0) |
                         (!held_ && byte_end_ == kNever ? 1u << 2 : 0) | (ack_ ? 1u << 7 : 0) | (irq_flag_ ? 1u << 9 : 0);
            // The baud rate timer, reloaded with BAUD * factor / 2 at the write and at 0.
            // shortcut: counted from the last BAUD write only; psx-spx doesn't say what else
            // reloads it.
            const uint64_t reload = std::max<uint64_t>(byte_cycles() / 16, 1);
            return v | static_cast<uint32_t>((reload - (now - baud_at_) % reload) & 0x1FFFFF) << 11;
        }
        case 0x048: return mode_ | uint32_t{ctrl_} << 16;
        case 0x04C: return uint32_t{baud_} << 16;
        default: return 0;
    }
}

void Sio::write(uint32_t reg, uint32_t value, uint32_t bytes, uint64_t now) {
    if (reg == 0x040 && (bytes & 0xFF)) {
        // A byte written while one waits replaces it (psx-spx).
        held_ = true;
        held_byte_ = static_cast<uint8_t>(value);
        held_go_ = ctrl_ & kTxEnable;
        start(now);
    } else if (reg == 0x048) {
        if (bytes & 0xFFFF) mode_ = merge(mode_, value, bytes & kModeBits);
        if (!(bytes & 0xFFFF0000)) return;
        const uint16_t c = merge(ctrl_, value >> 16, bytes >> 16);
        if (c & kReset) {  // psx-spx: "most registers" to 0; BAUD and its timer are kept
            mode_ = ctrl_ = 0;
            rx_head_ = rx_count_ = 0;
            held_ = false;
            byte_end_ = kNever;
            irq_flag_ = false;
            deselect();
            return;
        }
        // STAT bit 9 can't be acknowledged while the /IRQ line (an enabled /ACK) is low (psx-spx).
        // shortcut: such an acknowledge takes effect when /ACK goes high instead of being lost.
        // Our CPU takes a cycle per instruction, faster than the kernel's pad handler on the
        // console, so its acknowledge lands inside the pulse, and the pad's next byte got no
        // IRQ (Ridge Racer, #92). Drop this once the CPU counts memory wait states.
        if (c & kAcknowledge) {
            if (!ack_ || !(c & kAckIrq)) {
                irq_flag_ = false;
                ack_pending_ = false;
            } else if (irq_flag_) {  // an edge this write raises comes after its acknowledge
                ack_pending_ = true;
            }
        }
        const uint16_t old = ctrl_;
        ctrl_ = c & kCtrlBits;
        if (!(ctrl_ & kSelect) || (ctrl_ & kPort2) != (old & kPort2)) deselect();  // /CS high, or the other port
        // shortcut: the RX and TX interrupts (bits 10 and 11) never fire; only /ACK's does.
        start(now);
        update_irq();
    } else if (reg == 0x04C && (bytes & 0xFFFF0000)) {
        baud_ = merge(baud_, value >> 16, bytes >> 16);
        baud_at_ = now;
    }
}

void Sio::start(uint64_t now) {
    if (!held_ || byte_end_ != kNever || !(held_go_ || (ctrl_ & kTxEnable))) return;
    held_ = false;
    stale_ = false;
    out_byte_ = held_byte_;
    byte_end_ = now + byte_cycles();
}

void Sio::end_byte(uint64_t at) {
    byte_end_ = kNever;
    uint8_t reply = 0xFF;  // High-Z: no device drives the line
    bool ack = false;
    if ((ctrl_ & kSelect) && !stale_) {
        if (first_) {
            first_ = false;
            for (SioDevice* d : ports_[ctrl_ & kPort2 ? 1 : 0]) {
                if (d && d->address() == out_byte_) active_ = d;
            }
            if (active_) active_->select();
        }
        if (active_) reply = active_->exchange(out_byte_, &ack);
        if (!ack) active_ = nullptr;
    }
    // While /CS is high a byte is received only with RXEN, which then clears (psx-spx).
    if (ctrl_ & (kSelect | kRxEnable)) {
        if (rx_count_ == rx_.size()) {
            rx_[(rx_head_ + rx_count_ - 1) % rx_.size()] = reply;  // full: the last entry is overwritten
        } else {
            rx_[(rx_head_ + rx_count_++) % rx_.size()] = reply;
        }
        rx_last_ = reply;
        ctrl_ &= ~kRxEnable;
    }
    if (ack) ack_low_ = at + kAckDelay;
    start(at);
}

// /CS goes high, or to the other port: the packet ends, and the next byte is an address.
// shortcut: an /ACK still to come is dropped (psx-spx doesn't say).
void Sio::deselect() {
    stale_ = byte_end_ != kNever;  // the next packet starts with the next whole byte
    active_ = nullptr;
    first_ = true;
    ack_low_ = ack_high_ = kNever;
    ack_ = false;
    if (ack_pending_) irq_flag_ = false;  // /ACK is dropped: as if it went high
    ack_pending_ = false;
}

void Sio::update_irq() {
    if (ack_ && (ctrl_ & kAckIrq) && !irq_flag_) {
        irq_flag_ = true;
        irq_.raise(IrqLine::Pad);  // I_STAT bit 7 on bit 9's edge
    }
}

uint64_t Sio::next_event() const { return std::min({byte_end_, ack_low_, ack_high_}); }

void Sio::sync(uint64_t now) {
    for (uint64_t t; (t = next_event()) <= now;) {
        if (t == byte_end_) {
            end_byte(t);
        } else if (t == ack_low_) {
            ack_low_ = kNever;
            ack_ = true;
            ack_high_ = t + kAckCycles;
            update_irq();
        } else {
            ack_high_ = kNever;
            ack_ = false;
            if (ack_pending_) irq_flag_ = false;
            ack_pending_ = false;
        }
    }
}

}  // namespace anqa::ps1
