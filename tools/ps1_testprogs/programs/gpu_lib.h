// Helpers for the GPU test programs (#86), from psx-spx "Graphics Processing Unit (GPU)" and
// "DMA Channels". Commands finish at once in our GPU (a shortcut), but the helpers still wait
// where psx-spx says a program must, so the programs stay right for the real console.
#pragma once

#define IO(off) (*(volatile unsigned*)(0x1F801000u + (off)))
#define GP0 IO(0x810)
#define GP1 IO(0x814)
#define I_STAT IO(0x070)
#define DPCR IO(0x0F0)
#define D2_MADR IO(0x0A0)
#define D2_BCR IO(0x0A4)
#define D2_CHCR IO(0x0A8)

extern volatile unsigned __results[];  // ps1.ld

// Reset, then a 320x240 15-bit display of VRAM from (0,0), turned on; the drawing area is
// the display and the offset 0.
static inline void gpu_setup(void) {
    GP1 = 0x00000000;
    GP1 = 0x08000001;
    GP1 = 0x05000000;
    GP1 = 0x03000000;
    GP0 = 0xE3000000;
    GP0 = 0xE4000000 | 319 | 239 << 10;
    GP0 = 0xE5000000;
}

static inline void fill(unsigned color, unsigned x, unsigned y, unsigned w, unsigned h) {
    GP0 = 0x02000000 | color;
    GP0 = x | y << 16;
    GP0 = w | h << 16;
}

// One VRAM pixel through GPUREAD, once GPUSTAT bit 27 says it's ready.
static inline unsigned pixel(unsigned x, unsigned y) {
    GP0 = 0xC0000000;
    GP0 = x | y << 16;
    GP0 = 0x00010001;
    while (!(GP1 & 1u << 27)) {
    }
    return GP0 & 0xFFFF;
}

// Channel 2 in block mode: `blocks` blocks of `size` words between RAM at `addr` and the GPU,
// to the GPU if `to_gpu`. GP1(04h) must already point the GPU's DMA the same way.
static inline void dma_gpu(const volatile void* addr, unsigned size, unsigned blocks, int to_gpu) {
    DPCR = DPCR | 0x800;  // channel 2 on
    D2_MADR = (unsigned)addr & 0xFFFFFF;
    D2_BCR = size | blocks << 16;
    D2_CHCR = 0x01000200 | (to_gpu ? 1 : 0);
    while (D2_CHCR & 1u << 24) {
    }
}
