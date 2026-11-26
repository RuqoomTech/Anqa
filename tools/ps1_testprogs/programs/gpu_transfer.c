// GPU transfers (#86): CPU to VRAM through GP0 and by DMA, VRAM to VRAM, VRAM to CPU through
// GPUREAD and by DMA, GPUSTAT bit 27, GP1(10h) and the GP0(1Fh) interrupt. The display is
// checked against tools/golden/ps1_gpu_transfer.txt.
#include "gpu_lib.h"

static volatile unsigned buffer[128];

int main(void) {
    gpu_setup();
    fill(0x202020, 0, 0, 320, 240);  // grey 20h: 4 | 4 << 5 | 4 << 10, 1084h

    // 4x2 halfwords 1-8 to (10, 10) through GP0, read back through GPUREAD.
    GP0 = 0xA0000000;
    GP0 = 10 | 10 << 16;
    GP0 = 4 | 2 << 16;
    for (unsigned i = 1; i < 9; i += 2) GP0 = i | (i + 1) << 16;
    GP0 = 0xC0000000;
    GP0 = 10 | 10 << 16;
    GP0 = 4 | 2 << 16;
    __results[0] = GP1 >> 27 & 1;  // expect 0 0x1  ready to send
    for (unsigned i = 0; i < 4; i++) __results[1 + i] = GP0;
    // expect 1 0x00020001
    // expect 2 0x00040003
    // expect 3 0x00060005
    // expect 4 0x00080007
    __results[5] = GP1 >> 27 & 1;  // expect 5 0x0  all sent

    // VRAM to VRAM to (20, 10), read back by DMA.
    GP0 = 0x80000000;
    GP0 = 10 | 10 << 16;
    GP0 = 20 | 10 << 16;
    GP0 = 4 | 2 << 16;
    GP1 = 0x04000003;  // DMA from GPUREAD
    GP0 = 0xC0000000;
    GP0 = 20 | 10 << 16;
    GP0 = 4 | 2 << 16;
    dma_gpu(buffer, 4, 1, 0);
    GP1 = 0x04000000;
    for (unsigned i = 0; i < 4; i++) __results[6 + i] = buffer[i];
    // expect 6 0x00020001
    // expect 7 0x00040003
    // expect 8 0x00060005
    // expect 9 0x00080007

    // A 16x16 gradient by DMA to (100, 100): red x, green y. Then three copies beside it.
    for (unsigned y = 0; y < 16; y++) {
        for (unsigned x = 0; x < 16; x += 2) buffer[y << 3 | x >> 1] = (x | y << 5) | (x + 1 | y << 5) << 16;
    }
    GP1 = 0x04000002;
    GP0 = 0xA0000000;
    GP0 = 100 | 100 << 16;
    GP0 = 16 | 16 << 16;
    dma_gpu(buffer, 16, 8, 1);
    GP1 = 0x04000000;
    for (unsigned c = 1; c < 4; c++) {
        GP0 = 0x80000000;
        GP0 = 100 | 100 << 16;
        GP0 = (100 + (c << 5)) | 100 << 16;
        GP0 = 16 | 16 << 16;
    }
    __results[10] = pixel(105, 103);  // expect 10 0x0065  5 | 3 << 5
    __results[11] = pixel(201, 115);  // expect 11 0x01E5  the third copy, at 196: 5 | 15 << 5
    __results[12] = pixel(116, 100);  // expect 12 0x1084  the background, just past it

    // GP1(10h) index 5: the drawing offset, (3, -2) as two 11-bit fields.
    GP0 = 0xE5000000 | 3 | 0x7FE << 11;
    GP1 = 0x10000005;
    __results[13] = GP0;  // expect 13 0x003FF003
    GP0 = 0xE5000000;

    // GP0(1Fh): IRQ 1 and GPUSTAT bit 24, until GP1(02h).
    I_STAT = 0;
    GP0 = 0x1F000000;
    __results[14] = I_STAT & 2;         // expect 14 0x2
    __results[15] = GP1 >> 24 & 1;      // expect 15 0x1
    GP1 = 0x02000000;
    __results[16] = GP1 >> 24 & 1;      // expect 16 0x0
    I_STAT = 0;
    return 0;
}
