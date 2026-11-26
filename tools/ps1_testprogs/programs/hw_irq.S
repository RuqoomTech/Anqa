# Interrupt test (#85): I_STAT (1F801070h) and I_MASK (1F801074h) from psx-spx "Interrupts",
# with timer 2 as the source. First by polling with SR's interrupts off: I_STAT AND I_MASK
# drives COP0 Cause bit 10, which isn't a latch. Then one real interrupt through a handler at
# 80000080h, whose target is moved closer after the timer starts: the IRQ still comes on its
# cycle. One instruction is one cycle here (the interpreter's shortcut).

    .set noreorder
    .set noat
    .text
    .globl main
main:
    la      $s7, __results
    li      $s0, 0x1F801000            # the I/O ports
    sw      $zero, 0x74($s0)           # I_MASK: nothing reaches the CPU
    sw      $zero, 0x70($s0)           # I_STAT: acknowledge everything

    # Masked: timer 2's IRQ shows in I_STAT only.
    li      $t2, 10
    sh      $t2, 0x128($s0)            # target 10
    li      $t2, 0x058                 # reset at the target, IRQ there, repeatedly, a pulse
    sh      $t2, 0x124($s0)
1:  lw      $t0, 0x70($s0)
    nop
    andi    $t0, $t0, 0x40
    beqz    $t0, 1b
    nop
    mfc0    $t1, $13                   # Cause
    nop
    andi    $t1, $t1, 0x400
    sw      $t1, 0($s7)
    # expect 0 0x00000000
    li      $t2, 0x40
    sw      $t2, 0x74($s0)             # I_MASK: timer 2. SR.IEc is 0, so it isn't taken
    mfc0    $t1, $13
    nop
    andi    $t1, $t1, 0x400
    sw      $t1, 4($s7)
    # expect 1 0x00000400
    sh      $zero, 0x124($s0)          # timer 2 without IRQs
    li      $t2, 0xFFBF
    sw      $t2, 0x70($s0)             # acknowledge bit 6 (0 clears, 1 leaves a bit alone)
    mfc0    $t1, $13
    lw      $t3, 0x70($s0)
    andi    $t1, $t1, 0x400
    sw      $t1, 8($s7)
    # expect 2 0x00000000
    sw      $t3, 12($s7)
    # expect 3 0x00000000

    # Taken: copy "j handler; nop" to the RAM vector.
    la      $t0, vector
    lw      $t1, 0($t0)
    lw      $t2, 4($t0)
    li      $t3, 0x80000080
    sw      $t1, 0($t3)
    sw      $t2, 4($t3)
    move    $s2, $zero                 # the handler sets it
    li      $t2, 0xFFFF
    sh      $t2, 0x128($s0)            # target FFFFh, far away
    li      $t2, 0x050                 # IRQ at the target, repeatedly, a pulse
    sh      $t2, 0x124($s0)            # the counter is 0 at this instruction
    li      $t0, 0x401
    mtc0    $t0, $12                   # SR: IEc and IM bit 10, the controller's line
    li      $t2, 300
    sh      $t2, 0x128($s0)            # target 300: 300 cycles after the mode write
1:  beqz    $s2, 1b
    nop
    mtc0    $zero, $12
    # The handler read the count 305: the IRQ at 300, then the interrupt (1), j handler and
    # its delay slot (2), lui (1) and lhu itself (1).
    # expect 4 0x00000131
    # expect 5 0x00000400  Cause: bit 10, code 0 (Int)
    jr      $ra
    nop

vector:
    j       handler
    nop

handler:
    lui     $k1, 0x1F80
    lhu     $k0, 0x1120($k1)           # timer 2's count
    mfc0    $k1, $13                   # Cause
    sw      $k0, 16($s7)
    andi    $k1, $k1, 0x47C            # bit 10 and the code
    sw      $k1, 20($s7)
    mfc0    $k0, $14                   # EPC: the interrupted instruction, which hasn't run
    lui     $k1, 0x1F80
    sh      $zero, 0x1124($k1)         # timer 2 without IRQs
    sw      $zero, 0x1070($k1)         # acknowledge I_STAT
    li      $s2, 1
    jr      $k0
    nop
    # No rfe (clang's assembler doesn't know it): SR stays with interrupts off, and main
    # clears it.
