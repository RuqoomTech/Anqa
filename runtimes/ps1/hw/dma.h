// The PS1 DMA controller (#85), from psx-spx "DMA Channels": seven channels at 1F801080h +
// n*10h (MADR, BCR, CHCR), DPCR at 1F8010F0h and DICR at 1F8010F4h. Burst, slice and
// linked-list transfers between RAM and a device; channel 6 builds an ordering table.
#pragma once

#include "hw/irq.h"
#include "mem/bus.h"

#include <array>
#include <cstdint>

namespace anqa::ps1 {

// A device on a DMA channel: words to it (RAM to device) and from it.
class DmaDevice {
public:
    virtual void dma_write(uint32_t word) = 0;
    virtual uint32_t dma_read() = 0;

protected:
    ~DmaDevice() = default;
};

class Dma {
public:
    enum Channel : uint32_t { MdecIn = 0, MdecOut = 1, Gpu = 2, Cdrom = 3, Spu = 4, Pio = 5, Otc = 6 };

    Dma(Bus& bus, Irq& irq, Bus::LogFn log = nullptr, void* user = nullptr) : bus_(bus), irq_(irq), log_(log), user_(user) {}
    void connect(Channel ch, DmaDevice* device) { devices_[ch] = device; }

    static bool claims(uint32_t reg) { return reg >= 0x080 && reg < 0x100; }
    uint32_t read(uint32_t reg) const;
    void write(uint32_t reg, uint32_t value, uint32_t bytes);

private:
    struct Regs {
        uint32_t madr = 0, bcr = 0, chcr = 0;
    };

    void start(uint32_t ch);  // if enabled and triggered
    void transfer(uint32_t ch);
    void ordering_table(Regs& r);
    void linked_list(uint32_t ch, DmaDevice* device, uint32_t addr);
    uint32_t ram(uint32_t addr);
    void set_ram(uint32_t addr, uint32_t v);
    void update_master();
    void note_once(uint32_t ch, const char* message);

    Bus& bus_;
    Irq& irq_;
    Bus::LogFn log_;
    void* user_;
    std::array<Regs, 7> ch_{};
    std::array<DmaDevice*, 7> devices_{};
    uint32_t dpcr_ = 0x07654321;  // psx-spx: its reset value
    uint32_t dicr_ = 0;
    uint32_t noted_ = 0;  // a bit per channel
};

}  // namespace anqa::ps1
