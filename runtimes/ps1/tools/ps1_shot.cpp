// ps1_shot <bios.bin> <frames> <out.ppm> (#86): runs a BIOS image on the bare system for that
// many frames (to each VBlank) and writes the GPU's display as a PPM, printing its size and
// its golden hash (FNV-1a 64 of the RGBA8 pixels, as anqa_run --golden prints).
// A real BIOS's screen is Sony's: keep its image local, never commit or post it.
#include "golden.h"
#include "system.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: ps1_shot <bios.bin> <frames> <out.ppm>\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<uint8_t> image{std::istreambuf_iterator<char>(in), {}};
    anqa::ps1::System sys(nullptr, nullptr);
    std::string err;
    if (!in || !sys.load_bios(image, &err)) {
        std::fprintf(stderr, "ps1_shot: %s: %s\n", argv[1], in ? err.c_str() : "can't read it");
        return 1;
    }
    for (long n = std::strtol(argv[2], nullptr, 10); n > 0; --n) sys.run_frame();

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
