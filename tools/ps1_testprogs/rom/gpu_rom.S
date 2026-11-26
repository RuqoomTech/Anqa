# A boot ROM for the plugin test (#86): our own code standing in for the BIOS at BFC00000h
# (never a dump). It draws one screen through the GPU's ports and waits, so anqa_run's last
# frame shows it through the plugin's Vulkan upload (ADR 0013). From psx-spx "Graphics
# Processing Unit (GPU)". 15 GP0 words and 4 GP1 commands, which run_plugin.cmake checks.

    .set noreorder
    .set noat
    .section .text.start, "ax"
    .globl _start
_start:
    li      $s0, 0x1F801000            # the I/O ports
    sw      $zero, 0x814($s0)          # GP1(00h): reset
    li      $t0, 0x08000001
    sw      $t0, 0x814($s0)            # GP1(08h): 320x240, 15 bits
    li      $t0, 0x05000000
    sw      $t0, 0x814($s0)            # GP1(05h): the display from VRAM (0, 0)
    li      $t0, 0x03000000
    sw      $t0, 0x814($s0)            # GP1(03h): display on

    li      $t0, 0xE3000000
    sw      $t0, 0x810($s0)            # GP0(E3h): area from (0, 0)
    li      $t0, 0xE403BD3F
    sw      $t0, 0x810($s0)            # GP0(E4h): to (319, 239)
    li      $t0, 0xE5000000
    sw      $t0, 0x810($s0)            # GP0(E5h): offset 0

    li      $t0, 0x02400000
    sw      $t0, 0x810($s0)            # GP0(02h): fill, blue 40h
    sw      $zero, 0x810($s0)          # at (0, 0)
    li      $t0, 0x00F00140
    sw      $t0, 0x810($s0)            # 320x240

    li      $t0, 0x300000F8
    sw      $t0, 0x810($s0)            # GP0(30h): a Gouraud triangle, red
    li      $t0, 0x0028003C
    sw      $t0, 0x810($s0)            # at (60, 40)
    li      $t0, 0x0000F800
    sw      $t0, 0x810($s0)            # green
    li      $t0, 0x00280104
    sw      $t0, 0x810($s0)            # at (260, 40)
    li      $t0, 0x00F80000
    sw      $t0, 0x810($s0)            # blue
    li      $t0, 0x00C800A0
    sw      $t0, 0x810($s0)            # at (160, 200)

    li      $t0, 0x40FFFFFF
    sw      $t0, 0x810($s0)            # GP0(40h): a white line
    li      $t0, 0x00D2003C
    sw      $t0, 0x810($s0)            # from (60, 210)
    li      $t0, 0x00D20104
    sw      $t0, 0x810($s0)            # to (260, 210)

1:  b       1b
    nop
