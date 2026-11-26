// PS1 video timing (#85), from psx-spx "GPU Timings": the NTSC video clock, scanlines and the
// blanking the timers and VBlank use. Times are CPU cycles; the video clock runs faster.
#pragma once

#include <cstdint>

namespace anqa::ps1 {

// shortcut: NTSC non-interlaced only (Ridge Racer USA and SCPH1001); PAL with a PAL release.
constexpr uint32_t kVideoPerLine = 3413, kLines = 263;  // video cycles a scanline, lines a frame
// shortcut: blanking at GP1(06h) and GP1(07h)'s reset ranges (x 200h-C00h, lines 16-255);
// the GPU (#86) moves them with those commands.
constexpr uint32_t kHblankEnd = 0x200, kHblankStart = 0xC00;  // video cycles into a scanline
constexpr uint32_t kVblankEnd = 16, kVblankStart = 256;       // scanlines

// The NTSC video clock, 53.693175 MHz, over the CPU's 33.8688 MHz: 715909/451584.
constexpr uint64_t kVideoNum = 715909, kVideoDen = 451584;

inline uint64_t video_cycles(uint64_t cpu) {
    return static_cast<uint64_t>(static_cast<unsigned __int128>(cpu) * kVideoNum / kVideoDen);
}
// The first CPU cycle at which video_cycles() reaches `video`.
inline uint64_t cpu_cycle_at(uint64_t video) {
    return static_cast<uint64_t>((static_cast<unsigned __int128>(video) * kVideoDen + kVideoNum - 1) / kVideoNum);
}

}  // namespace anqa::ps1
