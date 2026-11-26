// GPU shapes (#86): flat and Gouraud polygons, lines, polylines, rectangles of every size,
// fills, and the drawing area and offset. Pixels read back through GPUREAD; the whole display
// is checked against tools/golden/ps1_gpu_shapes.txt. A 15-bit pixel is R | G << 5 | B << 10,
// 5 bits each; a command's 8-bit colour keeps its top 5 bits.
#include "gpu_lib.h"

static void tri(unsigned cmd, unsigned a, unsigned b, unsigned c) {
    GP0 = cmd;
    GP0 = a;
    GP0 = b;
    GP0 = c;
}

int main(void) {
    gpu_setup();
    fill(0x400000, 0, 0, 320, 240);  // the background: blue 40h, 2000h

    tri(0x200000F8, 10 | 10 << 16, 60 | 10 << 16, 10 | 60 << 16);  // red, flat
    __results[0] = pixel(10, 10);  // expect 0 0x001F
    __results[1] = pixel(59, 10);  // expect 1 0x001F  59 + 10 < 70: inside
    __results[2] = pixel(60, 10);  // expect 2 0x2000  on the right edge: not drawn

    GP0 = 0x300000F8;  // Gouraud: red, green, blue corners
    GP0 = 100 | 10 << 16;
    GP0 = 0x0000F800;
    GP0 = 150 | 10 << 16;
    GP0 = 0x00F80000;
    GP0 = 100 | 60 << 16;
    __results[3] = pixel(100, 10);  // expect 3 0x001F  the red corner
    __results[4] = pixel(125, 10);  // expect 4 0x01EF  half red, half green: 7Ch each, 15

    GP0 = 0x40FFFFFF;  // a white line, both ends drawn
    GP0 = 10 | 100 << 16;
    GP0 = 60 | 120 << 16;
    __results[5] = pixel(60, 120);  // expect 5 0x7FFF

    GP0 = 0x4800F800;  // a green polyline to its end code
    GP0 = 100 | 100 << 16;
    GP0 = 150 | 100 << 16;
    GP0 = 150 | 150 << 16;
    GP0 = 0x55555555;
    __results[6] = pixel(150, 125);  // expect 6 0x03E0

    GP0 = 0x6000F8F8;  // yellow, 40x30
    GP0 = 200 | 10 << 16;
    GP0 = 40 | 30 << 16;
    __results[7] = pixel(239, 39);  // expect 7 0x03FF
    __results[8] = pixel(240, 10);  // expect 8 0x2000
    GP0 = 0x78F800F8;  // magenta, 16x16
    GP0 = 200 | 60 << 16;
    GP0 = 0x70F8F800;  // cyan, 8x8
    GP0 = 220 | 60 << 16;
    GP0 = 0x68FFFFFF;  // a white dot
    GP0 = 230 | 80 << 16;
    __results[9] = pixel(215, 75);   // expect 9 0x7C1F
    __results[10] = pixel(227, 67);  // expect 10 0x7FE0
    __results[11] = pixel(230, 80);  // expect 11 0x7FFF

    GP0 = 0x28808080;  // a grey quad: 80h is 16 in 5 bits
    GP0 = 10 | 150 << 16;
    GP0 = 60 | 150 << 16;
    GP0 = 10 | 200 << 16;
    GP0 = 60 | 200 << 16;
    __results[12] = pixel(59, 199);  // expect 12 0x4210
    __results[13] = pixel(60, 199);  // expect 13 0x2000

    // Area 250..299 x 150..199, offset (250, 150): a 30x30 rectangle at (-10, -10) lands at
    // 240..269 x 140..169 and is clipped to 250..269 x 150..169.
    GP0 = 0xE3000000 | 250 | 150 << 10;
    GP0 = 0xE4000000 | 299 | 199 << 10;
    GP0 = 0xE5000000 | 250 | 150 << 11;
    GP0 = 0x60FFFFFF;
    GP0 = (0x10000 - 10) | (0x10000u - 10) << 16;
    GP0 = 30 | 30 << 16;
    GP0 = 0xE3000000;
    GP0 = 0xE4000000 | 319 | 239 << 10;
    GP0 = 0xE5000000;
    __results[14] = pixel(250, 150);  // expect 14 0x7FFF
    __results[15] = pixel(249, 150);  // expect 15 0x2000
    __results[16] = pixel(269, 169);  // expect 16 0x7FFF
    __results[17] = pixel(270, 169);  // expect 17 0x2000

    // GPUSTAT without bit 31 (it follows the scanline): ready (26, 28), 320 wide (17), the
    // display on (23 clear), not interlaced (13).
    __results[18] = GP1 & 0x7FFFFFFF;  // expect 18 0x14022000
    return 0;
}
