// A memory card (#88, ADR 0016), from psx-spx "Memory Card Read/Write Commands" and "Memory
// Card Data Format": address 81h, then Read (52h), Write (57h) or Get ID (53h), over 1024
// sectors (frames) of 128 bytes. The card's bytes are plain memory; the runtime keeps them in
// a file and writes back the sectors marked dirty.
#pragma once

#include "hw/sio.h"

#include <array>
#include <bitset>
#include <cstdint>

namespace anqa::ps1 {

class MemoryCard final : public SioDevice {
public:
    static constexpr uint32_t kSectorBytes = 128, kSectors = 1024, kBytes = kSectorBytes * kSectors;
    static constexpr uint8_t kFlagFresh = 0x08;  // FLAG bit 3: no write since power-up

    MemoryCard() { format(); }

    // A blank formatted card: the header, 15 free directory frames, an empty broken sector
    // list, and zeros in every data block. Marks nothing dirty.
    void format();

    std::array<uint8_t, kBytes>& data() { return data_; }
    // Sectors written since the caller last cleared them.
    std::bitset<kSectors>& dirty() { return dirty_; }
    uint8_t flag() const { return flag_; }

    uint8_t address() const override { return 0x81; }
    void select() override { step_ = 0; }
    uint8_t exchange(uint8_t in, bool* ack) override;

private:
    std::array<uint8_t, kBytes> data_{};
    std::bitset<kSectors> dirty_;
    std::array<uint8_t, kSectorBytes> buf_{};  // a Write's data, until its end byte
    uint8_t flag_ = kFlagFresh;
    uint32_t step_ = 0;
    uint8_t command_ = 0, msb_ = 0, lsb_ = 0, check_ = 0, prev_ = 0;
};

}  // namespace anqa::ps1
