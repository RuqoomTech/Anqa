// The PS1 CD-ROM controller (#87, ADR 0014), from psx-spx "CDROM Drive": four ports at
// 1F801800h-1F801803h behind an index (bank) register, a parameter FIFO, a response FIFO,
// interrupt types INT1-INT5 with their enable mask (IRQ 2), and the sector buffer read through
// 1F801802h or DMA channel 3. Commands answer after psx-spx's average delays; sectors come
// from the CUE/BIN reader (#81) at 75 a second, or 150 at double speed.
//
// An INT waits for the last one to be acknowledged, and so does everything after it: a new
// command's first response, a second response, the next sector.
//
// Its audio (#90, ADR 0017): Play's CD-DA sectors and XA-ADPCM sectors, through the volume
// matrix and Mute, go to the SPU's CD input.
#pragma once

#include "disc/disc.h"
#include "hw/dma.h"
#include "hw/irq.h"
#include "hw/spu.h"
#include "hw/xa.h"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <vector>

namespace anqa::ps1 {

class Cdrom final : public DmaDevice {
public:
    static constexpr uint64_t kNever = UINT64_MAX;
    // psx-spx's timings, in CPU cycles.
    static constexpr uint64_t kAckMotorOn = 0xC4E1;   // the first response, the motor on
    static constexpr uint64_t kAckMotorOff = 0x5CF4;  // and off
    static constexpr uint64_t kAckInit = 0x13CCE;     // Init's first response
    static constexpr uint64_t kGetIdSecond = 0x4A00;  // GetID's second response, after the first
    static constexpr uint64_t kPauseSingle = 0x21181C, kPauseDouble = 0x10BD93, kPausePaused = 0x1DF2;
    static constexpr uint64_t kSectorSingle = 33868800 / 75, kSectorDouble = kSectorSingle / 2;
    // shortcut: psx-spx has no seek or spin-up time ("still unknown"); every seek, and the
    // second response of Init, MotorOn and Stop, takes this. Measure it if a game's timing
    // depends on it.
    static constexpr uint64_t kSeek = 100000;
    // shortcut: psx-spx gives no gap between an acknowledge and the next INT; this one keeps
    // an IRQ handler that acknowledges the drive before I_STAT from losing the next edge.
    static constexpr uint64_t kAfterAck = 2000;

    // `log` gets the first sector read that fails.
    explicit Cdrom(Irq& irq, Bus::LogFn log = nullptr, void* user = nullptr) : irq_(irq), log_(log), user_(user) {}

    static bool claims(uint32_t reg) { return reg == 0x800; }
    // nullptr: no disc. shortcut: the lid never opens, so a disc is only inserted at reset.
    void insert(std::unique_ptr<Disc> disc);
    const Disc* disc() const { return disc_.get(); }
    void connect(Spu* spu) { spu_ = spu; }  // where its audio goes; nullptr: nowhere

    // The ports at `bytes` (see IoDevices). A 16-bit read of 1F801802h is two data bytes.
    uint32_t read(uint32_t bytes);
    void write(uint32_t value, uint32_t bytes, uint64_t now);

    // Delivers what is due by `now`; next_event() is when to call it again (kNever: not
    // before the next register write).
    void run(uint64_t now);
    uint64_t next_event() const;

    void dma_write(uint32_t) override {}  // nothing goes to the drive by DMA
    uint32_t dma_read() override;          // four data bytes, the first in bits 0-7

private:
    enum class State : uint8_t { Idle, Read, Play };

    uint8_t stat() const;
    uint8_t read_port(uint32_t port);
    void write_port(uint32_t port, uint8_t v, uint64_t now);
    uint8_t data_byte();
    void respond(uint8_t type, std::initializer_list<uint8_t> bytes);
    void error(uint8_t code) { respond(5, {static_cast<uint8_t>(stat() | 1), code}); }
    void execute(uint64_t t);  // the command's first response at cycle t
    void finish();             // its second
    void sector(uint64_t t);  // the next sector read or played
    bool quiet_sector() const;
    uint64_t gated_event() const;
    void play(uint32_t lba);                // a sector's CD-DA to the SPU
    void audio(int16_t left, int16_t right, bool xa);  // one 44100 Hz frame to the SPU
    void stop_reading(State to);
    uint64_t sector_period() const { return mode_ & 0x80 ? kSectorDouble : kSectorSingle; }
    bool irq_line() const { return mask_ & flags_ & 0x1F; }

    Irq& irq_;
    Spu* spu_ = nullptr;
    Bus::LogFn log_;
    void* user_;
    bool read_failed_ = false;  // logged once
    std::unique_ptr<Disc> disc_;
    uint8_t bank_ = 0;
    std::vector<uint8_t> params_;
    std::array<uint8_t, 16> resp_{};
    uint32_t resp_size_ = 0, resp_pos_ = 0;
    uint8_t mask_ = 0, flags_ = 0;  // HINTMSK, and HINTSTS's INT type
    uint64_t ready_ = 0;            // no INT before this cycle: kAfterAck after the last acknowledge

    uint8_t cmd_ = 0, second_cmd_ = 0;
    std::vector<uint8_t> cmd_params_;
    uint64_t cmd_due_ = kNever, second_due_ = kNever, sector_due_ = kNever;

    State state_ = State::Idle;
    bool motor_ = false, seeking_ = false, seek_pending_ = false;
    uint8_t mode_ = 0, file_ = 0, channel_ = 0;
    uint32_t setloc_ = 0, pos_ = 0;  // Setloc's LBA; the next sector to read or play
    uint32_t loc_ = 0;               // the head: the sector last read or playing, for GetlocP
    uint32_t play_end_ = 0;          // the end of the track playing, for AutoPause

    // The audio volume matrix (psx-spx ATV0-ATV3: L to L, L to R, R to R, R to L): as applied,
    // and as written until ADPCTL bit 5 applies it. 80h is unity.
    std::array<uint8_t, 4> atv_{0x80, 0, 0x80, 0}, atv_next_{0x80, 0, 0x80, 0};
    bool muted_ = false, xa_muted_ = false;  // Mute, and ADPCTL bit 0
    XaDecoder xa_;
    std::vector<int16_t> xa_frames_;

    std::array<uint8_t, kRawSectorBytes> sector_{};  // the last sector delivered with INT1
    bool have_sector_ = false;
    std::array<uint8_t, kRawSectorBytes> data_{};    // the data FIFO: a sector, from data_off_
    uint32_t data_off_ = 0, data_size_ = 0, data_pos_ = 0;
};

}  // namespace anqa::ps1
