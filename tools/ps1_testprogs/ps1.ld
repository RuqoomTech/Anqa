/* PS1 test programs (#80): loaded at 0x80010000 in KSEG0 RAM, the usual address for a
   PS-X EXE (psx-spx). The 0x800-byte header sits just below it so a binary dump of the
   ELF is the EXE file. */
ENTRY(_start)

SECTIONS
{
    . = 0x80010000 - 0x800;
    .header : { KEEP(*(.header)) }

    . = 0x80010000;
    __text_start = .;
    /* Gaps filled with 0 (nop): lld's default fill is a trap word the R3000A lacks. */
    .text : { KEEP(*(.text.start)) *(.text .text.*) } =0
    .rodata : { *(.rodata .rodata.*) }
    /* lld always makes a small .got for MIPS; keep it inside the loaded size. */
    .data : { *(.data .data.* .sdata .sdata.*) *(.got) . = ALIGN(0x800); }
    __text_size = . - __text_start;

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    }

    /* Top of the 2 MB of RAM, less a small gap. */
    __stack_top = 0x801FFF00;
    /* Test results (#84): words a program stores here, where ps1_cpu_test reads them after the
       run. Never loaded, so zero until the program writes them. */
    __results = 0x801F0000;
    ASSERT(__bss_end <= 0x801F0000, "program too large for RAM below the stack")

    /DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) }
}
