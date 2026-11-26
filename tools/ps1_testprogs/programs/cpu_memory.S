# CPU test (#84): loads and stores of each width, sign and zero extension, the unaligned
# lwl/lwr/swl/swr (little-endian), and the RAM, KSEG1 and scratchpad views of psx-spx's
# memory map. Each loaded register is used two instructions later (the load delay slot).

    .set noreorder
    .set noat
    .text
    .globl main
main:
    la      $s7, __results
    la      $s0, buf

    lb      $t0, 3($s0)
    lb      $t1, 7($s0)
    lbu     $t2, 7($s0)
    sw      $t0, 0($s7)                # expect 0 0x00000044
    sw      $t1, 4($s7)                # expect 1 0xFFFFFF88
    sw      $t2, 8($s7)                # expect 2 0x00000088
    lh      $t0, 6($s0)
    lhu     $t1, 6($s0)
    lw      $t2, 4($s0)
    sw      $t0, 12($s7)               # expect 3 0xFFFF8877
    sw      $t1, 16($s7)               # expect 4 0x00008877
    sw      $t2, 20($s7)               # expect 5 0x88776655

    # Unaligned words: lwr fills the low bytes, lwl the high ones (allowed back to back).
    lwr     $t0, 1($s0)
    lwl     $t0, 4($s0)
    lwr     $t1, 2($s0)
    lwl     $t1, 5($s0)
    lwr     $t2, 3($s0)
    lwl     $t2, 6($s0)
    sw      $t0, 24($s7)               # expect 6 0x55443322
    sw      $t1, 28($s7)               # expect 7 0x66554433
    sw      $t2, 32($s7)               # expect 8 0x77665544
    # Alone, each keeps the register's other bytes.
    li      $t0, 0xAABBCCDD
    lwl     $t0, 1($s0)                # bytes 0-1 into the top half
    li      $t1, 0xAABBCCDD
    lwr     $t1, 2($s0)                # bytes 2-3 into the bottom half
    nop
    sw      $t0, 36($s7)               # expect 9 0x2211CCDD
    sw      $t1, 40($s7)               # expect 10 0xAABB4433

    li      $t3, 0x12345678
    sb      $t3, 9($s0)                # word 8 starts as 0
    sh      $t3, 10($s0)
    lw      $t0, 8($s0)
    swl     $t3, 13($s0)               # word 12 starts as 0: the top two bytes into bytes 0-1
    swr     $t3, 17($s0)               # word 16 starts as 0xAAAAAAAA: the low three bytes into bytes 1-3
    sw      $t0, 44($s7)               # expect 11 0x56787800
    lw      $t0, 12($s0)
    lw      $t1, 16($s0)
    nop
    sw      $t0, 48($s7)               # expect 12 0x00001234
    sw      $t1, 52($s7)               # expect 13 0x345678AA
    swr     $t3, 21($s0)               # an unaligned store pair across words 20 and 24
    swl     $t3, 24($s0)
    lw      $t0, 20($s0)
    lw      $t1, 24($s0)
    nop
    sw      $t0, 56($s7)               # expect 14 0x34567800
    sw      $t1, 60($s7)               # expect 15 0x00000012

    # The memory map: RAM's 2 MB seen again 2 MB higher, KSEG1 as the same RAM, scratchpad.
    li      $t4, 0x80100000
    li      $t5, 0xCAFEF00D
    sw      $t5, 0($t4)
    li      $t6, 0x80300000
    lw      $t0, 0($t6)
    li      $t6, 0xA0100000
    lw      $t1, 0($t6)
    sw      $t0, 64($s7)               # expect 16 0xCAFEF00D
    sw      $t1, 68($s7)               # expect 17 0xCAFEF00D
    li      $t4, 0x1F800000
    sw      $t5, 0x3FC($t4)            # the scratchpad's last word
    lw      $t0, 0x3FC($t4)
    nop
    sw      $t0, 72($s7)               # expect 18 0xCAFEF00D

    jr      $ra
    nop

    .data
    .p2align 2
buf:
    .word   0x44332211, 0x88776655, 0, 0, 0xAAAAAAAA, 0, 0
