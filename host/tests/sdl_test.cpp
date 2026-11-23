// SDL3 (ADR 0007) builds and links: the library is the pinned release, the same as its
// headers, and the event subsystem starts and stops without a display.
#include "check.h"

#include <SDL3/SDL.h>

int main() {
    CHECK_EQ(SDL_VERSION, SDL_VERSIONNUM(3, 4, 20));  // the release ADR 0007 pins
    CHECK_EQ(SDL_GetVersion(), SDL_VERSION);          // headers and library agree
    const bool ok = SDL_Init(SDL_INIT_EVENTS);
    if (!ok) std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    CHECK(ok);
    CHECK((SDL_WasInit(SDL_INIT_EVENTS) & SDL_INIT_EVENTS) != 0);
    SDL_Quit();
    CHECK_EQ(SDL_WasInit(0), 0u);
    return check_result();
}
