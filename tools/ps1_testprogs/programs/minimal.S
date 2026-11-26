# The smallest test program (#80): stores 0x12345678 in the first result word, then returns
# to crt0, which loops. ps1_cpu_test (#84) runs it and checks the "expect" line.

    .set noreorder
    .text
    .globl main
main:
    lui     $t0, %hi(__results)
    lui     $t1, 0x1234
    ori     $t1, $t1, 0x5678
    jr      $ra
    sw      $t1, %lo(__results)($t0)   # delay slot
    # expect 0 0x12345678
