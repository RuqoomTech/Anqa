#include "mem/bus.h"

#include <bit>
#include <cstdio>
#include <cstring>

namespace anqa::ps1 {
namespace {

static_assert(std::endian::native == std::endian::little, "guest memory is stored as the host's bytes");

constexpr uint32_t kRamWindow = 8 * 1024 * 1024;
constexpr uint32_t kExpansion1 = 0x1F000000, kExpansion1Bytes = 8 * 1024 * 1024;
constexpr uint32_t kScratchpad = 0x1F800000;
constexpr uint32_t kIo = 0x1F801000;
constexpr uint32_t kExpansion2 = 0x1F802000, kExpansion2Bytes = 8 * 1024;
constexpr uint32_t kBios = 0x1FC00000;
constexpr uint32_t kCacheControl = 0xFFFE0130;

bool in(uint32_t phys, uint32_t base, uint32_t bytes) { return phys - base < bytes; }

}  // namespace

Bus::Bus(LogFn log, void* user)
    : log_(log), user_(user), ram_(std::make_unique<std::array<uint8_t, kRamBytes>>()),
      bios_(std::make_unique<std::array<uint8_t, kBiosBytes>>()) {}

bool Bus::load_bios(std::span<const uint8_t> image, std::string* err) {
    if (image.size() != kBiosBytes) {
        *err = "BIOS is " + std::to_string(image.size()) + " bytes, not " + std::to_string(kBiosBytes);
        return false;
    }
    std::memcpy(bios_->data(), image.data(), kBiosBytes);
    return true;
}

void Bus::note(const char* what, uint32_t addr, uint32_t size, bool write) {
    if (!log_ || logged_ > kLogLimit) return;
    char line[128];
    if (logged_++ == kLogLimit) {
        std::snprintf(line, sizeof line, "bus: more than %u accesses logged; counting the rest only", kLogLimit);
    } else {
        std::snprintf(line, sizeof line, "bus: %s%u at 0x%08x: %s", write ? "write" : "read", size * 8, addr, what);
    }
    log_(user_, line);
}

bool Bus::access(uint32_t addr, void* v, uint32_t size, bool write) {
    if (addr & (size - 1)) {  // the CPU's address error comes first; refused so no array is overrun
        note("misaligned, refused", addr, size, write);
        if (!write) std::memset(v, 0, size);
        return false;
    }
    uint8_t* mem = nullptr;
    const uint32_t segment = addr >> 29;  // 0-3 KUSEG, 4 KSEG0, 5 KSEG1, 6-7 KSEG2
    const uint32_t phys = addr & 0x1FFFFFFF;
    if (segment >= 6) {
        if ((addr & ~3u) == kCacheControl) mem = reinterpret_cast<uint8_t*>(&cache_control_) + (addr & 3);
    } else if (segment == 0 || segment >= 4) {  // KUSEG above 512 MB has nothing
        if (phys < kRamWindow) {
            mem = ram_->data() + (phys & (kRamBytes - 1));
            if (write && code_pages_) {
                const uint32_t page = (phys & (kRamBytes - 1)) >> 12;
                if (code_pages_->page[page]) code_pages_->gen[page] = ++code_pages_->code_gen;
            }
        } else if (in(phys, kScratchpad, kScratchpadBytes)) {
            if (segment != 5) mem = scratchpad_.data() + (phys - kScratchpad);
        } else if (in(phys, kIo, kIoBytes)) {
            const uint32_t off = phys - kIo, reg = off & ~3u, shift = (off & 3) * 8;
            if (devices_) {
                const uint32_t bytes = (size == 4 ? 0xFFFFFFFFu : (1u << size * 8) - 1) << shift;
                uint32_t word = 0;
                if (write) {
                    std::memcpy(&word, v, size);
                    if (devices_->io_write(reg, word << shift, bytes)) return true;
                } else if (devices_->io_read(reg, &word, bytes)) {
                    word >>= shift;
                    std::memcpy(v, &word, size);
                    return true;
                }
            }
            // shortcut: a port with no device yet keeps the last value written.
            mem = io_.data() + off;
        } else if (in(phys, kBios, kBiosBytes)) {
            if (write) {
                // shortcut: psx-spx doesn't say whether a ROM write raises a bus error; it's
                // ignored here. Check once the BIOS or a game is seen doing it.
                note("BIOS ROM is read-only, ignored", addr, size, write);
                return true;
            }
            mem = bios_->data() + (phys - kBios);
        } else if (in(phys, kExpansion1, kExpansion1Bytes) || in(phys, kExpansion2, kExpansion2Bytes)) {
            // shortcut: psx-spx doesn't say what an empty expansion region reads; 0 is never
            // the expansion ROM's ID string, which is all the BIOS checks. Logged once each.
            bool& logged = expansion_logged_[phys >= kExpansion2];
            if (!logged && log_) {
                char line[96];
                std::snprintf(line, sizeof line, "bus: expansion %d at 0x%08x: nothing connected", phys >= kExpansion2 ? 2 : 1, addr);
                log_(user_, line);
            }
            logged = true;
            if (!write) std::memset(v, 0, size);
            return true;
        }
    }
    if (!mem) {
        ++unmapped_;
        note("no memory there", addr, size, write);
        if (!write) std::memset(v, 0, size);
        return false;
    }
    if (write) {
        std::memcpy(mem, v, size);
    } else {
        std::memcpy(v, mem, size);
    }
    return true;
}

}  // namespace anqa::ps1
