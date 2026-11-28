// The PS1 SPU (#90, ADR 0017), from psx-spx "Sound Processing Unit (SPU)": the registers at
// 1F801C00h-1F801FFFh, 512 KiB of sound RAM written through a FIFO or DMA channel 4, 24
// SPU-ADPCM voices with Gaussian interpolation, ADSR envelopes, volume sweeps, pitch
// modulation and noise, reverb, the capture buffers, IRQ 9 and the CD audio input. It makes
// one stereo sample every 768 CPU cycles (44100 Hz), run lazily up to the cycle sync() gets.
#pragma once

#include "hw/dma.h"
#include "hw/irq.h"

#include <array>
#include <cstdint>
#include <vector>

namespace anqa::ps1 {

class Spu final : public DmaDevice {
public:
    static constexpr uint32_t kRamBytes = 512 * 1024;
    static constexpr uint64_t kCyclesPerSample = 768;  // 33.8688 MHz / 44100 Hz
    static constexpr uint32_t kVoices = 24;
    static constexpr size_t kMaxOutput = 2 * 44100;    // a second of stereo samples; more is dropped
    // shortcut: the CD input holds about a third of a second; more is dropped and an empty
    // queue plays silence. psx-spx doesn't say how the drive and the SPU stay in step.
    static constexpr uint32_t kCdQueue = 16384;

    explicit Spu(Irq& irq) : irq_(irq) {}

    static bool claims(uint32_t reg) { return reg >= 0xC00 && reg < 0x1000; }
    // The ports at `bytes` (see IoDevices). Call sync() first.
    uint32_t read(uint32_t reg, uint32_t bytes) const;
    void write(uint32_t reg, uint32_t value, uint32_t bytes);

    void sync(uint64_t now);  // makes every sample due by CPU cycle `now`

    void dma_write(uint32_t word) override;  // two halfwords to the transfer address, the first in bits 0-15
    uint32_t dma_read() override;

    void cd_input(int16_t left, int16_t right);  // one 44100 Hz frame from the CD-ROM drive

    // The samples made since the caller last cleared it: left, right, left, ...
    std::vector<int16_t>& output() { return out_; }
    std::array<uint8_t, kRamBytes>& ram() { return ram_; }

private:
    enum class Phase : uint8_t { Off, Attack, Decay, Sustain, Release };
    struct Envelope {
        int32_t level = 0;
        uint32_t counter = 0;
    };
    struct Voice {
        uint32_t addr = 0, repeat = 0;  // byte addresses: the block playing, the loop's start
        uint32_t counter = 0;           // the pitch counter: bits 12 and up the sample in the block
        std::array<int16_t, 31> s{};    // the last three samples of the block before, then this block's 28
        int32_t old = 0, older = 0;     // the ADPCM filter's last two samples
        uint8_t flags = 0;              // this block's loop flags
        Phase phase = Phase::Off;
        Envelope adsr, vol[2];
        int16_t out = 0;                // the last sample after the ADSR envelope
    };

    uint16_t& reg(uint32_t port) { return regs_[(port - 0xC00) >> 1]; }
    uint16_t reg(uint32_t port) const { return regs_[(port - 0xC00) >> 1]; }
    uint32_t bits(uint32_t port) const { return reg(port) | uint32_t{reg(port + 2)} << 16; }  // a voice mask
    uint16_t read16(uint32_t port) const;
    void write16(uint32_t port, uint16_t v);

    void tick();
    void key_on(uint32_t voice);
    void decode(uint32_t voice);  // the block at the voice's address
    void step_adsr(Voice& v, uint32_t voice);
    void sweep(Envelope& e, uint16_t reg);
    void reverb(int32_t in_l, int32_t in_r, int32_t* out_l, int32_t* out_r);
    uint32_t reverb_addr(int32_t bytes) const;
    int32_t reverb_read(int32_t bytes) const;
    void reverb_write(int32_t bytes, int32_t v);
    void touch(uint32_t addr);  // IRQ 9 if the halfword at `addr` is the IRQ address
    void raise();
    uint16_t ram16(uint32_t addr) const { return static_cast<uint16_t>(ram_[addr & (kRamBytes - 2)] | ram_[(addr & (kRamBytes - 2)) + 1] << 8); }
    void set_ram16(uint32_t addr, uint16_t v);

    Irq& irq_;
    std::array<uint8_t, kRamBytes> ram_{};
    std::array<uint16_t, 0x200> regs_{};  // as last written; some read something else
    std::array<Voice, kVoices> voices_{};
    Envelope main_[2];
    uint32_t endx_ = 0;
    bool irq_flag_ = false;
    uint32_t transfer_ = 0;  // the transfer's byte address
    std::array<uint16_t, 32> fifo_{};
    uint32_t fifo_size_ = 0;
    int32_t noise_timer_ = 0;
    uint16_t noise_ = 0;
    uint32_t capture_ = 0;  // the capture buffers' halfword index, 0-1FFh
    uint32_t reverb_ = 0;   // the reverb work area's current byte address
    // The reverb's 44100 Hz input and output histories for its resampling filter.
    std::array<std::array<int16_t, 64>, 2> rev_in_{}, rev_out_{};
    uint32_t rev_pos_ = 0;
    std::array<uint32_t, kCdQueue> cd_{};  // left in bits 0-15, right in 16-31
    uint32_t cd_head_ = 0, cd_size_ = 0;
    uint64_t next_ = kCyclesPerSample;  // the CPU cycle of the next sample
    std::vector<int16_t> out_;
};

}  // namespace anqa::ps1
