// The Android app's native entry (#40): SDL's Java side (SDLActivity) loads libSDL3.so and
// then libanqa_host.so, and runs SDL_main on its own thread. For now it opens a full-screen
// SDL window, draws the app icon through SDL's 2D renderer and runs until Android ends
// the app; Vulkan comes in #41 and the test plugin in #42. Logs go to logcat, tag "anqa".
#include "anqa_host.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>

namespace {

void log(int32_t level, const char* line) { anqa_host_api()->log(level, line); }

void log_sdl_error(const char* what) {
    char line[512];
    std::snprintf(line, sizeof line, "%s: %s", what, SDL_GetError());
    log(PHAL_LOG_ERROR, line);
}

}  // namespace

int main(int, char**) {
    char line[256];
    const int v = SDL_GetVersion();
    std::snprintf(line, sizeof line, "app: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v),
                  SDL_VERSIONNUM_MICRO(v));
    log(PHAL_LOG_INFO, line);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        log_sdl_error("app: SDL_Init");
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("Anqa", 0, 0, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, nullptr) : nullptr;
    if (!renderer) {
        log_sdl_error(window ? "app: SDL_CreateRenderer" : "app: SDL_CreateWindow");
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    // SDL's renderer starts with vsync off; without it this loop redraws as fast as it can.
    if (!SDL_SetRenderVSync(renderer, 1)) log_sdl_error("app: SDL_SetRenderVSync");
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    std::snprintf(line, sizeof line, "app: window %dx%d pixels, renderer %s", w, h, SDL_GetRendererName(renderer));
    log(PHAL_LOG_INFO, line);

    // A relative path reads from the APK's assets (branding/android-assets). Without the icon
    // the app still runs, on the plain background.
    SDL_Texture* icon = nullptr;
    if (SDL_Surface* png = SDL_LoadPNG("anqa-play-512.png")) {
        icon = SDL_CreateTextureFromSurface(renderer, png);
        SDL_DestroySurface(png);
    }
    if (!icon) log_sdl_error("app: icon");

    // SDL blocks this loop while the app is in the background (SDL_HINT_ANDROID_BLOCK_ON_PAUSE).
    bool running = true;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_TERMINATING) running = false;
        }
        // The icon centred on its own background colour, so the screen is visibly the app's.
        SDL_SetRenderDrawColor(renderer, 0x0e, 0x11, 0x16, 0xff);
        SDL_RenderClear(renderer);
        if (icon) {
            SDL_GetCurrentRenderOutputSize(renderer, &w, &h);  // changes on rotation
            const float side = static_cast<float>(w < h ? w : h) / 2.0f;
            const SDL_FRect dst{(w - side) / 2.0f, (h - side) / 2.0f, side, side};
            SDL_RenderTexture(renderer, icon, nullptr, &dst);
        }
        SDL_RenderPresent(renderer);  // waits for vsync
    }
    log(PHAL_LOG_INFO, "app: quit");
    if (icon) SDL_DestroyTexture(icon);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
