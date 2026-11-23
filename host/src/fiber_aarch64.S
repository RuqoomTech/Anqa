// Fiber context switch for AArch64 (AAPCS64), Linux and Android. Written from the AAPCS64
// and the Arm Architecture Reference Manual. Saves what the AAPCS64 says a call must
// preserve: x19-x28, x29 (frame pointer), x30 (link register), sp, d8-d15 and FPCR.
// Never reads or writes x18, the platform register on Android (ADR 0004): every fiber keeps
// the thread's x18. A shadow call stack would live in x18, so code built with one would
// need a shadow stack per fiber; nothing we build uses it.

    .text

// void anqa_fiber_swap(void** save_sp, void* load_sp)
// Frame, from sp up (176 bytes, keeps sp 16-byte aligned):
//   0: x19 x20  16: x21 x22  32: x23 x24  48: x25 x26  64: x27 x28  80: x29 x30
//   96: d8 d9  112: d10 d11  128: d12 d13  144: d14 d15  160: FPCR  168: unused
// A new fiber's stack holds the same frame, made by fiber_create (fiber.cpp), with x30
// pointing at anqa_fiber_entry.
    .globl anqa_fiber_swap
    .type anqa_fiber_swap, %function
    .p2align 4
anqa_fiber_swap:
    .cfi_startproc
    sub sp, sp, #176
    .cfi_adjust_cfa_offset 176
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
    mrs x9, fpcr
    str x9, [sp, #160]
    mov x9, sp
    str x9, [x0]
    mov sp, x1               // now on the other fiber's stack, same frame layout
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
    ldr x9, [sp, #160]
    msr fpcr, x9
    add sp, sp, #176
    .cfi_adjust_cfa_offset -176
    ret
    .cfi_endproc
    .size anqa_fiber_swap, . - anqa_fiber_swap

// A new fiber's first return lands here with x19 = fn, x20 = user, x29 = 0 and sp 16-byte
// aligned. It finishes the switch, calls fn(user), and aborts if fn returns.
    .globl anqa_fiber_entry
    .type anqa_fiber_entry, %function
    .p2align 4
anqa_fiber_entry:
    .cfi_startproc
    .cfi_undefined x30       // nothing to unwind into: backtraces stop here
    bl anqa_fiber_after_switch
    mov x0, x20
    blr x19
    bl anqa_fiber_returned
    brk #0
    .cfi_endproc
    .size anqa_fiber_entry, . - anqa_fiber_entry

    .section .note.GNU-stack, "", %progbits
