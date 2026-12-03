// ps1_shot [--disc <dump.cue>] [--wav <out.wav>] [--module <module.so>] <bios.bin> <frames> <out.ppm>
// (#86, #87, #90, #91): runs a BIOS image on
// the bare system for that many frames (to each VBlank) and writes the GPU's display as a PPM,
// printing its size and its golden hash (FNV-1a 64 of the RGBA8 pixels, as anqa_run --golden
// prints). With --disc the dump is in the drive, and the frame where the CPU first runs its
// boot EXE is printed. With --wav the SPU's output is written as a 44100 Hz stereo WAV. With
// --module a recompiled module runs (ps1_recomp's), and how much of the run it did is printed.
// A real BIOS's screen is Sony's and a game's is its publisher's: keep the image local, never
// commit or post it. The same goes for its sound.
#include "disc/boot.h"
#include "golden.h"
#include "system.h"
#include "tools/open_cue.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <dlfcn.h>

namespace {

// Only the recompiled code's lines: the rest are the devices' notes.
void log_recomp(void*, const char* message) {
    if (std::strncmp(message, "recomp:", 7) == 0) std::fprintf(stderr, "ps1_shot: %s\n", message);
}

}  // namespace

int main(int argc, char** argv) {
    const char *cue = nullptr, *wav = nullptr, *module = nullptr;
    std::map<long, uint16_t> presses;  // from this frame on, port 1's pad holds these buttons (hw/pad.h bits)
    bool bad = false;
    while (argc >= 6 && (std::strcmp(argv[1], "--disc") == 0 || std::strcmp(argv[1], "--wav") == 0 ||
                         std::strcmp(argv[1], "--module") == 0 || std::strcmp(argv[1], "--press") == 0)) {
        if (argv[1][2] == 'p') {
            char* end = nullptr;
            const long frame = std::strtol(argv[2], &end, 10);
            const char* hex = *end == ':' ? end + 1 : nullptr;
            const unsigned long buttons = hex ? std::strtoul(hex, &end, 16) : 0x10000;
            bad |= frame < 1 || *end || end == hex || buttons > 0xFFFF;
            presses[frame] = static_cast<uint16_t>(buttons);
        } else {
            (argv[1][2] == 'd' ? cue : argv[1][2] == 'w' ? wav : module) = argv[2];
        }
        argv += 2;
        argc -= 2;
    }
    if (argc != 4 || bad) {
        std::fprintf(stderr,
                     "usage: ps1_shot [--disc <dump.cue>] [--wav <out.wav>] [--module <module.so>]\n"
                     "                [--press <frame>:<hex buttons>]... <bios.bin> <frames> <out.ppm>\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<uint8_t> image{std::istreambuf_iterator<char>(in), {}};
    anqa::ps1::System sys(log_recomp, nullptr);
    std::string err;
    if (!in || !sys.load_bios(image, &err)) {
        std::fprintf(stderr, "ps1_shot: %s: %s\n", argv[1], in ? err.c_str() : "can't read it");
        return 1;
    }
    if (module) {
        void* h = dlopen(module, RTLD_NOW | RTLD_LOCAL);  // open until exit
        const auto fn = h ? reinterpret_cast<ps1_module_fn>(dlsym(h, PS1_MODULE_SYMBOL)) : nullptr;
        if (!fn || !sys.use_module(fn(), &err)) {
            std::fprintf(stderr, "ps1_shot: %s: %s\n", module, fn ? err.c_str() : dlerror());
            return 1;
        }
    }
    std::optional<anqa::ps1::BootExe> exe;
    if (cue) {
        auto disc = anqa::ps1::open_cue(cue, &err);
        if (!disc) {
            std::fprintf(stderr, "ps1_shot: %s\n", err.c_str());
            return 1;
        }
        if (const auto boot = anqa::ps1::find_boot_exe(*disc, &err)) {
            exe = std::move(*boot);
        } else {
            std::printf("ps1_shot: the disc has no boot EXE: %s\n", err.c_str());
        }
        sys.insert_disc(std::move(disc));
    }
    const long frames = std::strtol(argv[2], nullptr, 10);
    bool booted = false;
    std::vector<int16_t> sound;
    for (long n = 1; n <= frames; ++n) {
        if (const auto it = presses.find(n); it != presses.end()) sys.pad().set_buttons(it->second);
        sys.run_frame();
        std::vector<int16_t>& made = sys.spu().output();
        if (wav) sound.insert(sound.end(), made.begin(), made.end());
        made.clear();
        const auto word = [&](uint32_t addr) {
            uint32_t v = 0;
            sys.bus().read32(addr, &v);
            return v;
        };
        if (exe && !booted && anqa::ps1::runs_exe(*exe, sys.cpu().state().pc, word)) {
            booted = true;
            std::printf("ps1_shot: boot EXE running at frame %ld, pc 0x%08x\n", n, sys.cpu().state().pc);
        }
    }
    if (exe && !booted) std::printf("ps1_shot: the boot EXE didn't run, pc 0x%08x\n", sys.cpu().state().pc);
    if (const anqa::ps1::Recompiled* code = sys.recompiled()) {
        std::printf("ps1_shot: recompiled code ran %llu of %llu cycles\n",
                    static_cast<unsigned long long>(code->recompiled_cycles()), static_cast<unsigned long long>(sys.now()));
    }

    if (wav) {  // a canonical 16-bit PCM WAV, little-endian like the host
        std::ofstream f(wav, std::ios::binary);
        const auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
        const auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
        const uint32_t bytes = static_cast<uint32_t>(sound.size() * 2);
        f.write("RIFF", 4);
        u32(36 + bytes);
        f.write("WAVEfmt ", 8);
        u32(16);
        u16(1);  // PCM
        u16(2);
        u32(44100);
        u32(44100 * 4);
        u16(4);
        u16(16);
        f.write("data", 4);
        u32(bytes);
        f.write(reinterpret_cast<const char*>(sound.data()), bytes);
        if (!f) {
            std::fprintf(stderr, "ps1_shot: can't write %s\n", wav);
            return 1;
        }
    }

    const anqa::ps1::Gpu& gpu = sys.gpu();
    const uint32_t w = gpu.display_width(), h = gpu.display_height();
    std::vector<uint8_t> rgba(size_t{w} * h * 4);
    gpu.display_rgba(rgba.data());
    std::ofstream out(argv[3], std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (size_t i = 0; i < rgba.size(); i += 4) out.write(reinterpret_cast<const char*>(&rgba[i]), 3);
    if (!out) {
        std::fprintf(stderr, "ps1_shot: can't write %s\n", argv[3]);
        return 1;
    }
    std::printf("ps1_shot: %ux%u hash %016llx\n", w, h,
                static_cast<unsigned long long>(golden::fnv1a64(rgba.data(), rgba.size())));
    return 0;
}
