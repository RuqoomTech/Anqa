// phal audio (#36) through phal_api, on SDL's dummy driver (CTest sets SDL_AUDIO_DRIVER=dummy),
// which plays in real time with no sound card: bad arguments and calls at the wrong time are
// refused, a queued tone plays out, audio closes and opens again, and the host's start and stop
// bracket it all (stop closes a stream left open).
#include "anqa_host.h"
#include "check.h"
#include "tone.h"

#include <vector>

namespace {

constexpr uint64_t kMs = 1000000;
// When the rate differs from the device's, SDL's resampler keeps a few input frames (7 at
// 22050 Hz on a 48 kHz device) until more arrive; a stream that keeps going never notices.
constexpr uint32_t kResamplerHeld = 32;

// Waits up to two seconds for the queue to play out.
bool drained(const phal_api* api) {
    const uint64_t start = api->time_ns();
    while (api->audio_queued_frames() > kResamplerHeld) {
        if (api->time_ns() - start > 2000 * kMs) return false;
        api->sleep_ns(10 * kMs);
    }
    return true;
}

// A plugin's audio thread: opens, queues and closes its own stream, off the main thread.
struct OffMain {
    const phal_api* api;
    int opened, queued;
};
void off_main(void* user) {
    auto* t = static_cast<OffMain*>(user);
    std::vector<float> samples(480);
    Tone tone = tone_make(440, 48000, 0.25f);
    tone_fill(tone, samples.data(), 480, 1);
    t->opened = t->api->audio_open(48000, 1);
    t->queued = t->api->audio_queue(samples.data(), 480);
    t->api->audio_close();
}

}  // namespace

int main() {
    const phal_api* api = anqa_host_api();
    std::vector<float> samples(2 * 4800);  // 0.1 s of stereo at 48 kHz

    // Not started yet.
    CHECK_EQ(api->audio_open(48000, 2), PHAL_ERR_STATE);
    anqa_host_audio_stop();  // does nothing
    const int started = anqa_host_audio_start();
    CHECK_EQ(started, PHAL_OK);
    if (started != PHAL_OK) return check_result();
    CHECK_EQ(anqa_host_audio_start(), PHAL_ERR_STATE);

    // Not open yet.
    CHECK_EQ(api->audio_queue(samples.data(), 10), PHAL_ERR_STATE);
    CHECK_EQ(api->audio_queued_frames(), 0u);
    api->audio_close();  // does nothing

    CHECK_EQ(api->audio_open(48000, 0), PHAL_ERR_INVALID);
    CHECK_EQ(api->audio_open(48000, 3), PHAL_ERR_INVALID);
    CHECK_EQ(api->audio_open(7999, 2), PHAL_ERR_INVALID);
    CHECK_EQ(api->audio_open(192001, 2), PHAL_ERR_INVALID);
    const int opened = api->audio_open(48000, 2);
    CHECK_EQ(opened, PHAL_OK);
    if (opened != PHAL_OK) return check_result();
    CHECK_EQ(api->audio_open(48000, 2), PHAL_ERR_STATE);
    CHECK_EQ(api->audio_queue(nullptr, 10), PHAL_ERR_INVALID);
    CHECK_EQ(api->audio_queue(nullptr, 0), PHAL_OK);

    // A tone queues and plays out.
    Tone tone = tone_make(440, 48000, 0.25f);
    tone_fill(tone, samples.data(), 4800, 2);
    CHECK_EQ(api->audio_queue(samples.data(), 4800), PHAL_OK);
    const uint32_t queued = api->audio_queued_frames();
    CHECK(queued > 0 && queued <= 4800);
    CHECK(drained(api));

    api->audio_close();
    CHECK_EQ(api->audio_queued_frames(), 0u);
    CHECK_EQ(api->audio_queue(samples.data(), 10), PHAL_ERR_STATE);
    api->audio_close();  // twice is fine

    // Opens again, in mono at another rate.
    CHECK_EQ(api->audio_open(22050, 1), PHAL_OK);
    tone = tone_make(440, 22050, 0.25f);
    tone_fill(tone, samples.data(), 2205, 1);
    CHECK_EQ(api->audio_queue(samples.data(), 2205), PHAL_OK);
    CHECK(drained(api));
    api->audio_close();

    // From another thread, as a plugin's audio thread would.
    OffMain off{api, -100, -100};
    phal_thread* thread = nullptr;
    CHECK_EQ(api->thread_create(off_main, &off, "audio", PHAL_CORE_ANY, &thread), PHAL_OK);
    if (thread) CHECK_EQ(api->thread_join(thread), PHAL_OK);
    CHECK_EQ(off.opened, PHAL_OK);
    CHECK_EQ(off.queued, PHAL_OK);
    CHECK_EQ(api->audio_queued_frames(), 0u);  // it closed its stream

    // Stop closes a stream the plugin left open; after it, opening is refused again.
    CHECK_EQ(api->audio_open(48000, 2), PHAL_OK);
    CHECK_EQ(api->audio_queue(samples.data(), 100), PHAL_OK);
    anqa_host_audio_stop();
    CHECK_EQ(api->audio_queued_frames(), 0u);
    CHECK_EQ(api->audio_queue(samples.data(), 10), PHAL_ERR_STATE);
    CHECK_EQ(api->audio_open(48000, 2), PHAL_ERR_STATE);
    anqa_host_audio_stop();  // twice is fine
    CHECK_EQ(anqa_host_audio_start(), PHAL_OK);  // starts again
    anqa_host_audio_stop();
    return check_result();
}
