# Timer test (#85): timer 2 through its registers at 1F801120h (count), 1F801124h (mode) and
# 1F801128h (target), from psx-spx "Timers". The system clock ticks once a cycle, and here one
# instruction is one cycle (the interpreter's shortcut), so counts are instructions after the
# mode write, which resets the counter. Modes that hang on the video beam are in
# ps1_system_test.

    .set noreorder
    .set noat
    .text
    .globl main
main:
    la      $s7, __results
    li      $s0, 0x1F801000            # the I/O ports

    # Free run on the system clock.
    sh      $zero, 0x124($s0)          # mode 0: the counter is 0
    lhu     $t0, 0x120($s0)            # 1 instruction later
    nop
    nop
    nop
    lhu     $t1, 0x120($s0)            # 5 instructions later
    nop
    sw      $t0, 0($s7)
    # expect 0 0x00000001
    sw      $t1, 4($s7)
    # expect 1 0x00000005

    # Reset after the target 5: 0, 1, ..., 5, 0, 1, ...
    li      $t2, 5
    sh      $t2, 0x128($s0)
    li      $t2, 0x008
    sh      $t2, 0x124($s0)
    lhu     $t0, 0x120($s0)            # 1
    nop
    nop
    nop
    lhu     $t1, 0x120($s0)            # 5, the target
    lhu     $t3, 0x124($s0)            # 0 now: bit 11 (the target reached) and bit 10 (the write)
    lhu     $t4, 0x124($s0)            # 1: bit 11 cleared by the read before
    lhu     $t6, 0x120($s0)            # 2
    nop
    sw      $t0, 8($s7)
    # expect 2 0x00000001
    sw      $t1, 12($s7)
    # expect 3 0x00000005
    sw      $t3, 16($s7)
    # expect 4 0x00000C08
    sw      $t4, 20($s7)
    # expect 5 0x00000408
    sw      $t6, 44($s7)
    # expect 11 0x00000002

    # Up to FFFFh: written to FFFEh, it reaches FFFFh (bit 12) and wraps to 0.
    li      $t2, 0x1000
    sh      $t2, 0x128($s0)            # target 1000h, out of the way
    sh      $zero, 0x124($s0)
    lhu     $t5, 0x124($s0)            # clears bit 11 from the laps since the last read
    li      $t2, 0xFFFE
    sh      $t2, 0x120($s0)
    lhu     $t0, 0x120($s0)            # FFFFh
    lhu     $t1, 0x124($s0)            # bit 12; the counter is 0 now
    lhu     $t3, 0x120($s0)            # 1
    nop
    sw      $t0, 24($s7)
    # expect 6 0x0000FFFF
    sw      $t1, 28($s7)
    # expect 7 0x00001400
    sw      $t3, 32($s7)
    # expect 8 0x00000001

    # The system clock / 8: 64 instructions are 8 ticks, wherever the 8 cycles start.
    li      $t2, 0x200
    sh      $t2, 0x124($s0)
    lhu     $t0, 0x120($s0)
    li      $t1, 20                    # 1 + 20 * 3 + 2 instructions to the next read
1:  addiu   $t1, $t1, -1
    bnez    $t1, 1b
    nop
    nop
    nop
    lhu     $t3, 0x120($s0)
    nop
    subu    $t3, $t3, $t0
    sw      $t3, 36($s7)
    # expect 9 0x00000008

    # Sync mode 0 stops timer 2.
    li      $t2, 0x001
    sh      $t2, 0x124($s0)
    nop
    nop
    lhu     $t0, 0x120($s0)
    nop
    sw      $t0, 40($s7)
    # expect 10 0x00000000

    jr      $ra
    nop
