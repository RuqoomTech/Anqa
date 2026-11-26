// GPU blending (#86): the four semi-transparency modes, clamping, dithering and the mask bit.
// The display is checked against tools/golden/ps1_gpu_blend.txt.
#include "gpu_lib.h"

static void rect16(unsigned color, unsigned x, unsigned y) {  // 16x16, semi-transparent
    GP0 = 0x7A000000 | color;
    GP0 = x | y << 16;
}

int main(void) {
    gpu_setup();
    fill(0x0000A0, 0, 0, 320, 64);  // red A0h: 20

    // Red 40h (8) over 20, in psx-spx's modes: B/2 + F/2, B + F, B - F, B + F/4.
    for (unsigned mode = 0; mode < 4; mode++) {
        GP0 = 0xE1000000 | mode << 5;
        rect16(0x000040, 10 + (mode << 5), 10);
    }
    __results[0] = pixel(10, 10);  // expect 0 0x000E  14
    __results[1] = pixel(42, 10);  // expect 1 0x001C  28
    __results[2] = pixel(74, 10);  // expect 2 0x000C  12
    __results[3] = pixel(106, 10);  // expect 3 0x0016  22
    __results[4] = pixel(9, 10);   // expect 4 0x0014  the background
    GP0 = 0xE1000020;
    rect16(0x0000F8, 140, 10);  // 20 + 31: clamped
    GP0 = 0xE1000040;
    rect16(0x0000F8, 160, 10);  // 20 - 31: clamped
    __results[5] = pixel(140, 10);  // expect 5 0x001F
    __results[6] = pixel(160, 10);  // expect 6 0x0000

    // Dithered Gouraud: red 0 at (100, 100) and (100, 108), F8h at (108, 100). At (106, 100)
    // the red is 186; dithered by -3 (row 0, column 2), 183: 22. Without dithering, 23.
    GP0 = 0xE1000200;
    for (unsigned d = 0; d < 2; d++) {
        const unsigned x = 100 + (d << 5);
        GP0 = 0x30000000;
        GP0 = x | 100 << 16;
        GP0 = 0x000000F8;
        GP0 = (x + 8) | 100 << 16;
        GP0 = 0x00000000;
        GP0 = x | 108 << 16;
        GP0 = 0xE1000000;  // the second one without
    }
    __results[7] = pixel(106, 100);  // expect 7 0x0016
    __results[8] = pixel(138, 100);  // expect 8 0x0017

    // The mask: drawn with bit 15 set, then a wider red rectangle that skips those pixels.
    GP0 = 0xE6000001;
    GP0 = 0x78FFFFFF;
    GP0 = 150 | 100 << 16;
    GP0 = 0xE6000002;
    GP0 = 0x600000F8;
    GP0 = 150 | 100 << 16;
    GP0 = 32 | 16 << 16;
    GP0 = 0xE6000000;
    __results[9] = pixel(150, 100);   // expect 9 0xFFFF
    __results[10] = pixel(170, 100);  // expect 10 0x001F
    __results[11] = GP1 & 0x1800;     // expect 11 0x0000  the mask bits, cleared again
    return 0;
}
