// The digital pad (#88), from psx-spx "Controllers - Communication Protocol" and "Standard
// Digital/Analog Controllers": address 01h, then 42h (read) 00h 00h 00h, answered with
// High-Z, ID 5A41h low byte first, and the two switch bytes, 0 = pressed. Every byte but the
// last is acknowledged.
#pragma once

#include "hw/sio.h"

namespace anqa::ps1 {

class Pad final : public SioDevice {
public:
    // Switch bits, as the pad sends them (1 = pressed here; sent inverted).
    enum : uint16_t {
        kSelect = 1u << 0, kStart = 1u << 3, kUp = 1u << 4, kRight = 1u << 5, kDown = 1u << 6, kLeft = 1u << 7,
        kL2 = 1u << 8, kR2 = 1u << 9, kL1 = 1u << 10, kR1 = 1u << 11,
        kTriangle = 1u << 12, kCircle = 1u << 13, kCross = 1u << 14, kSquare = 1u << 15,
    };

    void set_buttons(uint16_t pressed) { buttons_ = pressed & ~uint16_t{0x0006}; }  // no L3 or R3 on a digital pad
    uint16_t buttons() const { return buttons_; }

    uint8_t address() const override { return 0x01; }
    void select() override { step_ = 0; }
    // shortcut: psx-spx doesn't say what a digital pad does with a command other than 42h;
    // it is answered as a read, so a game probing for an analog pad sees a digital one.
    uint8_t exchange(uint8_t, bool* ack) override {
        const uint16_t sw = static_cast<uint16_t>(~buttons_);
        *ack = step_ < 4;
        switch (step_++) {
            case 0: return 0xFF;  // High-Z
            case 1: return 0x41;
            case 2: return 0x5A;
            case 3: return static_cast<uint8_t>(sw);
            case 4: return static_cast<uint8_t>(sw >> 8);
            default: return 0xFF;
        }
    }

private:
    uint16_t buttons_ = 0;
    uint32_t step_ = 0;
};

}  // namespace anqa::ps1
