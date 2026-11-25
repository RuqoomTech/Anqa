// phal input (#37): SDL3 gamepads and the keyboard (ADR 0007) as phal pads. Slot 0 is the
// keyboard; each gamepad takes the lowest free slot from 1 and keeps it until it disconnects,
// so a pad never moves under the game. The touch overlay (#44) does the same on its first
// press. anqa_host_pump feeds the events here and ends with a snapshot, which input_pad reads:
// one consistent state per frame. The pump, input_pad and start and stop all run on the main
// thread, which is the frame thread; touches arrive from Android's UI thread as SDL events.
#include "anqa_host.h"
#include "host_internal.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <mutex>

namespace anqa {
namespace {

constexpr uint32_t kKeyboard = 0;

struct Slot {
    phal_pad pad{};
    SDL_Gamepad* gamepad = nullptr;  // gamepad slots only
    SDL_JoystickID id = 0;
};

bool g_started = false;
std::array<Slot, PHAL_MAX_PADS> g_live;
std::array<phal_pad, PHAL_MAX_PADS> g_snapshot{};
uint32_t g_touch_registered = 0;          // SDL's event type for touches, registered once
// The same while input runs, else 0: touches dropped. The lock makes a push and a stop or
// start one at a time, so a push from the UI thread lands wholly in one run.
std::mutex g_touch_lock;
uint32_t g_touch_event = 0;
int g_touch_slot = -1;                    // the touch pad's slot, from its first press
constexpr uint32_t kAllButtons = (PHAL_BTN_DPAD_RIGHT << 1) - 1;

// By key position (scancode), so every keyboard layout plays the same.
uint32_t key_button(SDL_Scancode key) {
    switch (key) {
    case SDL_SCANCODE_UP: return PHAL_BTN_DPAD_UP;
    case SDL_SCANCODE_DOWN: return PHAL_BTN_DPAD_DOWN;
    case SDL_SCANCODE_LEFT: return PHAL_BTN_DPAD_LEFT;
    case SDL_SCANCODE_RIGHT: return PHAL_BTN_DPAD_RIGHT;
    case SDL_SCANCODE_Z: return PHAL_BTN_SOUTH;
    case SDL_SCANCODE_X: return PHAL_BTN_EAST;
    case SDL_SCANCODE_A: return PHAL_BTN_WEST;
    case SDL_SCANCODE_S: return PHAL_BTN_NORTH;
    case SDL_SCANCODE_Q: return PHAL_BTN_LEFT_SHOULDER;
    case SDL_SCANCODE_W: return PHAL_BTN_RIGHT_SHOULDER;
    case SDL_SCANCODE_RETURN: return PHAL_BTN_START;
    case SDL_SCANCODE_BACKSPACE: return PHAL_BTN_SELECT;
    default: return 0;
    }
}

// SDL names gamepad buttons by position too.
uint32_t gamepad_button(uint8_t button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return PHAL_BTN_SOUTH;
    case SDL_GAMEPAD_BUTTON_EAST: return PHAL_BTN_EAST;
    case SDL_GAMEPAD_BUTTON_WEST: return PHAL_BTN_WEST;
    case SDL_GAMEPAD_BUTTON_NORTH: return PHAL_BTN_NORTH;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return PHAL_BTN_LEFT_SHOULDER;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return PHAL_BTN_RIGHT_SHOULDER;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return PHAL_BTN_LEFT_STICK;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return PHAL_BTN_RIGHT_STICK;
    case SDL_GAMEPAD_BUTTON_START: return PHAL_BTN_START;
    case SDL_GAMEPAD_BUTTON_BACK: return PHAL_BTN_SELECT;
    case SDL_GAMEPAD_BUTTON_GUIDE: return PHAL_BTN_GUIDE;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return PHAL_BTN_DPAD_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return PHAL_BTN_DPAD_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return PHAL_BTN_DPAD_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return PHAL_BTN_DPAD_RIGHT;
    default: return 0;  // paddles, touchpad, misc
    }
}

void press(phal_pad& pad, uint32_t button, bool down) {
    if (down) {
        pad.buttons |= button;
    } else {
        pad.buttons &= ~button;
    }
}

Slot* gamepad_slot(SDL_JoystickID id) {
    for (uint32_t i = kKeyboard + 1; i < PHAL_MAX_PADS; ++i) {
        if (g_live[i].gamepad && g_live[i].id == id) return &g_live[i];
    }
    return nullptr;
}

void add_gamepad(SDL_JoystickID id) {
    if (gamepad_slot(id)) return;
    for (uint32_t i = kKeyboard + 1; i < PHAL_MAX_PADS; ++i) {
        Slot& s = g_live[i];
        if (s.pad.connected) continue;  // a gamepad or the touch pad
        s.gamepad = SDL_OpenGamepad(id);
        if (!s.gamepad) {
            char line[512];
            std::snprintf(line, sizeof line, "input: SDL_OpenGamepad: %s", SDL_GetError());
            log(PHAL_LOG_WARN, line);
            return;
        }
        s.id = id;
        s.pad.connected = 1;
        s.pad.source = PHAL_PAD_GAMEPAD;
        return;
    }
    log(PHAL_LOG_WARN, "input: every pad slot is taken; gamepad ignored");
}

void remove_gamepad(SDL_JoystickID id) {
    Slot* s = gamepad_slot(id);
    if (!s) return;
    SDL_CloseGamepad(s->gamepad);
    *s = Slot{};  // disconnected: every field 0
    // A gamepad that found every slot taken gets the one just freed.
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; ++i) {
        if (!gamepad_slot(ids[i]) && ids[i] != id) {
            add_gamepad(ids[i]);
            break;  // one slot freed
        }
    }
    SDL_free(ids);
}

void set_axis(phal_pad& pad, uint8_t axis, int16_t value) {
    const float stick = std::max(-1.0f, value / 32767.0f);  // -32768 would be just past -1
    const float trigger = std::clamp(value / 32767.0f, 0.0f, 1.0f);
    switch (axis) {
    case SDL_GAMEPAD_AXIS_LEFTX: pad.axes[PHAL_AXIS_LEFT_X] = stick; break;
    case SDL_GAMEPAD_AXIS_LEFTY: pad.axes[PHAL_AXIS_LEFT_Y] = stick; break;  // +y down in both
    case SDL_GAMEPAD_AXIS_RIGHTX: pad.axes[PHAL_AXIS_RIGHT_X] = stick; break;
    case SDL_GAMEPAD_AXIS_RIGHTY: pad.axes[PHAL_AXIS_RIGHT_Y] = stick; break;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: pad.axes[PHAL_AXIS_LEFT_TRIGGER] = trigger; break;
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: pad.axes[PHAL_AXIS_RIGHT_TRIGGER] = trigger; break;
    default: break;
    }
}

// The touch overlay's buttons: it takes the lowest free slot on its first press and keeps it
// until input stops.
void touch(uint32_t buttons) {
    if (g_touch_slot < 0) {
        if (buttons == 0) return;
        for (uint32_t i = kKeyboard + 1; i < PHAL_MAX_PADS && g_touch_slot < 0; ++i) {
            if (!g_live[i].pad.connected) g_touch_slot = static_cast<int>(i);
        }
        if (g_touch_slot < 0) {
            log(PHAL_LOG_WARN, "input: every pad slot is taken; touch ignored");
            return;
        }
        g_live[g_touch_slot].pad.connected = 1;
        g_live[g_touch_slot].pad.source = PHAL_PAD_TOUCH;
    }
    g_live[g_touch_slot].pad.buttons = buttons & kAllButtons;
}

void reset() {
    for (Slot& s : g_live) {
        if (s.gamepad) SDL_CloseGamepad(s.gamepad);
        s = Slot{};
    }
    g_snapshot = {};
    g_touch_slot = -1;
}

}  // namespace

bool input_started() { return g_started; }

void input_event(const SDL_Event& e) {
    if (!g_started) return;
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
#ifdef SDL_PLATFORM_ANDROID
        // Keyboard 0 (SDL_GLOBAL_KEYBOARD_ID) is SDL's stand-in for a gamepad not opened yet: A
        // as Enter, the D-pad as arrows. Android's real keyboard is 1; X11 uses 0, so Android only.
        // Its releases too, so they can't clear a key the real keyboard holds; SDL's own release
        // of held keys at focus loss also comes as keyboard 0, hence the FOCUS_LOST case below.
        if (e.key.which == 0) break;
#endif
        if (!e.key.repeat) press(g_live[kKeyboard].pad, key_button(e.key.scancode), e.key.down);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        g_live[kKeyboard].pad.buttons = 0;  // no key stays held while another window has the keys
        break;
    case SDL_EVENT_GAMEPAD_ADDED: add_gamepad(e.gdevice.which); break;
    case SDL_EVENT_GAMEPAD_REMOVED: remove_gamepad(e.gdevice.which); break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (Slot* s = gamepad_slot(e.gbutton.which)) press(s->pad, gamepad_button(e.gbutton.button), e.gbutton.down);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (Slot* s = gamepad_slot(e.gaxis.which)) set_axis(s->pad, e.gaxis.axis, e.gaxis.value);
        break;
    default:
        if (e.type == g_touch_registered) touch(static_cast<uint32_t>(e.user.code));
        break;
    }
}

void input_snapshot() {
    if (!g_started) return;
    for (uint32_t i = 0; i < PHAL_MAX_PADS; ++i) g_snapshot[i] = g_live[i].pad;
}

int input_pad(uint32_t index, phal_pad* out) {
    if (!out) return PHAL_ERR_INVALID;
    if (index >= PHAL_MAX_PADS) {
        clear_sized(out);
        return PHAL_ERR_INVALID;
    }
    if (!g_started) {
        clear_sized(out);
        return PHAL_ERR_STATE;
    }
    fill_sized(out, g_snapshot[index]);
    return PHAL_OK;
}

}  // namespace anqa

extern "C" int anqa_host_input_start(void) {
    using namespace anqa;
    if (g_started) return PHAL_ERR_STATE;
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {  // gamepads already connected arrive as ADDED events
        char line[512];
        std::snprintf(line, sizeof line, "input: no gamepad support: %s", SDL_GetError());
        log(PHAL_LOG_WARN, line);
        return PHAL_ERR_UNSUPPORTED;
    }
    reset();
    g_live[kKeyboard].pad.connected = 1;
    g_live[kKeyboard].pad.source = PHAL_PAD_KEYBOARD;
    if (!g_touch_registered) g_touch_registered = SDL_RegisterEvents(1);  // 0: none left, no touch
    {
        std::lock_guard<std::mutex> lock(g_touch_lock);
        g_touch_event = g_touch_registered;
    }
    g_started = true;
    input_snapshot();
    pump_reset();
    return PHAL_OK;
}

extern "C" void anqa_host_input_stop(void) {
    using namespace anqa;
    if (!g_started) return;
    {
        std::lock_guard<std::mutex> lock(g_touch_lock);
        g_touch_event = 0;
        if (g_touch_registered) SDL_FlushEvent(g_touch_registered);  // queued, never pumped: dropped
    }
    reset();
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    g_started = false;
}

extern "C" void anqa_host_input_touch(uint32_t buttons) {
    std::lock_guard<std::mutex> lock(anqa::g_touch_lock);
    const uint32_t type = anqa::g_touch_event;
    if (type == 0) return;
    SDL_Event e{};
    e.type = type;
    e.user.code = static_cast<Sint32>(buttons);
    SDL_PushEvent(&e);  // thread-safe; the next pump hands it to input_event
}
