# CPU test (#84): arithmetic, logic, shifts and compares. Each result goes to a word at
# __results; the "expect <slot> <value>" comments are worked out by hand from the MIPS R3000
# documentation. Overflow exceptions are in cpu_exceptions.S.

    .set noreorder
    .set noat
    .text
    .globl main
main:
    la      $s7, __results
    li      $t0, 0x7FFFFFFF
    li      $t2, -5                    # 0xFFFFFFFB

    addiu   $t1, $t0, 1                # addiu never traps
    sw      $t1, 0($s7)                # expect 0 0x80000000
    addu    $t1, $t0, $t0
    sw      $t1, 4($s7)                # expect 1 0xFFFFFFFE
    subu    $t1, $zero, $t0
    sw      $t1, 8($s7)                # expect 2 0x80000001
    add     $t1, $t0, $t2              # 0x7FFFFFFF + -5: no overflow
    sw      $t1, 12($s7)               # expect 3 0x7FFFFFFA
    sub     $t1, $zero, $t2
    sw      $t1, 16($s7)               # expect 4 0x00000005
    addi    $t1, $t2, -0x8000          # the immediate is sign-extended
    sw      $t1, 20($s7)               # expect 5 0xFFFF7FFB

    sll     $t1, $t0, 4
    sw      $t1, 24($s7)               # expect 6 0xFFFFFFF0
    srl     $t1, $t2, 28               # logical: zeros in from the left
    sw      $t1, 28($s7)               # expect 7 0x0000000F
    sra     $t1, $t2, 1                # arithmetic: -5 >> 1 is -3
    sw      $t1, 32($s7)               # expect 8 0xFFFFFFFD
    li      $t3, 33                    # variable shifts use the low 5 bits: 33 shifts by 1
    sllv    $t1, $t0, $t3
    sw      $t1, 36($s7)               # expect 9 0xFFFFFFFE
    srlv    $t1, $t2, $t3
    sw      $t1, 40($s7)               # expect 10 0x7FFFFFFD
    srav    $t1, $t2, $t3
    sw      $t1, 44($s7)               # expect 11 0xFFFFFFFD

    slt     $t1, $t2, $zero            # signed: -5 < 0
    sw      $t1, 48($s7)               # expect 12 0x00000001
    sltu    $t1, $zero, $t2            # unsigned: 0 < 0xFFFFFFFB
    sw      $t1, 52($s7)               # expect 13 0x00000001
    sltu    $t1, $t2, $zero            # 0xFFFFFFFB < 0 is false: stores 0, checked as an unlisted slot
    sw      $t1, 56($s7)
    slti    $t1, $t2, -4               # -5 < -4
    sw      $t1, 60($s7)               # expect 15 0x00000001
    sltiu   $t1, $zero, -1             # sign-extended to 0xFFFFFFFF, then compared unsigned
    sw      $t1, 64($s7)               # expect 16 0x00000001

    li      $t4, 0x0F0F0F0F
    li      $t5, 0x00FF00FF
    and     $t1, $t4, $t5
    sw      $t1, 68($s7)               # expect 17 0x000F000F
    or      $t1, $t4, $t5
    sw      $t1, 72($s7)               # expect 18 0x0FFF0FFF
    xor     $t1, $t4, $t5
    sw      $t1, 76($s7)               # expect 19 0x0FF00FF0
    nor     $t1, $t4, $t5
    sw      $t1, 80($s7)               # expect 20 0xF000F000
    andi    $t1, $t2, 0xFFFF           # logical immediates are zero-extended
    sw      $t1, 84($s7)               # expect 21 0x0000FFFB
    ori     $t1, $zero, 0x8000
    sw      $t1, 88($s7)               # expect 22 0x00008000
    xori    $t1, $t2, 0xFFFF
    sw      $t1, 92($s7)               # expect 23 0xFFFF0004
    lui     $t1, 0x8001
    sw      $t1, 96($s7)               # expect 24 0x80010000

    jr      $ra
    nop
