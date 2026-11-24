// The test runtime (#39), platform "test": the plugin for the Phase 1 acceptance runs. Each
// frame it draws the colour-bar pattern with its moving bar (pattern.h), keeps a 440 Hz tone
// playing (tone.h) and logs every change on any pad. It needs no game module and never quits
// by itself: the user closes the window, or the host stops after N frames. Like every runtime
// it reaches the device only through phal_api.
#include "pattern.h"
#include "rt_plugin.h"
#include "tone.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

using namespace test_pattern;

constexpr uint32_t kRate = 48000;
constexpr uint32_t kChannels = 2;
constexpr uint32_t kChunk = kRate / 100;        // 10 ms per audio_queue call
constexpr uint32_t kQueueTarget = kRate / 10;   // keep 0.1 s queued
constexpr uint32_t kMaxChunks = kQueueTarget / kChunk + 1;  // per frame, even if the count is stuck

const phal_api* host;
Renderer renderer;
bool audio;
Tone tone;
phal_pad shown[PHAL_MAX_PADS];  // each pad as last logged, axes rounded

void log_line(int32_t level, const char* line) { host->log(level, line); }

// Plays at most one frame's worth past the target: running faster than real time (headless)
// doesn't pile up sound, and a stall can't hang the frame.
void top_up_audio() {
    float samples[kChunk * kChannels];
    for (uint32_t i = 0; i < kMaxChunks && host->audio_queued_frames() < kQueueTarget; ++i) {
        tone_fill(tone, samples, kChunk, kChannels);
        const int r = host->audio_queue(samples, kChunk);
        if (r != PHAL_OK) {
            char line[96];
            std::snprintf(line, sizeof line, "test runtime: audio_queue failed (%d); sound off", r);
            log_line(PHAL_LOG_WARN, line);
            host->audio_close();  // not left open for the rest of the run
            audio = false;
            return;
        }
    }
}

const char* source_name(uint32_t source) {
    switch (source) {
    case PHAL_PAD_GAMEPAD: return "gamepad";
    case PHAL_PAD_KEYBOARD: return "keyboard";
    case PHAL_PAD_TOUCH: return "touch";
    default: return "unknown";
    }
}

// "pad 1 gamepad: SOUTH START  LX +0.5 LY +0.0 RX +0.0 RY -1.0 LT 0.0 RT 1.0"
void log_pad(uint32_t index, const phal_pad& p) {
    // PHAL_BTN_* order, by position, no console maker's labels.
    static const char* const kNames[] = {"SOUTH", "EAST", "WEST", "NORTH", "LSHOULDER", "RSHOULDER", "LSTICK",
                                         "RSTICK", "START", "SELECT", "GUIDE", "UP", "DOWN", "LEFT", "RIGHT"};
    char line[256];  // the longest line, every button held, is under 220
    if (!p.connected) {
        std::snprintf(line, sizeof line, "pad %u: disconnected", index);
        log_line(PHAL_LOG_INFO, line);
        return;
    }
    int n = std::snprintf(line, sizeof line, "pad %u %s:", index, source_name(p.source));
    if (p.buttons == 0) n += std::snprintf(line + n, sizeof line - n, " no buttons");
    for (uint32_t b = 0; b < sizeof kNames / sizeof kNames[0]; ++b) {
        if (p.buttons & (1u << b)) n += std::snprintf(line + n, sizeof line - n, " %s", kNames[b]);
    }
    const float* a = p.axes;
    std::snprintf(line + n, sizeof line - n, "  LX %+.1f LY %+.1f RX %+.1f RY %+.1f LT %.1f RT %.1f",
                  a[PHAL_AXIS_LEFT_X], a[PHAL_AXIS_LEFT_Y], a[PHAL_AXIS_RIGHT_X], a[PHAL_AXIS_RIGHT_Y],
                  a[PHAL_AXIS_LEFT_TRIGGER], a[PHAL_AXIS_RIGHT_TRIGGER]);
    log_line(PHAL_LOG_INFO, line);
}

// One line per pad that changed since it was last shown. Axes count in steps of 0.1, so a
// resting stick's noise doesn't flood the log.
void log_input() {
    for (uint32_t i = 0; i < PHAL_MAX_PADS; ++i) {
        phal_pad p{};
        p.size = sizeof p;
        if (host->input_pad(i, &p) != PHAL_OK) return;  // input not started: nothing to show
        for (float& a : p.axes) a = std::round(a * 10) / 10 + 0.0f;  // + 0.0f: no "-0.0"
        if (std::memcmp(&p, &shown[i], sizeof p) == 0) continue;  // all 32-bit fields, no padding
        shown[i] = p;
        log_pad(i, p);
    }
}

int p_init(const phal_api* h) {
    if (!h || h->abi_version != PHAL_ABI_VERSION) return PHAL_ERR_INVALID;
    host = h;
    return PHAL_OK;
}

int p_load(const rt_manifest* manifest, const char* module_path) {
    (void)manifest;
    (void)module_path;  // no game module
    const phal_vulkan* pv = host->video_vulkan();
    if (!pv) return PHAL_ERR_STATE;
    int r = renderer_create(*pv, &renderer);
    if (r == PHAL_OK) r = host->video_configure(kWidth, kHeight);
    if (r != PHAL_OK) return r;  // shutdown frees what was made
    for (phal_pad& p : shown) {
        p = phal_pad{};
        p.size = sizeof p;
    }
    tone = tone_make(440, kRate, 0.25f);
    audio = host->audio_open(kRate, kChannels) == PHAL_OK;
    if (!audio) log_line(PHAL_LOG_WARN, "test runtime: no audio; running silent");
    return PHAL_OK;
}

int p_run_frame() {
    log_input();
    if (audio) top_up_audio();
    phal_frame frame{};
    frame.size = sizeof frame;
    int r = host->video_begin_frame(&frame);
    if (r == PHAL_OK) r = draw(host, renderer, frame);
    return r == PHAL_OK ? RT_FRAME_CONTINUE : r;
}

int p_save_state(void*, size_t*) { return PHAL_ERR_UNSUPPORTED; }
int p_load_state(const void*, size_t) { return PHAL_ERR_UNSUPPORTED; }

void p_shutdown() {
    if (audio) host->audio_close();
    audio = false;
    renderer_destroy(renderer);  // every end_frame waited for the GPU
    host = nullptr;
}

const rt_plugin kPlugin = {
    PHAL_ABI_VERSION, static_cast<uint32_t>(sizeof(rt_plugin)), "test",
    p_init, p_load, p_run_frame, p_save_state, p_load_state, p_shutdown,
};

}  // namespace

RT_EXPORT const rt_plugin* rt_get_plugin(void) { return &kPlugin; }
