# CPU test (#84): branches and jumps, taken and not, with their delay slots and links. Each
# case counts in $t0: +1 from the delay slot (always runs), +0x10 from the instruction after
# it (runs only when the branch isn't taken).

    .set noreorder
    .set noat
    .text
    .globl main
main:
    move    $s6, $ra
    la      $s7, __results
    li      $t1, 1
    li      $t2, -1

    li      $t0, 0
    beq     $zero, $zero, 1f           # taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 0($s7)                # expect 0 0x00000001
    li      $t0, 0
    beq     $t1, $zero, 1f             # not taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 4($s7)                # expect 1 0x00000011
    li      $t0, 0
    bne     $t1, $zero, 1f             # taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 8($s7)                # expect 2 0x00000001
    li      $t0, 0
    blez    $zero, 1f                  # 0 <= 0: taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 12($s7)               # expect 3 0x00000001
    li      $t0, 0
    blez    $t1, 1f                    # 1 <= 0: not taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 16($s7)               # expect 4 0x00000011
    li      $t0, 0
    bgtz    $zero, 1f                  # 0 > 0: not taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 20($s7)               # expect 5 0x00000011
    li      $t0, 0
    bgtz    $t1, 1f                    # taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 24($s7)               # expect 6 0x00000001
    li      $t0, 0
    bltz    $t2, 1f                    # -1 < 0: taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 28($s7)               # expect 7 0x00000001
    li      $t0, 0
    bltz    $zero, 1f                  # not taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 32($s7)               # expect 8 0x00000011
    li      $t0, 0
    bgez    $zero, 1f                  # 0 >= 0: taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 36($s7)               # expect 9 0x00000001
    li      $t0, 0
    bgez    $t2, 1f                    # not taken
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 40($s7)               # expect 10 0x00000011

    # The links: $ra (or jalr's rd) is the address after the delay slot, taken or not.
    li      $ra, 0
    bltzal  $zero, 1f                  # not taken, still links
    nop
2:  la      $t3, 2b
    xor     $t3, $t3, $ra
    sltiu   $t3, $t3, 1                # 1 if $ra == 2b
    sw      $t3, 44($s7)               # expect 11 0x00000001
1:  li      $ra, 0
    bgezal  $zero, 3f                  # taken, links
    nop
2:  addiu   $t0, $zero, 0x10           # skipped
3:  la      $t3, 2b
    xor     $t3, $t3, $ra
    sltiu   $t3, $t3, 1
    sw      $t3, 48($s7)               # expect 12 0x00000001
    sw      $t0, 52($s7)               # expect 13 0x00000011 (from case 10)

    li      $v0, 0
    jal     add5                       # adds 5 to $v0 and returns
    addiu   $v0, $v0, 1                # delay slot
    sw      $v0, 56($s7)               # expect 14 0x00000006
    la      $t4, add5
    li      $v0, 0
    jalr    $t5, $t4                   # links in $t5; add5 returns through $ra, so set it
    move    $ra, $t5                   # delay slot: $t5 already holds the link
    sw      $v0, 60($s7)               # expect 15 0x00000005

    li      $t0, 0
    j       1f
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 64($s7)               # expect 16 0x00000001
    la      $t4, 1f
    li      $t0, 0
    jr      $t4
    addiu   $t0, $t0, 1
    addiu   $t0, $t0, 0x10
1:  sw      $t0, 68($s7)               # expect 17 0x00000001

    # A backward loop: 5 + 4 + 3 + 2 + 1, the decrement in the delay slot.
    li      $t6, 5
    li      $t7, 0
1:  addu    $t7, $t7, $t6
    bne     $t6, $t1, 1b
    addiu   $t6, $t6, -1
    sw      $t7, 72($s7)               # expect 18 0x0000000F

    move    $ra, $s6
    jr      $ra
    nop

add5:
    jr      $ra
    addiu   $v0, $v0, 5
