// The test plugin's tone (#36): one second of 440 Hz at 48 kHz has 440 cycles, the level of a
// sine of its amplitude, no seams between buffers and the same sample on both channels.
#include "check.h"
#include "tone.h"

#include <cmath>
#include <vector>

int main() {
    constexpr uint32_t kRate = 48000;
    constexpr float kAmplitude = 0.5f;
    Tone t = tone_make(440, kRate, kAmplitude);
    std::vector<float> mono(kRate);
    tone_fill(t, mono.data(), kRate, 1);

    // Frequency: upward zero crossings in one second.
    int cycles = 0;
    for (uint32_t i = 1; i < kRate; ++i) {
        if (mono[i - 1] < 0 && mono[i] >= 0) ++cycles;
    }
    CHECK(cycles >= 439 && cycles <= 441);

    // Level: RMS of a sine is amplitude / sqrt(2); no sample past the amplitude.
    double sum = 0;
    float peak = 0;
    for (float s : mono) {
        sum += double{s} * s;
        peak = std::fmax(peak, std::fabs(s));
    }
    const double rms = std::sqrt(sum / kRate);
    const double want = kAmplitude / std::sqrt(2.0);
    CHECK(std::fabs(rms - want) < 0.01 * want);
    CHECK(peak <= kAmplitude);
    CHECK(peak > 0.99f * kAmplitude);

    // Two half-second buffers are the same wave as one buffer of a second.
    Tone halves = tone_make(440, kRate, kAmplitude);
    std::vector<float> split(kRate);
    tone_fill(halves, split.data(), kRate / 2, 1);
    tone_fill(halves, split.data() + kRate / 2, kRate / 2, 1);
    CHECK(split == mono);

    // Stereo: each frame is the mono sample twice.
    Tone st = tone_make(440, kRate, kAmplitude);
    std::vector<float> stereo(2 * 1000);
    tone_fill(st, stereo.data(), 1000, 2);
    bool same = true;
    for (uint32_t i = 0; i < 1000; ++i) same = same && stereo[2 * i] == mono[i] && stereo[2 * i + 1] == mono[i];
    CHECK(same);
    return check_result();
}
