# Startup code for our own PS1 test programs (#80, ADR 0011). Written from psx-spx (PS-X EXE
# header, memory map). The linker script (ps1.ld) places .header 0x800 bytes below the load
# address, so `llvm-objcopy -O binary` gives a PS-X EXE.

    .set noreorder

# PS-X EXE header (psx-spx, PS-X EXE file format). Fields this file leaves at zero: gp (unused:
# programs are built with -G0), data, bss and stack (crt0 clears bss and sets sp itself), the
# region text (left empty).
    .section .header, "a"
    .ascii "PS-X EXE"
    .space 8
    .word _start            # 0x10 initial pc
    .word 0                 # 0x14 initial gp
    .word __text_start      # 0x18 load address
    .word __text_size       # 0x1c bytes after the header, a multiple of 0x800
    .space 0x800 - 0x20

    .section .text.start, "ax"
    .globl _start
_start:
    la      $sp, __stack_top
    la      $t0, __bss_start
    la      $t1, __bss_end
1:  beq     $t0, $t1, 2f
    nop
    sw      $zero, 0($t0)
    b       1b
    addiu   $t0, $t0, 4     # delay slot
2:  jal     main
    nop
3:  b       3b              # main returned: stop here
    nop
