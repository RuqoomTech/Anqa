// The PS1 memory bus (#83), from psx-spx "Memory Map" and "Memory Control": what answers at
// each CPU address. Pure code: messages go to a log callback, so it runs in tests without a
// host.
//
//   KUSEG 00000000h, KSEG0 80000000h, KSEG1 A0000000h (the same 512 MB of physical space):
//     00000000h  8 MB   main RAM: 2 MB, seen four times (the BIOS's default RAM size setting)
//     1F000000h  8 MB   expansion 1 (nothing connected)
//     1F800000h  1 KB   scratchpad, KUSEG and KSEG0 only
//     1F801000h  4 KB   I/O ports
//     1F802000h  8 KB   expansion 2 (nothing connected)
//     1FC00000h  512 KB BIOS ROM, read-only
//   KSEG2 FFFE0130h     cache control
// Anything else has no memory: the access fails (a bus error on the console) and is logged.
#pragma once

#include "recomp/guest.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace anqa::ps1 {

constexpr uint32_t kRamBytes = 2 * 1024 * 1024;
constexpr uint32_t kScratchpadBytes = 1024;
constexpr uint32_t kBiosBytes = 512 * 1024;
constexpr uint32_t kIoBytes = 4 * 1024;

// The devices behind the I/O ports (#85). `reg` is a 32-bit register's offset from 1F801000h;
// a narrower access has its value shifted into place and `bytes` set to the bits it touches
// (a read too: reading a FIFO port takes its byte).
// false: no device there, so the port stays a plain latch.
class IoDevices {
public:
    virtual bool io_read(uint32_t reg, uint32_t* v, uint32_t bytes) = 0;
    virtual bool io_write(uint32_t reg, uint32_t v, uint32_t bytes) = 0;

protected:
    ~IoDevices() = default;
};

class Bus {
public:
    using LogFn = void (*)(void* user, const char* message);
    // Logs at most this many unmapped or refused accesses; the rest are only counted.
    static constexpr uint32_t kLogLimit = 16;

    explicit Bus(LogFn log = nullptr, void* user = nullptr);

    // The user's BIOS image: exactly kBiosBytes, or false with *err set.
    bool load_bios(std::span<const uint8_t> image, std::string* err);

    // Accesses of 1, 2 or 4 bytes at an address aligned to that size: the CPU raises its
    // address error before calling; a misaligned one is refused and logged. Little-endian.
    // false: no memory there, or misaligned (reads give 0).
    bool read8(uint32_t addr, uint8_t* v) { return access(addr, v, 1, false); }
    bool read16(uint32_t addr, uint16_t* v) { return access(addr, v, 2, false); }
    bool read32(uint32_t addr, uint32_t* v) { return access(addr, v, 4, false); }
    bool write8(uint32_t addr, uint8_t v) { return access(addr, &v, 1, true); }
    bool write16(uint32_t addr, uint16_t v) { return access(addr, &v, 2, true); }
    bool write32(uint32_t addr, uint32_t v) { return access(addr, &v, 4, true); }

    // Accesses that found no memory, logged or not.
    uint64_t unmapped() const { return unmapped_; }

    void set_devices(IoDevices* devices) { devices_ = devices; }

    // For recompiled code (#91): the memory its fast path uses, and the pages it was compiled
    // from, stamped on every write that reaches them (the CPU's or DMA's). nullptr: none.
    uint8_t* ram() { return ram_->data(); }
    uint8_t* scratchpad() { return scratchpad_.data(); }
    void set_code_pages(ps1_code_pages* pages) { code_pages_ = pages; }

private:
    bool access(uint32_t addr, void* v, uint32_t size, bool write);
    void note(const char* what, uint32_t addr, uint32_t size, bool write);

    LogFn log_;
    void* user_;
    // Heap-allocated: the RAM alone is too big for a stack-allocated Bus.
    std::unique_ptr<std::array<uint8_t, kRamBytes>> ram_;
    std::unique_ptr<std::array<uint8_t, kBiosBytes>> bios_;
    std::array<uint8_t, kScratchpadBytes> scratchpad_{};
    std::array<uint8_t, kIoBytes> io_{};
    IoDevices* devices_ = nullptr;
    ps1_code_pages* code_pages_ = nullptr;
    uint32_t cache_control_ = 0;
    uint64_t unmapped_ = 0;
    uint32_t logged_ = 0;
    bool expansion_logged_[2] = {};
};

}  // namespace anqa::ps1
