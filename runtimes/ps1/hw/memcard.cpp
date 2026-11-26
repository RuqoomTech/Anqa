#include "hw/memcard.h"

#include <algorithm>

namespace anqa::ps1 {
namespace {

// Frame byte 7Fh of the header, directory and broken sector frames: the XOR of the others.
void frame_checksum(uint8_t* frame) {
    uint8_t x = 0;
    for (uint32_t i = 0; i < 0x7F; ++i) x ^= frame[i];
    frame[0x7F] = x;
}

}  // namespace

void MemoryCard::format() {
    data_.fill(0);
    for (uint32_t f = 0; f < 64; ++f) {  // block 0, the directory block
        uint8_t* frame = data_.data() + f * kSectorBytes;
        if (f == 0 || f == 63) {  // the header, and the write test frame: usually the same
            frame[0] = 'M';
            frame[1] = 'C';
        } else if (f < 16) {  // a free directory entry
            frame[0] = 0xA0;
            frame[8] = frame[9] = 0xFF;  // no next block: psx-spx's FFFFh for a last block
        } else if (f < 36) {  // no broken sector
            std::fill(frame, frame + 4, uint8_t{0xFF});
            frame[8] = frame[9] = 0xFF;
        } else {  // replacement and unused frames, "usually FFh-filled"
            std::fill(frame, frame + kSectorBytes, uint8_t{0xFF});
            continue;
        }
        frame_checksum(frame);
    }
}

uint8_t MemoryCard::exchange(uint8_t in, bool* ack) {
    const uint32_t step = step_++;
    const uint32_t sector = uint32_t{msb_} << 8 | lsb_;
    const bool valid = sector < kSectors;
    const uint8_t prev = prev_;
    prev_ = in;
    *ack = true;
    if (step == 0) return 0xFF;  // the address byte: High-Z
    if (step == 1) {
        command_ = in;
        // Anything but R, W or S ends the packet after the command byte (psx-spx).
        *ack = in == 0x52 || in == 0x57 || in == 0x53;
        return flag_;
    }
    if (step == 2) return 0x5A;
    if (step == 3) return 0x5D;
    if (command_ == 0x53) {  // Get ID
        static constexpr uint8_t kId[] = {0x5C, 0x5D, 0x04, 0x00, 0x00, 0x80};
        *ack = step < 9;
        return step < 10 ? kId[step - 4] : 0xFF;
    }
    if (step == 4) {
        msb_ = in;
        return 0x00;
    }
    if (step == 5) {
        lsb_ = in;
        check_ = msb_ ^ lsb_;
        return prev;
    }
    if (command_ == 0x52) {  // Read: 140 bytes in all
        if (step == 6) return 0x5C;
        if (step == 7) return 0x5D;
        // A sector past 3FFh: confirmed as FFFFh, then the card stops (original cards).
        if (step == 8 || step == 9) {
            *ack = valid || step == 8;
            return valid ? (step == 8 ? msb_ : lsb_) : 0xFF;
        }
        if (step < 10 + kSectorBytes) {
            const uint8_t b = data_[sector * kSectorBytes + (step - 10)];
            check_ ^= b;
            return b;
        }
        if (step == 10 + kSectorBytes) return check_;
        *ack = false;
        return 0x47;  // "G": good
    }
    // Write: 138 bytes in all.
    if (step < 6 + kSectorBytes) {
        buf_[step - 6] = in;
        check_ ^= in;
        return prev;
    }
    if (step == 6 + kSectorBytes) {
        check_ ^= in;  // 0 if the sent checksum matches
        return prev;
    }
    if (step == 7 + kSectorBytes) return 0x5C;
    if (step == 8 + kSectorBytes) return 0x5D;
    *ack = false;
    if (!valid) return 0xFF;
    if (check_ != 0) return 0x4E;  // "N": bad checksum, nothing written
    std::copy(buf_.begin(), buf_.end(), data_.begin() + sector * kSectorBytes);
    dirty_.set(sector);
    // shortcut: psx-spx says a write clears FLAG bit 3, not whether a failed one does; only a
    // good write clears it here.
    flag_ &= ~kFlagFresh;
    return 0x47;
}

}  // namespace anqa::ps1
