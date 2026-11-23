# 0004: Fibers on Android

- Status: Accepted
- Date: 2026-11-18

## Context
Recompiled games need cooperative fibers (guest threads, coroutines). Android's libc
(bionic) has no getcontext/swapcontext.

## Decision
- Implement our own AArch64 context switch in assembly (save x19-x30, sp, d8-d15),
  plus an x86-64 version for the Linux host build.
- Never use or clobber x18: it is the platform register on Android (reserved by
  bionic, used by the shadow call stack). Each fiber keeps the thread's x18.
- Fiber stacks are allocated with guard pages.
- Real threads are also offered by the host from day one (Xbox 360 and PS3 need them).

## Consequences
Small, testable assembly we own. Unit tests cover switch correctness and FP register
preservation.

Because fibers share x18, our own code can't use Clang's shadow call stack: phal.h refuses
to compile with `-fsanitize=shadow-call-stack` (#29).
