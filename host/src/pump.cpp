// The host's one SDL event loop (#37): every event goes to the window and to input, then input
// takes the snapshot the next run_frame sees. Main thread, between frames.
#include "anqa_host.h"
#include "host_internal.h"

#include <SDL3/SDL.h>

namespace {
bool g_close = false;  // the user asked to quit; cleared when video or input starts
}  // namespace

namespace anqa {
void pump_reset() { g_close = false; }
}  // namespace anqa

extern "C" int anqa_host_pump(void) {
    if (!anqa::video_windowed() && !anqa::input_started()) return PHAL_ERR_STATE;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) g_close = true;
        anqa::video_event(e);
        anqa::input_event(e);
    }
    anqa::input_snapshot();
    return g_close ? 1 : 0;
}
