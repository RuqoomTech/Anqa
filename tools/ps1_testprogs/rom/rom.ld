/* The plugin test's boot ROM (#86): code at the BIOS ROM's address, BFC00000h, where the CPU
   starts (psx-spx). A binary dump of the ELF is the 512 KiB ROM image the plugin loads as
   its BIOS. lint.py checks it like the test programs; it names only .text, as ps1.ld does. */
ENTRY(_start)

SECTIONS
{
    . = 0xBFC00000;
    /* Filled with 0 (nop) to 512 KiB. lld makes a small .got for MIPS: kept inside. */
    .text : { KEEP(*(.text.start)) *(.text .text.*) *(.got) . = 0xBFC80000; } =0
    /DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) }
}
