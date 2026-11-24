// The sine tone the test runtime plays through phal audio (#36, #39). No phal calls: the
// runtime and the host tone and audio tests share it.
#pragma once

#include <cmath>
#include <cstdint>
#include <numbers>

struct Tone {
    double phase = 0;  // cycles, in [0, 1)
    double step = 0;   // cycles per frame
    float amplitude = 0;
};

inline Tone tone_make(double frequency, uint32_t sample_rate, float amplitude) {
    return {0, frequency / sample_rate, amplitude};
}

// Writes `frames` frames, the same sample on every channel, interleaved. The next call carries
// on from where this one stopped, so the wave has no seams between buffers.
inline void tone_fill(Tone& t, float* out, uint32_t frames, uint32_t channels) {
    for (uint32_t i = 0; i < frames; ++i) {
        const float s = t.amplitude * static_cast<float>(std::sin(2 * std::numbers::pi * t.phase));
        for (uint32_t c = 0; c < channels; ++c) *out++ = s;
        t.phase += t.step;
        t.phase -= std::floor(t.phase);  // back into [0, 1), even for steps over 1
    }
}
