// phal input (#37) with synthetic SDL events and SDL's virtual gamepads, so no hardware or
// display is needed. The plugin side goes through phal_api only; the test plays the user with
// SDL: it presses keys, plugs gamepads in and out, moves their buttons and sticks.
#include "anqa_host.h"
#include "check.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstring>
#include <thread>

namespace {

const phal_api* api;

phal_pad pad(uint32_t index) {
    phal_pad p{};
    p.size = sizeof p;
    CHECK_EQ(api->input_pad(index, &p), PHAL_OK);
    return p;
}

bool all_zero(const phal_pad& p) {
    bool zero = p.connected == 0 && p.source == 0 && p.buttons == 0;
    for (float a : p.axes) zero = zero && a == 0;
    return zero;
}

void key(SDL_Scancode code, bool down, bool repeat = false) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = code;
    e.key.down = down;
    e.key.repeat = repeat;
    CHECK(SDL_PushEvent(&e));
}

// A virtual gamepad with every standard button and axis, and the test's own handle to move it.
struct Gamepad {
    SDL_JoystickID id = 0;
    SDL_Joystick* joystick = nullptr;
};

Gamepad plug_in() {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Anqa test gamepad";
    Gamepad g;
    g.id = SDL_AttachVirtualJoystick(&desc);
    if (!g.id) std::fprintf(stderr, "SDL_AttachVirtualJoystick: %s\n", SDL_GetError());
    CHECK(g.id != 0);
    g.joystick = g.id ? SDL_OpenJoystick(g.id) : nullptr;
    CHECK(g.joystick != nullptr);
    return g;
}

void unplug(Gamepad& g) {
    if (g.joystick) SDL_CloseJoystick(g.joystick);
    CHECK(SDL_DetachVirtualJoystick(g.id));
    g = {};
}

}  // namespace

int main() {
    anqa_host_input_touch(PHAL_BTN_SOUTH);  // before input starts: dropped (checked below)
    api = anqa_host_api();
    phal_pad p{};
    p.size = sizeof p;

    // Not started.
    CHECK_EQ(api->input_pad(0, &p), PHAL_ERR_STATE);
    CHECK_EQ(anqa_host_pump(), PHAL_ERR_STATE);
    anqa_host_input_stop();  // does nothing
    const int started = anqa_host_input_start();
    CHECK_EQ(started, PHAL_OK);
    if (started != PHAL_OK) return check_result();
    CHECK_EQ(anqa_host_input_start(), PHAL_ERR_STATE);

    CHECK_EQ(api->input_pad(0, nullptr), PHAL_ERR_INVALID);
    p.connected = 1;
    CHECK_EQ(api->input_pad(PHAL_MAX_PADS, &p), PHAL_ERR_INVALID);
    CHECK(all_zero(p));  // cleared

    // Slot 0 is the keyboard; every other slot is empty.
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).connected, 1u);
    CHECK_EQ(pad(0).source, PHAL_PAD_KEYBOARD);
    CHECK_EQ(pad(0).buttons, 0u);
    for (uint32_t i = 1; i < PHAL_MAX_PADS; ++i) CHECK(all_zero(pad(i)));
    // An older, shorter caller struct gets only the fields it has.
    std::memset(&p, 0xAB, sizeof p);
    p.size = offsetof(phal_pad, buttons);
    CHECK_EQ(api->input_pad(0, &p), PHAL_OK);
    CHECK_EQ(p.connected, 1u);
    CHECK_EQ(p.source, PHAL_PAD_KEYBOARD);
    CHECK_EQ(p.buttons, 0xABABABABu);
    p.size = sizeof p;

    // Keys by position; the state changes at the pump, not before.
    key(SDL_SCANCODE_Z, true);
    key(SDL_SCANCODE_LEFT, true);
    key(SDL_SCANCODE_RETURN, true);
    key(SDL_SCANCODE_F5, true);  // not mapped
    CHECK_EQ(pad(0).buttons, 0u);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).buttons, PHAL_BTN_SOUTH | PHAL_BTN_DPAD_LEFT | PHAL_BTN_START);
    key(SDL_SCANCODE_Z, false);
    key(SDL_SCANCODE_X, true, true);  // a repeat without its first press changes nothing
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).buttons, PHAL_BTN_DPAD_LEFT | PHAL_BTN_START);
    key(SDL_SCANCODE_LEFT, false);
    key(SDL_SCANCODE_RETURN, false);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).buttons, 0u);
    // Losing focus releases every key (#45): on Android, SDL's own releases at focus loss come
    // as keyboard 0, which input ignores there.
    key(SDL_SCANCODE_Z, true);
    key(SDL_SCANCODE_RETURN, true);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).buttons, PHAL_BTN_SOUTH | PHAL_BTN_START);
    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    CHECK(SDL_PushEvent(&focus));
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).connected, 1u);
    CHECK_EQ(pad(0).buttons, 0u);
    key(SDL_SCANCODE_Z, false);  // the late releases change nothing
    key(SDL_SCANCODE_RETURN, false);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).buttons, 0u);

    // A gamepad plugs in: slot 1.
    Gamepad first = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).connected, 1u);
    CHECK_EQ(pad(1).source, PHAL_PAD_GAMEPAD);
    CHECK_EQ(pad(1).buttons, 0u);

    // Buttons and axes, full scale both ways.
    CHECK(SDL_SetJoystickVirtualButton(first.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    CHECK(SDL_SetJoystickVirtualButton(first.joystick, SDL_GAMEPAD_BUTTON_BACK, true));
    CHECK(SDL_SetJoystickVirtualButton(first.joystick, SDL_GAMEPAD_BUTTON_DPAD_UP, true));
    CHECK(SDL_SetJoystickVirtualAxis(first.joystick, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX));
    CHECK(SDL_SetJoystickVirtualAxis(first.joystick, SDL_GAMEPAD_AXIS_RIGHTY, SDL_JOYSTICK_AXIS_MIN));
    CHECK(SDL_SetJoystickVirtualAxis(first.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX));
    CHECK_EQ(anqa_host_pump(), 0);
    phal_pad g = pad(1);
    CHECK_EQ(g.buttons, PHAL_BTN_SOUTH | PHAL_BTN_SELECT | PHAL_BTN_DPAD_UP);
    CHECK_EQ(g.axes[PHAL_AXIS_LEFT_X], 1.0f);
    CHECK_EQ(g.axes[PHAL_AXIS_LEFT_Y], 0.0f);
    CHECK_EQ(g.axes[PHAL_AXIS_RIGHT_Y], -1.0f);
    CHECK_EQ(g.axes[PHAL_AXIS_RIGHT_TRIGGER], 1.0f);
    CHECK_EQ(g.axes[PHAL_AXIS_LEFT_TRIGGER], 0.0f);
    CHECK_EQ(pad(0).buttons, 0u);  // the keyboard is its own pad
    CHECK(SDL_SetJoystickVirtualButton(first.joystick, SDL_GAMEPAD_BUTTON_SOUTH, false));
    CHECK(SDL_SetJoystickVirtualAxis(first.joystick, SDL_GAMEPAD_AXIS_LEFTX, 0));
    CHECK_EQ(anqa_host_pump(), 0);
    g = pad(1);
    CHECK_EQ(g.buttons, PHAL_BTN_SELECT | PHAL_BTN_DPAD_UP);
    CHECK_EQ(g.axes[PHAL_AXIS_LEFT_X], 0.0f);

    // A second gamepad: slot 2. Unplugging the first frees slot 1 and leaves the second where
    // it is; plugging one in again takes slot 1.
    Gamepad second = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(2).connected, 1u);
    unplug(first);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK(all_zero(pad(1)));
    CHECK_EQ(pad(2).connected, 1u);
    Gamepad again = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).connected, 1u);
    CHECK_EQ(pad(1).buttons, 0u);  // a new gamepad, not the old state
    CHECK(all_zero(pad(3)));

    // Every slot taken: an eighth gamepad waits, and gets the first slot that frees.
    Gamepad more[5];
    for (Gamepad& m : more) m = plug_in();  // slots 3 to 7
    CHECK_EQ(anqa_host_pump(), 0);
    for (uint32_t i = 1; i < PHAL_MAX_PADS; ++i) CHECK_EQ(pad(i).connected, 1u);
    Gamepad waiting = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);  // logged: no free slot
    CHECK(SDL_SetJoystickVirtualButton(waiting.joystick, SDL_GAMEPAD_BUTTON_NORTH, true));
    unplug(more[1]);  // slot 4
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(4).connected, 1u);
    CHECK_EQ(pad(4).source, PHAL_PAD_GAMEPAD);
    CHECK(SDL_SetJoystickVirtualButton(waiting.joystick, SDL_GAMEPAD_BUTTON_NORTH, false));
    CHECK(SDL_SetJoystickVirtualButton(waiting.joystick, SDL_GAMEPAD_BUTTON_EAST, true));
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(4).buttons, PHAL_BTN_EAST);  // it is the waiting gamepad that moved in
    unplug(waiting);
    for (Gamepad& m : more) {
        if (m.id) unplug(m);
    }
    CHECK_EQ(anqa_host_pump(), 0);
    for (uint32_t i = 3; i < PHAL_MAX_PADS; ++i) CHECK(all_zero(pad(i)));

    // The system's quit: the pump says so from then on.
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    CHECK(SDL_PushEvent(&quit));
    CHECK_EQ(anqa_host_pump(), 1);
    CHECK_EQ(anqa_host_pump(), 1);
    // A new run, here headless video with input still on, starts without that quit (needs
    // Vulkan; skipped where there is none).
    if (anqa_host_video_start_headless() == PHAL_OK) {
        CHECK_EQ(anqa_host_pump(), 0);
        anqa_host_video_stop();
    }

    unplug(again);
    unplug(second);
    anqa_host_input_stop();
    CHECK_EQ(api->input_pad(0, &p), PHAL_ERR_STATE);
    CHECK_EQ(anqa_host_pump(), PHAL_ERR_STATE);
    anqa_host_input_stop();  // twice is fine

    anqa_host_input_touch(PHAL_BTN_SOUTH);  // input stopped: dropped

    // Starting again is a new run: no quit request, the keyboard back in slot 0.
    CHECK_EQ(anqa_host_input_start(), PHAL_OK);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(0).source, PHAL_PAD_KEYBOARD);
    CHECK(all_zero(pad(1)));

    // The touch overlay (#44), from another thread as Android's UI thread calls it: a pad of
    // its own in the lowest free slot on its first press, kept when released.
    anqa_host_input_touch(0);  // a release before any press: no pad yet
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK(all_zero(pad(1)));
    std::thread([] { anqa_host_input_touch(PHAL_BTN_SOUTH | PHAL_BTN_DPAD_LEFT); }).join();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).connected, 1u);
    CHECK_EQ(pad(1).source, PHAL_PAD_TOUCH);
    CHECK_EQ(pad(1).buttons, PHAL_BTN_SOUTH | PHAL_BTN_DPAD_LEFT);
    anqa_host_input_touch(0xffffffffu);  // only real buttons
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).buttons, (PHAL_BTN_DPAD_RIGHT << 1) - 1);
    anqa_host_input_touch(0);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).connected, 1u);
    CHECK_EQ(pad(1).buttons, 0u);
    // A gamepad plugged in now takes the next slot, not the touch pad's.
    Gamepad after = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(2).source, PHAL_PAD_GAMEPAD);
    CHECK_EQ(pad(1).source, PHAL_PAD_TOUCH);
    unplug(after);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).source, PHAL_PAD_TOUCH);
    // A press queued but never pumped is dropped with the run. SDL's events stay up across it,
    // as video keeps them on Android, so the queue isn't emptied for us.
    CHECK(SDL_InitSubSystem(SDL_INIT_EVENTS));
    anqa_host_input_touch(PHAL_BTN_SOUTH);
    anqa_host_input_stop();
    // A new run starts without the touch pad, and without the queued press.
    CHECK_EQ(anqa_host_input_start(), PHAL_OK);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK(all_zero(pad(1)));

    // Gamepad edge cases (#45). Android's filter for SDL's keyboard stand-in for unopened
    // gamepads (input.cpp) is Android-only and can't run here; it is checked on the phone.
    // Pulled while held: nothing stays pressed, and plugged in again it is a clean pad.
    Gamepad held = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK(SDL_SetJoystickVirtualButton(held.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    CHECK(SDL_SetJoystickVirtualAxis(held.joystick, SDL_GAMEPAD_AXIS_LEFTX, SDL_JOYSTICK_AXIS_MAX));
    CHECK(SDL_SetJoystickVirtualAxis(held.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX));
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).buttons, PHAL_BTN_SOUTH);
    CHECK_EQ(pad(1).axes[PHAL_AXIS_LEFT_X], 1.0f);
    CHECK_EQ(pad(1).axes[PHAL_AXIS_RIGHT_TRIGGER], 1.0f);
    unplug(held);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK(all_zero(pad(1)));
    held = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    g = pad(1);
    CHECK_EQ(g.connected, 1u);
    CHECK_EQ(g.buttons, 0u);
    for (float a : g.axes) CHECK_EQ(a, 0.0f);
    // Pulled and plugged in again within one pump: slot 1 again, clear, and nothing in slot 2.
    CHECK(SDL_SetJoystickVirtualButton(held.joystick, SDL_GAMEPAD_BUTTON_EAST, true));
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).buttons, PHAL_BTN_EAST);
    unplug(held);
    held = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).connected, 1u);
    CHECK_EQ(pad(1).source, PHAL_PAD_GAMEPAD);
    CHECK_EQ(pad(1).buttons, 0u);
    CHECK(all_zero(pad(2)));
    unplug(held);
    CHECK_EQ(anqa_host_pump(), 0);
    // Plugged in and pulled before a pump: it can't be opened any more (a logged warning).
    Gamepad gone = plug_in();
    unplug(gone);
    CHECK_EQ(anqa_host_pump(), 0);
    for (uint32_t i = 1; i < PHAL_MAX_PADS; ++i) CHECK(all_zero(pad(i)));
    // Input stops and starts with a gamepad still connected: it comes back in slot 1. SDL's
    // virtual gamepads end with the joystick subsystem, so the test keeps that up, as a real
    // device outlives it (Android keeps its device list across a joystick quit).
    CHECK(SDL_InitSubSystem(SDL_INIT_JOYSTICK));
    Gamepad stays = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).source, PHAL_PAD_GAMEPAD);
    anqa_host_input_stop();
    CHECK_EQ(anqa_host_input_start(), PHAL_OK);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).connected, 1u);
    CHECK_EQ(pad(1).source, PHAL_PAD_GAMEPAD);
    CHECK(SDL_SetJoystickVirtualButton(stays.joystick, SDL_GAMEPAD_BUTTON_NORTH, true));
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).buttons, PHAL_BTN_NORTH);
    CHECK(SDL_SetJoystickVirtualButton(stays.joystick, SDL_GAMEPAD_BUTTON_NORTH, false));
    // Touch beside a gamepad takes slot 2; the gamepad leaves and comes back to slot 1, and
    // touch keeps slot 2.
    anqa_host_input_touch(PHAL_BTN_SOUTH);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).source, PHAL_PAD_GAMEPAD);
    CHECK_EQ(pad(1).buttons, 0u);
    CHECK_EQ(pad(2).source, PHAL_PAD_TOUCH);
    CHECK_EQ(pad(2).buttons, PHAL_BTN_SOUTH);
    unplug(stays);
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK(all_zero(pad(1)));
    CHECK_EQ(pad(2).source, PHAL_PAD_TOUCH);
    stays = plug_in();
    CHECK_EQ(anqa_host_pump(), 0);
    CHECK_EQ(pad(1).source, PHAL_PAD_GAMEPAD);
    CHECK_EQ(pad(2).source, PHAL_PAD_TOUCH);
    CHECK_EQ(pad(2).buttons, PHAL_BTN_SOUTH);
    unplug(stays);

    anqa_host_input_stop();
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    return check_result();
}
