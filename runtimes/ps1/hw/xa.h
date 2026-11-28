// XA-ADPCM (#90, ADR 0017), from psx-spx "CDROM XA Audio ADPCM Compression": an audio
// sector's 18 sound groups, 4- or 8-bit, mono or stereo, decoded and resampled from 37800 Hz
// (or 18900 Hz) to 44100 Hz with the 25-point zigzag tables.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace anqa::ps1 {

class XaDecoder {
public:
    // Appends the raw 2352-byte sector's 44100 Hz frames to `out`: left, right, left, ...
    void decode(const uint8_t* raw, std::vector<int16_t>* out);

private:
    void push(int16_t left, int16_t right, std::vector<int16_t>* out);  // one 37800 Hz frame

    int32_t old_[2] = {}, older_[2] = {};  // the filter's last two samples, left (or mono) and right
    std::array<std::array<int16_t, 32>, 2> ring_{};
    uint32_t pos_ = 0, six_ = 6;  // psx-spx: the six-step counter's power-on value is random
};

}  // namespace anqa::ps1
