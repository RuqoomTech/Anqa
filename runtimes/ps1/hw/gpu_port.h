// The GPU's two ports (#85), until the GPU itself (#86) replaces this: from psx-spx "GPU
// Status Register" and "GPU Display Control Commands". GP0 (1F801810h) and GP1 (1F801814h)
// words are counted and the first is logged; GPUSTAT always reads ready, with the display
// mode GP1(08h) sets and the odd/even line bit, so the BIOS doesn't wait for a GPU that isn't
// there. DMA channel 2 writes GP0.
#pragma once

#include "hw/dma.h"
#include "mem/bus.h"

#include <cstdint>

namespace anqa::ps1 {

class GpuPort final : public DmaDevice {
public:
    static constexpr uint32_t kGp0 = 0x810, kGp1 = 0x814;  // offsets from 1F801000h
    static constexpr uint32_t kResetStatus = 0x14802000;   // psx-spx: GPUSTAT after GP1(00h)

    explicit GpuPort(Bus::LogFn log = nullptr, void* user = nullptr) : log_(log), user_(user) {}

    static bool claims(uint32_t reg) { return reg == kGp0 || reg == kGp1; }
    uint32_t read(uint32_t reg) const;  // GPUREAD (0) or GPUSTAT
    void write(uint32_t reg, uint32_t value);

    void dma_write(uint32_t word) override { gp0(word); }
    uint32_t dma_read() override { return 0; }  // shortcut: no VRAM until #86

    // The video position, for GPUSTAT bit 31.
    void scan(uint32_t line, uint64_t frame, bool vblank);

    uint64_t gp0_words() const { return gp0_words_; }
    uint64_t gp1_commands() const { return gp1_commands_; }

private:
    void gp0(uint32_t word);
    void gp1(uint32_t word);
    void first(const char* port, uint32_t word);

    Bus::LogFn log_;
    void* user_;
    uint32_t status_ = kResetStatus;
    bool odd_ = false;
    uint64_t frame_ = 0;
    uint64_t gp0_words_ = 0, gp1_commands_ = 0;
};

}  // namespace anqa::ps1
