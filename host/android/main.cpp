// The Android app's native entry (#40, #41): SDL's Java side (SDLActivity) loads libSDL3.so and
// then libanqa_host.so, and runs SDL_main on its own thread. It starts the host's Vulkan window
// on the device's GPU and draws the test pattern (runtimes/test/pattern.h) through phal_api
// until Android ends the app; the test plugin replaces the pattern in #42. Logs go to logcat,
// tag "anqa", including the validation layer's errors in debug builds.
#include "anqa_host.h"
#include "pattern.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cinttypes>
#include <cstdio>

namespace {

void log(int32_t level, const char* line) { anqa_host_api()->log(level, line); }

void log_video(const char* what, uint64_t frames) {
    anqa_video_info info{};
    if (anqa_host_video_info(&info) != PHAL_OK) return;
    char line[512];
    std::snprintf(line, sizeof line,
                  "app: %s: %" PRIu64 " frames, %" PRIu64 " presented, window %ux%u, validation %s, %" PRIu64 " errors",
                  what, frames, info.presents, info.window_width, info.window_height, info.validation ? "on" : "off",
                  info.validation_errors);
    log(info.validation_errors ? PHAL_LOG_ERROR : PHAL_LOG_INFO, line);
}

}  // namespace

int main(int, char**) {
    char line[512];
    const int v = SDL_GetVersion();
    std::snprintf(line, sizeof line, "app: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v),
                  SDL_VERSIONNUM_MICRO(v));
    log(PHAL_LOG_INFO, line);
    // The size only matters on desktops: SDL's Android windows always fill the screen.
    int r = anqa_host_video_start_window("Anqa", 1280, 720);
    if (r != PHAL_OK) {
        std::snprintf(line, sizeof line, "app: video_start_window failed (%d)", r);
        log(PHAL_LOG_ERROR, line);
        return 1;
    }
    anqa_video_info info{};
    anqa_host_video_info(&info);
    std::snprintf(line, sizeof line, "app: %s, Vulkan %u.%u.%u", info.device_name, VK_API_VERSION_MAJOR(info.api_version),
                  VK_API_VERSION_MINOR(info.api_version), VK_API_VERSION_PATCH(info.api_version));
    log(PHAL_LOG_INFO, line);

    const phal_api* api = anqa_host_api();
    test_pattern::Renderer renderer;
    r = test_pattern::renderer_create(*api->video_vulkan(), &renderer);
    if (r == PHAL_OK) r = api->video_configure(test_pattern::kWidth, test_pattern::kHeight);
    uint64_t frames = 0;
    // SDL blocks the pump while the app is in the background (SDL_HINT_ANDROID_BLOCK_ON_PAUSE).
    while (r == PHAL_OK) {
        const int pumped = anqa_host_pump();
        if (pumped != 0) {
            r = pumped < 0 ? pumped : PHAL_OK;  // 1: Android or the user ended the app
            break;
        }
        phal_frame frame{};
        frame.size = sizeof frame;
        r = api->video_begin_frame(&frame);
        if (r == PHAL_OK) r = test_pattern::draw(api, renderer, frame);
        if (++frames % 600 == 0) log_video("running", frames);  // every 10 s at 60 Hz
    }
    if (r != PHAL_OK) {
        std::snprintf(line, sizeof line, "app: stopped on error %d", r);
        log(PHAL_LOG_ERROR, line);
    }
    log_video("quit", frames);
    test_pattern::renderer_destroy(renderer);  // every end_frame waited for the GPU
    anqa_host_video_stop();
    return r == PHAL_OK ? 0 : 1;
}
