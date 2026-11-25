# The smallest test program (#80): stores 0x12345678 in `result`, then returns to crt0,
# which loops. The interpreter tests (#84) check `result` through the ELF's symbols.

    .set noreorder
    .text
    .globl main
main:
    lui     $t0, %hi(result)
    lui     $t1, 0x1234
    ori     $t1, $t1, 0x5678
    jr      $ra
    sw      $t1, %lo(result)($t0)   # delay slot

    .bss
    .globl result
    .p2align 2
result:
    .space 4
