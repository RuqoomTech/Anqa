# DMA test (#85), from psx-spx "DMA Channels": channel 6 builds an ordering table and channel
# 2 sends a block to the GPU, with DICR's flags and I_STAT bit 3. Transfers finish at once
# here (a shortcut), so their results read back straight away. Tables at 80100000h, free RAM
# below __results.

    .set noreorder
    .set noat
    .text
    .globl main
main:
    la      $s7, __results
    li      $s0, 0x1F801000            # the I/O ports
    lw      $t0, 0xF0($s0)             # DPCR's reset value
    nop
    sw      $t0, 0($s7)
    # expect 0 0x07654321

    # Channel 6: 4 entries ending at 8010000Ch, each pointing at the one below.
    li      $t0, 0x0F654321
    sw      $t0, 0xF0($s0)             # DPCR: channel 6 on
    li      $t0, 0x8010000C
    sw      $t0, 0xE0($s0)             # MADR
    li      $t0, 4
    sw      $t0, 0xE4($s0)             # BCR
    li      $t0, 0x11000002
    sw      $t0, 0xE8($s0)             # CHCR: start, trigger, backwards
    lw      $t1, 0xE8($s0)
    li      $t2, 0x80100000
    lw      $t3, 0($t2)
    lw      $t4, 4($t2)
    lw      $t5, 8($t2)
    lw      $t6, 12($t2)
    sw      $t1, 4($s7)
    # expect 1 0x00000002  done: start and trigger clear, bit 1 always 1
    sw      $t3, 8($s7)
    # expect 2 0x00FFFFFF  the end code
    sw      $t4, 12($s7)
    # expect 3 0x00100000
    sw      $t5, 16($s7)
    # expect 4 0x00100004
    sw      $t6, 20($s7)
    # expect 5 0x00100008

    # Channel 2: one GP0 word from RAM, with DICR's IRQ for it.
    li      $t0, 0x0F654B21
    sw      $t0, 0xF0($s0)             # DPCR: channel 2 on too
    li      $t0, 0x00840000
    sw      $t0, 0xF4($s0)             # DICR: channel 2's IRQ and the master enable
    sw      $zero, 0x70($s0)           # I_STAT: acknowledge everything
    li      $t2, 0x80100100
    li      $t0, 0xE1000000
    sw      $t0, 0($t2)                # GP0(E1h)
    li      $t0, 0x00100100
    sw      $t0, 0xA0($s0)             # MADR
    li      $t0, 0x00010001
    sw      $t0, 0xA4($s0)             # BCR: 1 block of 1 word
    li      $t0, 0x01000201
    sw      $t0, 0xA8($s0)             # CHCR: RAM to GPU, slice mode, start
    lw      $t1, 0xA8($s0)
    lw      $t3, 0xF4($s0)
    lw      $t4, 0x70($s0)
    lw      $t5, 0x814($s0)            # GPUSTAT
    sw      $t1, 24($s7)
    # expect 6 0x00000201
    sw      $t3, 28($s7)
    # expect 7 0x84840000  channel 2's flag and the master flag
    sw      $t4, 32($s7)
    # expect 8 0x00000008  IRQ 3, DMA
    sw      $t5, 36($s7)
    # expect 9 0x14802000  ready (the reset value), in VBlank so bit 31 is 0
    li      $t0, 0x04840000
    sw      $t0, 0xF4($s0)             # acknowledge channel 2's flag
    lw      $t3, 0xF4($s0)
    nop
    sw      $t3, 40($s7)
    # expect 10 0x00840000

    jr      $ra
    nop
