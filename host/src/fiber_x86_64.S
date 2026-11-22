// Fiber context switch for x86-64 Linux (System V AMD64 psABI). Written from the psABI and
// the Intel SDM. Saves what the psABI says a call must preserve: rbx, rbp, r12-r15, rsp, the
// MXCSR control bits and the x87 control word.

    .text

// void anqa_fiber_swap(void** save_sp, void* load_sp)
// Pushes the callee-saved state, stores rsp in *save_sp, loads load_sp and pops the state
// saved there. A new fiber's stack holds the same frame, made by fiber_create (fiber.cpp),
// returning into anqa_fiber_entry.
    .globl anqa_fiber_swap
    .type anqa_fiber_swap, @function
    .p2align 4
anqa_fiber_swap:
    .cfi_startproc
    pushq %rbp
    .cfi_adjust_cfa_offset 8
    pushq %rbx
    .cfi_adjust_cfa_offset 8
    pushq %r12
    .cfi_adjust_cfa_offset 8
    pushq %r13
    .cfi_adjust_cfa_offset 8
    pushq %r14
    .cfi_adjust_cfa_offset 8
    pushq %r15
    .cfi_adjust_cfa_offset 8
    subq $8, %rsp
    .cfi_adjust_cfa_offset 8
    stmxcsr (%rsp)
    fnstcw 4(%rsp)
    movq %rsp, (%rdi)
    movq %rsi, %rsp          // now on the other fiber's stack, same frame layout
    ldmxcsr (%rsp)
    fldcw 4(%rsp)
    addq $8, %rsp
    .cfi_adjust_cfa_offset -8
    popq %r15
    .cfi_adjust_cfa_offset -8
    popq %r14
    .cfi_adjust_cfa_offset -8
    popq %r13
    .cfi_adjust_cfa_offset -8
    popq %r12
    .cfi_adjust_cfa_offset -8
    popq %rbx
    .cfi_adjust_cfa_offset -8
    popq %rbp
    .cfi_adjust_cfa_offset -8
    ret
    .cfi_endproc
    .size anqa_fiber_swap, . - anqa_fiber_swap

// A new fiber's first return lands here with r12 = fn, r13 = user, rbp = 0 and rsp 16-byte
// aligned. It finishes the switch, calls fn(user), and aborts if fn returns.
    .globl anqa_fiber_entry
    .type anqa_fiber_entry, @function
    .p2align 4
anqa_fiber_entry:
    .cfi_startproc
    .cfi_undefined %rip      // nothing to unwind into: backtraces stop here
    call anqa_fiber_after_switch@PLT
    movq %r13, %rdi
    call *%r12
    call anqa_fiber_returned@PLT
    ud2
    .cfi_endproc
    .size anqa_fiber_entry, . - anqa_fiber_entry

    .section .note.GNU-stack, "", @progbits
