// Test helpers for fiber_test: callee-saved registers across fiber_switch, which C++ can't
// control directly.

    .text

// void test_switch_keep(phal_fiber* to, void (*sw)(phal_fiber*), uint64_t out[6])
// Loads known values into rbx, rbp, r12-r15, calls sw(to), and stores what those registers
// hold afterwards in out (rbx, rbp, r12, r13, r14, r15). Restores the caller's registers.
    .globl test_switch_keep
    .type test_switch_keep, @function
    .p2align 4
test_switch_keep:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    pushq %rdx               // out; also aligns rsp to 16 for the call
    movabsq $0x1111111111111111, %rbx
    movabsq $0x2222222222222222, %rbp
    movabsq $0x3333333333333333, %r12
    movabsq $0x4444444444444444, %r13
    movabsq $0x5555555555555555, %r14
    movabsq $0x6666666666666666, %r15
    call *%rsi               // rdi is still `to`
    popq %rcx
    movq %rbx, 0(%rcx)
    movq %rbp, 8(%rcx)
    movq %r12, 16(%rcx)
    movq %r13, 24(%rcx)
    movq %r14, 32(%rcx)
    movq %r15, 40(%rcx)
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .size test_switch_keep, . - test_switch_keep

// void test_switch_clobber(phal_fiber* to, void (*sw)(phal_fiber*))
// Overwrites rbx, rbp, r12-r15, then calls sw(to). Restores the caller's registers.
    .globl test_switch_clobber
    .type test_switch_clobber, @function
    .p2align 4
test_switch_clobber:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $8, %rsp
    movabsq $-0x2152411021524111, %rbx
    movq %rbx, %rbp
    movq %rbx, %r12
    movq %rbx, %r13
    movq %rbx, %r14
    movq %rbx, %r15
    call *%rsi
    addq $8, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .size test_switch_clobber, . - test_switch_clobber

    .section .note.GNU-stack, "", @progbits
