// The host's pads as the PS1's digital pad (#88, ADR 0016): buttons by position, so the
// bottom face button is the pad's bottom one, and a trigger past halfway is L2 or R2. Every
// connected host pad drives port 1 together (keyboard, touch overlay and gamepads).
#pragma once

#include "hw/pad.h"
#include "phal.h"

#include <cstdint>

namespace anqa::ps1 {

inline uint16_t pad_buttons(const phal_pad& p) {
    static constexpr struct { uint32_t host; uint16_t ps1; } kMap[] = {
        {PHAL_BTN_SELECT, Pad::kSelect},     {PHAL_BTN_START, Pad::kStart},
        {PHAL_BTN_DPAD_UP, Pad::kUp},        {PHAL_BTN_DPAD_RIGHT, Pad::kRight},
        {PHAL_BTN_DPAD_DOWN, Pad::kDown},    {PHAL_BTN_DPAD_LEFT, Pad::kLeft},
        {PHAL_BTN_LEFT_SHOULDER, Pad::kL1},  {PHAL_BTN_RIGHT_SHOULDER, Pad::kR1},
        {PHAL_BTN_NORTH, Pad::kTriangle},    {PHAL_BTN_EAST, Pad::kCircle},
        {PHAL_BTN_SOUTH, Pad::kCross},       {PHAL_BTN_WEST, Pad::kSquare},
    };
    if (!p.connected) return 0;
    uint16_t b = 0;
    for (const auto& m : kMap) {
        if (p.buttons & m.host) b |= m.ps1;
    }
    if (p.axes[PHAL_AXIS_LEFT_TRIGGER] > 0.5f) b |= Pad::kL2;
    if (p.axes[PHAL_AXIS_RIGHT_TRIGGER] > 0.5f) b |= Pad::kR2;
    return b;
}

}  // namespace anqa::ps1
