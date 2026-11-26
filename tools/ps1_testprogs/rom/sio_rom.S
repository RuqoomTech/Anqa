# A boot ROM for the memory card test (#88): our own code standing in for the BIOS at
# BFC00000h (never a dump). Through SIO0's ports, polling, it reads slot 1's sector 100,
# adds 1 to each byte and writes it back, then waits. run_plugin.cmake runs it twice on one
# saves root: the card file must hold 02h there, so the first run's write came back from the
# file. From psx-spx "Controllers and Memory Cards". BAUD 11h makes a byte 128 cycles, so it
# all ends inside anqa_run's first frame (half a PS1 frame).

    .set noreorder
    .set noat
    .section .text.start, "ax"
    .globl _start
_start:
    li      $s0, 0x1F801000            # the I/O ports
    li      $s1, 0x80001000            # the sector, in RAM
    li      $t0, 0x11
    sh      $t0, 0x4E($s0)             # BAUD
    li      $t0, 0x0D
    sh      $t0, 0x48($s0)             # MODE: factor 1, 8 bits
    li      $t0, 0x03
    sh      $t0, 0x4A($s0)             # CTRL: TXEN, /JOY1 low

    # Read: 81h 52h, 5Ah 5Dh, sector 0064h, 5Ch 5Dh, the sector again, 128 bytes, checksum, 47h.
    li      $a0, 0x81
    jal     xfer
    li      $a1, 1
    li      $a0, 0x52
    jal     xfer
    li      $a1, 1
    move    $a0, $zero
    jal     xfer
    li      $a1, 1
    jal     xfer
    li      $a1, 1
    jal     xfer                       # sector MSB 0
    li      $a1, 1
    li      $a0, 100
    jal     xfer                       # sector LSB
    li      $a1, 1
    move    $a0, $zero
    li      $s2, 4
1:  jal     xfer                       # 5Ch 5Dh 00h 64h
    li      $a1, 1
    addiu   $s2, $s2, -1
    bnez    $s2, 1b
    nop
    move    $s3, $s1
    li      $s2, 128
2:  jal     xfer
    li      $a1, 1
    sb      $v0, 0($s3)
    addiu   $s2, $s2, -1
    bnez    $s2, 2b
    addiu   $s3, $s3, 1
    jal     xfer                       # the checksum
    li      $a1, 1
    jal     xfer                       # 47h: no /ACK after it
    move    $a1, $zero
    sh      $zero, 0x4A($s0)           # /CS high
    li      $t0, 0x03
    sh      $t0, 0x4A($s0)             # and low again

    # Write: 81h 57h, 00h 00h, sector 0064h, 128 bytes, checksum, 00h 00h 00h.
    li      $a0, 0x81
    jal     xfer
    li      $a1, 1
    li      $a0, 0x57
    jal     xfer
    li      $a1, 1
    move    $a0, $zero
    jal     xfer
    li      $a1, 1
    jal     xfer
    li      $a1, 1
    jal     xfer                       # sector MSB 0
    li      $a1, 1
    li      $a0, 100
    jal     xfer                       # sector LSB
    li      $a1, 1
    li      $s4, 100                   # the checksum: MSB xor LSB xor each byte
    move    $s3, $s1
    li      $s2, 128
3:  lbu     $a0, 0($s3)
    nop
    addiu   $a0, $a0, 1
    andi    $a0, $a0, 0xFF
    xor     $s4, $s4, $a0
    jal     xfer
    li      $a1, 1
    addiu   $s2, $s2, -1
    bnez    $s2, 3b
    addiu   $s3, $s3, 1
    move    $a0, $s4
    jal     xfer                       # the checksum
    li      $a1, 1
    move    $a0, $zero
    jal     xfer                       # 5Ch
    li      $a1, 1
    jal     xfer                       # 5Dh
    li      $a1, 1
    jal     xfer                       # 47h
    move    $a1, $zero
    sh      $zero, 0x4A($s0)           # /CS high

4:  b       4b
    nop

# Sends $a0 and returns the byte received in $v0; with $a1 set, first waits for /ACK.
xfer:
    sb      $a0, 0x40($s0)
1:  lhu     $t0, 0x44($s0)
    nop
    andi    $t0, $t0, 0x02             # RX not empty
    beqz    $t0, 1b
    nop
    lbu     $v0, 0x40($s0)
    beqz    $a1, 3f
    nop
2:  lhu     $t0, 0x44($s0)
    nop
    andi    $t0, $t0, 0x80             # /ACK low
    beqz    $t0, 2b
    nop
3:  jr      $ra
    nop
