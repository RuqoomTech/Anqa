#include "hw/dma.h"

#include <cstdio>

namespace anqa::ps1 {
namespace {

// CHCR bits (psx-spx "DMA Channels").
constexpr uint32_t kToDevice = 1u << 0, kBackwards = 1u << 1, kStart = 1u << 24, kTrigger = 1u << 28;
constexpr uint32_t kChcrBits = 0x71770703;  // the bits psx-spx names; the rest read 0
constexpr uint32_t kOtcChcrBits = 0x51000000;  // channel 6: only bits 24, 28 and 30; bit 1 is 1
// DICR: bits 0-6, 15 and 16-23 are written; flags 24-30 are acknowledged with a 1.
constexpr uint32_t kDicrBits = 0x00FF807F, kDicrFlags = 0x7F000000;
constexpr uint32_t kDicrForce = 1u << 15, kDicrMasterEnable = 1u << 23, kDicrMaster = 1u << 31;
constexpr uint32_t kEndCode = 0x00FFFFFF;
constexpr uint32_t kRamMask = (kRamBytes - 1) & ~3u;
constexpr uint64_t kMaxWords = kRamBytes / 4;

const char* const kNames[7] = {"MDEC in", "MDEC out", "GPU", "CD-ROM", "SPU", "PIO", "OTC"};

uint32_t merge(uint32_t old, uint32_t value, uint32_t bytes) { return (old & ~bytes) | (value & bytes); }

}  // namespace

uint32_t Dma::ram(uint32_t addr) {
    uint32_t v = 0;
    bus_.read32(addr & kRamMask, &v);
    return v;
}

void Dma::set_ram(uint32_t addr, uint32_t v) { bus_.write32(addr & kRamMask, v); }

void Dma::note_once(uint32_t ch, const char* message) {
    if (noted_ & (1u << ch)) return;
    noted_ |= 1u << ch;
    if (!log_) return;
    char line[160];
    std::snprintf(line, sizeof line, "dma: channel %u (%s): %s (logged once)", ch, kNames[ch], message);
    log_(user_, line);
}

uint32_t Dma::read(uint32_t reg) const {
    if (reg == 0x0F0) return dpcr_;
    if (reg == 0x0F4) return dicr_;
    if (reg >= 0x0F0) return 0;
    const Regs& r = ch_[(reg - 0x080) >> 4];
    switch (reg & 0xF) {
        case 0x0: return r.madr;
        case 0x4: return r.bcr;
        case 0x8: return r.chcr;
        default: return 0;
    }
}

void Dma::write(uint32_t reg, uint32_t value, uint32_t bytes) {
    if (reg == 0x0F0) {
        dpcr_ = merge(dpcr_, value, bytes);
        for (uint32_t ch = 0; ch < 7; ++ch) start(ch);  // a channel enabled while started
        return;
    }
    if (reg == 0x0F4) {
        const uint32_t v = value & bytes;
        dicr_ = merge(dicr_, v, bytes & kDicrBits);
        dicr_ &= ~(v & kDicrFlags);
        update_master();
        return;
    }
    if (reg >= 0x0F0) return;
    const uint32_t ch = (reg - 0x080) >> 4;
    Regs& r = ch_[ch];
    switch (reg & 0xF) {
        case 0x0: r.madr = merge(r.madr, value, bytes) & 0xFFFFFF; break;
        case 0x4: r.bcr = merge(r.bcr, value, bytes); break;
        case 0x8:
            r.chcr = merge(r.chcr, value, bytes);
            r.chcr = ch == Otc ? (r.chcr & kOtcChcrBits) | kBackwards : r.chcr & kChcrBits;
            start(ch);
            break;
        default: break;
    }
}

void Dma::start(uint32_t ch) {
    const Regs& r = ch_[ch];
    if (!(dpcr_ & (8u << 4 * ch)) || !(r.chcr & kStart)) return;
    // Sync mode 0 waits for bit 28; the others for the device's request.
    // shortcut: every device is always ready.
    if ((r.chcr >> 9 & 3) == 0 && !(r.chcr & kTrigger)) return;
    transfer(ch);
}

void Dma::transfer(uint32_t ch) {
    Regs& r = ch_[ch];
    const uint32_t sync = r.chcr >> 9 & 3;
    DmaDevice* device = devices_[ch];
    if (ch == Otc) {
        ordering_table(r);
    } else if (!device) {
        note_once(ch, "no device on this channel yet; the transfer moved nothing");
    } else if (sync == 2) {
        if (r.chcr & kToDevice) linked_list(ch, device, r.madr);
        else note_once(ch, "a linked list from the device; ignored");
    } else if (sync == 3) {
        note_once(ch, "sync mode 3 is reserved; ignored");
    } else {
        const uint32_t bs = r.bcr & 0xFFFF, ba = r.bcr >> 16;
        uint64_t words = sync == 0 ? (bs ? bs : 0x10000) : uint64_t{bs ? bs : 0x10000} * (ba ? ba : 0x10000);
        if (words > kMaxWords) {
            note_once(ch, "a transfer larger than RAM; cut to RAM's size");
            words = kMaxWords;
        }
        uint32_t addr = r.madr;
        const uint32_t step = r.chcr & kBackwards ? ~3u : 4u;  // -4 or +4
        for (uint64_t i = 0; i < words; ++i, addr += step) {
            if (r.chcr & kToDevice) device->dma_write(ram(addr));
            else set_ram(addr, device->dma_read());
        }
    }
    // shortcut: a transfer finishes at once and the CPU doesn't wait for it; MADR and BCR keep
    // their values.
    r.chcr &= ~(kStart | kTrigger);
    // psx-spx: a flag is set only if both bit 16+n and bit 23 are on; bit 31 then counts it
    // whatever bits 16-22 say later.
    if ((dicr_ >> (16 + ch) & 1) && (dicr_ & kDicrMasterEnable)) dicr_ |= 1u << (24 + ch);
    update_master();
}

// Channel 6: BCR entries from MADR down, each pointing at the one below; the lowest holds the
// end code (psx-spx "Initializing an empty OT").
void Dma::ordering_table(Regs& r) {
    const uint32_t n = r.bcr & 0xFFFF ? r.bcr & 0xFFFF : 0x10000;
    uint32_t addr = r.madr;
    for (uint32_t i = 0; i < n; ++i, addr -= 4) set_ram(addr, i + 1 == n ? kEndCode : (addr - 4) & 0xFFFFFF);
}

// Nodes of a header (bits 24-31 the words that follow, 0-23 the next node) and its words.
void Dma::linked_list(uint32_t ch, DmaDevice* device, uint32_t addr) {
    for (uint64_t nodes = 0; nodes < kMaxWords; ++nodes) {
        const uint32_t header = ram(addr);
        for (uint32_t i = 1; i <= header >> 24; ++i) device->dma_write(ram(addr + 4 * i));
        if (header & 0x800000) return;  // the end code FFFFFFh, or any address with bit 23 set
        addr = header & 0xFFFFFF;
    }
    note_once(ch, "a linked list with more nodes than RAM has words; stopped");
}

void Dma::update_master() {
    const bool was = dicr_ & kDicrMaster;
    const bool on = (dicr_ & kDicrForce) || ((dicr_ & kDicrMasterEnable) && (dicr_ & kDicrFlags));
    dicr_ = on ? dicr_ | kDicrMaster : dicr_ & ~kDicrMaster;
    if (on && !was) irq_.raise(IrqLine::Dma);
}

}  // namespace anqa::ps1
