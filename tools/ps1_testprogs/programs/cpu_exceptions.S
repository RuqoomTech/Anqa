# CPU test (#84): exceptions through a handler at 80000080h (SR.BEV clear, as ps1_cpu_test
# starts the program). For each exception the handler stores three words: Cause's CE and code
# bits, 1 if EPC is the faulting instruction, and BadVaddr; then it returns past the
# instruction. Codes from psx-spx (COP0 Cause bits 2-6, so the code shifted left
# by 2). Reserved instructions and delay-slot cases can't pass lint.py; ps1_cpu_test has them.

    .set noreorder
    .set noat
    .text
    .globl main
main:
    move    $s6, $ra
    la      $s7, __results
    move    $s1, $s7                   # the handler's next slot
    la      $t0, vector                # copy "j handler; nop" to the RAM vector
    lw      $t1, 0($t0)
    lw      $t2, 4($t0)
    li      $t3, 0x80000080
    sw      $t1, 0($t3)
    sw      $t2, 4($t3)

    la      $s3, 1f
1:  syscall
    # expect 0 0x00000020   Syscall (08h); BadVaddr (slot 2) still 0
    # expect 1 0x00000001
    la      $s3, 1f
1:  break
    # expect 3 0x00000024   Breakpoint (09h)
    # expect 4 0x00000001

    li      $t5, 0x55
    li      $t6, 0x7FFFFFFF
    la      $s3, 1f
1:  add     $t5, $t6, $t6
    sw      $t5, 128($s7)
    # expect 6 0x00000030   Overflow (0Ch)
    # expect 7 0x00000001
    # expect 32 0x00000055  and $t5 kept its value

    li      $t4, 0x80100001
    la      $s3, 1f
1:  lw      $t0, 0($t4)
    # expect 9 0x00000010   AdEL (04h): a misaligned load
    # expect 10 0x00000001
    # expect 11 0x80100001
    li      $t4, 0x80100002
    la      $s3, 1f
1:  sw      $t0, 0($t4)
    # expect 12 0x00000014  AdES (05h): a misaligned store
    # expect 13 0x00000001
    # expect 14 0x80100002

    li      $t4, 0xBF900000
    la      $s3, 1f
1:  lw      $t0, 0($t4)
    # expect 15 0x0000001C  DBE (07h): no memory there
    # expect 16 0x00000001
    # expect 17 0x80100002  BadVaddr is set by address errors only
    la      $s3, 1f
1:  mtc2    $t6, $0
    # expect 18 0x2000002C  CpU (0Bh) with CE 2: SR.CU2 is clear
    # expect 19 0x00000001
    # expect 20 0x80100002

    # With SR.CU2 set, a GTE data register keeps what's written to it.
    mfc0    $t0, $12
    lui     $t1, 0x4000
    or      $t0, $t0, $t1
    mtc0    $t0, $12
    li      $t2, 0x1234
    mtc2    $t2, $0
    nop
    mfc2    $t3, $0
    nop
    sw      $t3, 132($s7)
    # expect 33 0x00001234
    subu    $t0, $s1, $s7
    sw      $t0, 136($s7)
    # expect 34 0x00000054  7 exceptions, 3 words each

    move    $ra, $s6
    jr      $ra
    nop

vector:
    j       handler
    nop

handler:
    mfc0    $k0, $13                   # Cause
    lui     $k1, 0x3000
    ori     $k1, $k1, 0x7C             # CE and the code
    and     $k0, $k0, $k1
    sw      $k0, 0($s1)
    mfc0    $k0, $14                   # EPC
    nop
    xor     $k1, $k0, $s3
    sltiu   $k1, $k1, 1
    sw      $k1, 4($s1)
    mfc0    $k1, $8                    # BadVaddr
    addiu   $k0, $k0, 4                # return past the faulting instruction
    sw      $k1, 8($s1)
    jr      $k0
    addiu   $s1, $s1, 12
    # No rfe: clang's assembler doesn't know it, and with SR's mode bits all 0 (kernel,
    # interrupts off) the exception's push changed nothing. ps1_cpu_test checks rfe.
