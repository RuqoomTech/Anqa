// phal audio (#36): one SDL3 audio stream (ADR 0007) on the default playback device. The
// plugin's float32 samples go into the stream as they are; SDL converts them to the device's
// format and rate and plays them from its own thread. SDL's audio subsystem starts and stops
// on the main thread (anqa_host_audio_start/_stop, as SDL requires); the stream calls the
// plugin makes are safe from any thread.
#include "anqa_host.h"
#include "host_internal.h"

#include <SDL3/SDL.h>

#include <climits>
#include <cstdio>
#include <mutex>

namespace anqa {
namespace {

std::mutex g_lock;  // open and close against audio_queue on another thread
bool g_started = false;
SDL_AudioStream* g_stream = nullptr;
uint32_t g_frame_bytes = 0;

void log_sdl(int32_t level, const char* what) {
    char line[512];
    std::snprintf(line, sizeof line, "audio: %s: %s", what, SDL_GetError());
    log(level, line);
}

}  // namespace

int audio_open(uint32_t sample_rate, uint32_t channels) {
    if ((channels != 1 && channels != 2) || sample_rate < 8000 || sample_rate > 192000) return PHAL_ERR_INVALID;
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_started || g_stream) return PHAL_ERR_STATE;
    const SDL_AudioSpec spec{SDL_AUDIO_F32, static_cast<int>(channels), static_cast<int>(sample_rate)};
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!g_stream || !SDL_ResumeAudioStreamDevice(g_stream)) {  // opened paused
        log_sdl(PHAL_LOG_WARN, "no playback device");
        if (g_stream) SDL_DestroyAudioStream(g_stream);
        g_stream = nullptr;
        return PHAL_ERR_UNSUPPORTED;
    }
    g_frame_bytes = channels * sizeof(float);
    return PHAL_OK;
}

int audio_queue(const float* samples, uint32_t frames) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_stream) return PHAL_ERR_STATE;
    if (frames == 0) return PHAL_OK;
    if (!samples) return PHAL_ERR_INVALID;
    // SDL takes an int byte count: big queues go in parts.
    const uint32_t max_frames = INT_MAX / g_frame_bytes;
    const char* bytes = reinterpret_cast<const char*>(samples);
    while (frames > 0) {
        const uint32_t n = frames < max_frames ? frames : max_frames;
        if (!SDL_PutAudioStreamData(g_stream, bytes, static_cast<int>(n * g_frame_bytes))) {
            log_sdl(PHAL_LOG_ERROR, "SDL_PutAudioStreamData");
            return PHAL_ERR_NO_MEMORY;  // its only failure with a valid stream
        }
        bytes += std::size_t{n} * g_frame_bytes;
        frames -= n;
    }
    return PHAL_OK;
}

// The stream's input queue. At a rate other than the device's this includes the few frames
// SDL's resampler holds until more arrive; it leaves out the device's own buffer (a few ms),
// which SDL has already taken.
uint32_t audio_queued_frames() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_stream) return 0;
    const int queued = SDL_GetAudioStreamQueued(g_stream);
    return queued > 0 ? static_cast<uint32_t>(queued) / g_frame_bytes : 0;
}

void audio_close() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_stream) return;
    SDL_DestroyAudioStream(g_stream);  // also closes the device it opened
    g_stream = nullptr;
}

}  // namespace anqa

extern "C" int anqa_host_audio_start(void) {
    std::lock_guard<std::mutex> lock(anqa::g_lock);
    if (anqa::g_started) return PHAL_ERR_STATE;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        anqa::log_sdl(PHAL_LOG_WARN, "no audio");
        return PHAL_ERR_UNSUPPORTED;
    }
    anqa::g_started = true;
    return PHAL_OK;
}

extern "C" void anqa_host_audio_stop(void) {
    std::lock_guard<std::mutex> lock(anqa::g_lock);  // one lock: no open can slip in before the quit
    if (anqa::g_stream) {  // the plugin left it open
        SDL_DestroyAudioStream(anqa::g_stream);
        anqa::g_stream = nullptr;
    }
    if (!anqa::g_started) return;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    anqa::g_started = false;
}
