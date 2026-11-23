// Test helpers for fiber_test on AArch64: callee-saved registers and x18 across fiber_switch,
// which C++ can't control directly.

    .text

// Saves the caller's x19-x30 and d8-d15 in a 176-byte frame; slot 160 is free for the helper.
.macro save_callee
    sub sp, sp, #176
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
.endm

.macro restore_callee
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #176
.endm

// void test_switch_keep(phal_fiber* to, void (*sw)(phal_fiber*), uint64_t out[19])
// Loads test_keep_values into x19-x29 and d8-d15, calls sw(to), and stores what those
// registers hold afterwards in out, in the same order. Restores the caller's registers.
    .globl test_switch_keep
    .type test_switch_keep, %function
    .p2align 4
test_switch_keep:
    save_callee
    str x2, [sp, #160]       // out
    adrp x9, test_keep_values
    add x9, x9, :lo12:test_keep_values
    ldp x19, x20, [x9, #0]
    ldp x21, x22, [x9, #16]
    ldp x23, x24, [x9, #32]
    ldp x25, x26, [x9, #48]
    ldp x27, x28, [x9, #64]
    ldr x29, [x9, #80]
    ldp d8, d9, [x9, #88]
    ldp d10, d11, [x9, #104]
    ldp d12, d13, [x9, #120]
    ldp d14, d15, [x9, #136]
    blr x1                   // x0 is still `to`
    ldr x9, [sp, #160]
    stp x19, x20, [x9, #0]
    stp x21, x22, [x9, #16]
    stp x23, x24, [x9, #32]
    stp x25, x26, [x9, #48]
    stp x27, x28, [x9, #64]
    str x29, [x9, #80]
    stp d8, d9, [x9, #88]
    stp d10, d11, [x9, #104]
    stp d12, d13, [x9, #120]
    stp d14, d15, [x9, #136]
    restore_callee
    ret
    .size test_switch_keep, . - test_switch_keep

// void test_switch_clobber(phal_fiber* to, void (*sw)(phal_fiber*))
// Overwrites x19-x29 and d8-d15, then calls sw(to). Restores the caller's registers.
    .globl test_switch_clobber
    .type test_switch_clobber, %function
    .p2align 4
test_switch_clobber:
    save_callee
    movz x19, #0xbeef
    movk x19, #0xdead, lsl #16
    movk x19, #0xbeef, lsl #32
    movk x19, #0xdead, lsl #48
    mov x20, x19
    mov x21, x19
    mov x22, x19
    mov x23, x19
    mov x24, x19
    mov x25, x19
    mov x26, x19
    mov x27, x19
    mov x28, x19
    mov x29, x19
    fmov d8, x19
    fmov d9, x19
    fmov d10, x19
    fmov d11, x19
    fmov d12, x19
    fmov d13, x19
    fmov d14, x19
    fmov d15, x19
    blr x1
    restore_callee
    ret
    .size test_switch_clobber, . - test_switch_clobber

// uint64_t test_read_x18(void)
    .globl test_read_x18
    .type test_read_x18, %function
    .p2align 4
test_read_x18:
    mov x0, x18
    ret
    .size test_read_x18, . - test_read_x18

// uint64_t test_switch_x18(phal_fiber* to, void (*sw)(phal_fiber*), uint64_t value)
// Sets x18 to value, calls sw(to), and returns what x18 holds afterwards. Restores x18.
    .globl test_switch_x18
    .type test_switch_x18, %function
    .p2align 4
test_switch_x18:
    stp x29, x30, [sp, #-32]!
    str x18, [sp, #16]
    mov x18, x2
    blr x1
    mov x0, x18
    ldr x18, [sp, #16]
    ldp x29, x30, [sp], #32
    ret
    .size test_switch_x18, . - test_switch_x18

// What test_switch_keep loads: x19-x29, then d8-d15 (as raw bits).
    .section .rodata
    .p2align 3
    .globl test_keep_values
test_keep_values:
    .quad 0x1919191919191919, 0x2020202020202020, 0x2121212121212121, 0x2222222222222222
    .quad 0x2323232323232323, 0x2424242424242424, 0x2525252525252525, 0x2626262626262626
    .quad 0x2727272727272727, 0x2828282828282828, 0x2929292929292929
    .quad 0xd8d8d8d8d8d8d8d8, 0xd9d9d9d9d9d9d9d9, 0x1010101010101010, 0x1111111111111111
    .quad 0x1212121212121212, 0x1313131313131313, 0x1414141414141414, 0x1515151515151515
    .size test_keep_values, . - test_keep_values

    .section .note.GNU-stack, "", %progbits
