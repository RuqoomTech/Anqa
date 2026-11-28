#include "hw/xa.h"

#include "hw/spu_tables.h"

#include <algorithm>

namespace anqa::ps1 {
namespace {

constexpr int32_t kPos[4] = {0, 60, 115, 98}, kNeg[4] = {0, 0, -52, -55};  // XA has four filters

}  // namespace

void XaDecoder::push(int16_t left, int16_t right, std::vector<int16_t>* out) {
    ring_[0][pos_ & 31] = left;
    ring_[1][pos_ & 31] = right;
    ++pos_;
    if (--six_ != 0) return;
    six_ = 6;
    for (const auto& table : kZigzag) {  // seven 44100 Hz frames for every six
        for (uint32_t c = 0; c < 2; ++c) {
            int32_t sum = 0;
            for (uint32_t i = 1; i <= 29; ++i) sum += ring_[c][(pos_ - i) & 31] * table[i - 1] / 0x8000;
            out->push_back(static_cast<int16_t>(std::clamp(sum, -0x8000, 0x7FFF)));
        }
    }
}

void XaDecoder::decode(const uint8_t* raw, std::vector<int16_t>* out) {
    const uint8_t coding = raw[19];  // the subheader's coding info
    const bool stereo = (coding & 3) == 1, half_rate = coding >> 2 & 1, eight_bit = (coding >> 4 & 3) == 1;
    // shortcut: emphasis (bit 6) is ignored; psx-spx doesn't know its formula and no known game uses it.
    const uint32_t blocks = eight_bit ? 4 : 8;
    for (uint32_t g = 0; g < 18; ++g) {
        const uint8_t* group = raw + 24 + g * 128;
        std::array<std::array<int16_t, 28>, 2> pair{};  // a stereo block's left and right, or a mono block
        for (uint32_t b = 0; b < blocks; ++b) {
            // 4-bit: block b's header at 4+b and its nibbles in byte b/2 of each data word,
            // low nibble for even b; 8-bit: header 4+b and byte b.
            const uint8_t header = group[4 + b];
            uint32_t shift = header & 0xF;
            if (shift > 12) shift = 9;  // psx-spx: 13-15 act as 9
            const uint32_t f = header >> 4 & 3, c = stereo ? b & 1 : 0;
            for (uint32_t j = 0; j < 28; ++j) {
                const uint8_t byte = group[16 + (eight_bit ? b : b / 2) + j * 4];
                const int32_t t = eight_bit ? static_cast<int16_t>(byte << 8) >> shift
                                            : static_cast<int16_t>((byte >> (b & 1) * 4 & 0xF) << 12) >> shift;
                const int32_t s = std::clamp(t + ((old_[c] * kPos[f] + older_[c] * kNeg[f] + 32) >> 6), -0x8000, 0x7FFF);
                older_[c] = old_[c];
                old_[c] = s;
                pair[c][j] = static_cast<int16_t>(s);
            }
            if (stereo && c == 0) continue;  // the right block follows
            for (uint32_t j = 0; j < 28; ++j) {
                const int16_t l = pair[0][j], r = stereo ? pair[1][j] : l;
                // shortcut: at 18900 Hz each sample goes in twice; psx-spx says the hardware's
                // zigzag differs there.
                for (uint32_t k = half_rate ? 2 : 1; k > 0; --k) push(l, r, out);
            }
        }
    }
}

}  // namespace anqa::ps1
