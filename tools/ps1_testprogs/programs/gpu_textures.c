// GPU textures (#86): a 4-bit texture and its CLUT sent by DMA, drawn raw by a quad and
// modulated by a rectangle, a 15-bit texture with bit 15, and a scaled quad for the golden
// display (tools/golden/ps1_gpu_textures.txt).
#include "gpu_lib.h"

// The 4-bit texture, 16x16 texels at VRAM (320, 0) (page 5): 4x4-texel blocks whose CLUT
// index is (block x ^ block y) & 3. A halfword holds 4 texels, the lowest nibble first, so
// row v's halfword hx is 4 copies of (hx ^ v / 4) & 3. Two halfwords a word.
static volatile unsigned texture[32];
static const unsigned short kNibbles[4] = {0x0000, 0x1111, 0x2222, 0x3333};
// The CLUT at (320, 32): 0 transparent, then red, green, blue.
static const unsigned kClut[8] = {0x001F0000, 0x7C0003E0, 0, 0, 0, 0, 0, 0};
#define CLUT_ATTR (320 / 16 | 32 << 6)
#define PAGE_ATTR 5  // page X 5 (320), 4 bits, mode 0

static void upload_header(unsigned x, unsigned y, unsigned w, unsigned h) {
    GP0 = 0xA0000000;
    GP0 = x | y << 16;
    GP0 = w | h << 16;
}

int main(void) {
    gpu_setup();
    fill(0x400000, 0, 0, 320, 240);  // blue 40h: 2000h

    for (unsigned v = 0; v < 16; v++) {
        const unsigned b = v >> 2;
        texture[v * 2] = kNibbles[(0 ^ b) & 3] | (unsigned)kNibbles[(1 ^ b) & 3] << 16;
        texture[v * 2 + 1] = kNibbles[(2 ^ b) & 3] | (unsigned)kNibbles[(3 ^ b) & 3] << 16;
    }
    GP1 = 0x04000002;  // DMA to GP0
    upload_header(320, 0, 4, 16);
    dma_gpu(texture, 16, 2, 1);
    GP1 = 0x04000000;
    upload_header(320, 32, 16, 1);
    for (unsigned i = 0; i < 8; i++) GP0 = kClut[i];

    // A raw textured quad, texels 1:1 from (10, 10): u = x - 10, v = y - 10.
    GP0 = 0x2D000000;
    GP0 = 10 | 10 << 16;
    GP0 = 0 | 0 << 8 | CLUT_ATTR << 16;
    GP0 = 26 | 10 << 16;
    GP0 = 16 | 0 << 8 | PAGE_ATTR << 16;
    GP0 = 10 | 26 << 16;
    GP0 = 0 | 16 << 8;
    GP0 = 26 | 26 << 16;
    GP0 = 16 | 16 << 8;
    __results[0] = pixel(10, 10);  // expect 0 0x2000  index 0: transparent
    __results[1] = pixel(14, 10);  // expect 1 0x001F  block (1, 0): index 1
    __results[2] = pixel(18, 10);  // expect 2 0x03E0  block (2, 0)
    __results[3] = pixel(22, 14);  // expect 3 0x03E0  block (3, 1): 3 ^ 1
    __results[4] = pixel(14, 14);  // expect 4 0x2000  block (1, 1): 0
    __results[5] = pixel(25, 25);  // expect 5 0x2000  block (3, 3): 0
    __results[6] = pixel(18, 22);  // expect 6 0x001F  block (2, 3): 1
    __results[7] = GP1 & 0x7FF;    // expect 7 0x005  the quad's page attribute, in GPUSTAT

    // Modulated by 40h: red 31 is F8h, halved to 7Ch: 15.
    GP0 = 0x64404040;
    GP0 = 40 | 10 << 16;
    GP0 = 0 | 0 << 8 | CLUT_ATTR << 16;
    GP0 = 16 | 16 << 16;
    __results[8] = pixel(44, 10);  // expect 8 0x000F
    __results[9] = pixel(40, 10);  // expect 9 0x2000

    // 15 bits at (384, 0), page 6: texels keep bit 15, which only matters for blending.
    upload_header(384, 0, 2, 1);
    GP0 = 0x7FFF | (0x8000u | 0x03E0) << 16;
    GP0 = 0xE1000106;
    GP0 = 0x65000000;
    GP0 = 70 | 10 << 16;
    GP0 = 0;
    GP0 = 2 | 1 << 16;
    __results[10] = pixel(70, 10);  // expect 10 0x7FFF
    __results[11] = pixel(71, 10);  // expect 11 0x83E0

    // The texture four times as big, for the golden display.
    GP0 = 0x2D000000;
    GP0 = 100 | 10 << 16;
    GP0 = 0 | 0 << 8 | CLUT_ATTR << 16;
    GP0 = 164 | 10 << 16;
    GP0 = 16 | 0 << 8 | PAGE_ATTR << 16;
    GP0 = 100 | 74 << 16;
    GP0 = 0 | 16 << 8;
    GP0 = 164 | 74 << 16;
    GP0 = 16 | 16 << 8;
    __results[12] = pixel(104, 10);  // expect 12 0x2000  u 1: still block 0
    __results[13] = pixel(116, 10);  // expect 13 0x001F  u 4: block 1
    return 0;
}
