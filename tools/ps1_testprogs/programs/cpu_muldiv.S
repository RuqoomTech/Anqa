# CPU test (#84): multiply and divide through HI and LO, including division by zero and
# 0x80000000 / -1, whose results psx-spx documents ("Division by zero"). Two instructions
# separate each mfhi/mflo from the next HI/LO write (lint.py).

    .set noreorder
    .set noat
    .text
    .globl main
main:
    la      $s7, __results
    li      $t0, -3
    li      $t1, 7

    mult    $t0, $t1                   # -21
    mflo    $t2
    mfhi    $t3
    sw      $t2, 0($s7)                # expect 0 0xFFFFFFEB
    sw      $t3, 4($s7)                # expect 1 0xFFFFFFFF
    multu   $t0, $t1                   # 0xFFFFFFFD * 7 = 0x6FFFFFFEB
    mflo    $t2
    mfhi    $t3
    sw      $t2, 8($s7)                # expect 2 0xFFFFFFEB
    sw      $t3, 12($s7)               # expect 3 0x00000006

    div     $zero, $t1, $t0            # 7 / -3: quotient rounds toward zero
    mflo    $t2
    mfhi    $t3
    sw      $t2, 16($s7)               # expect 4 0xFFFFFFFE
    sw      $t3, 20($s7)               # expect 5 0x00000001
    li      $t4, -7
    li      $t5, 2
    div     $zero, $t4, $t5            # -7 / 2: the remainder takes the dividend's sign
    mflo    $t2
    mfhi    $t3
    sw      $t2, 24($s7)               # expect 6 0xFFFFFFFD
    sw      $t3, 28($s7)               # expect 7 0xFFFFFFFF
    divu    $zero, $t0, $t1            # 4294967293 / 7
    mflo    $t2
    mfhi    $t3
    sw      $t2, 32($s7)               # expect 8 0x24924924
    sw      $t3, 36($s7)               # expect 9 0x00000001

    li      $t4, 5
    div     $zero, $t4, $zero          # positive / 0: LO -1, HI the dividend
    mflo    $t2
    mfhi    $t3
    sw      $t2, 40($s7)               # expect 10 0xFFFFFFFF
    sw      $t3, 44($s7)               # expect 11 0x00000005
    li      $t4, -5
    div     $zero, $t4, $zero          # negative / 0: LO +1, HI the dividend
    mflo    $t2
    mfhi    $t3
    sw      $t2, 48($s7)               # expect 12 0x00000001
    sw      $t3, 52($s7)               # expect 13 0xFFFFFFFB
    li      $t4, 5
    divu    $zero, $t4, $zero          # unsigned / 0: LO 0xFFFFFFFF, HI the dividend
    mflo    $t2
    mfhi    $t3
    sw      $t2, 56($s7)               # expect 14 0xFFFFFFFF
    sw      $t3, 60($s7)               # expect 15 0x00000005
    li      $t4, 0x80000000
    li      $t5, -1
    div     $zero, $t4, $t5            # 0x80000000 / -1: LO 0x80000000, HI 0
    mflo    $t2
    mfhi    $t3
    sw      $t2, 64($s7)               # expect 16 0x80000000
    sw      $t3, 68($s7)               # HI 0: an unlisted slot

    mthi    $t1
    mtlo    $t0
    mfhi    $t2
    mflo    $t3
    sw      $t2, 76($s7)               # expect 19 0x00000007
    sw      $t3, 80($s7)               # expect 20 0xFFFFFFFD

    jr      $ra
    nop
