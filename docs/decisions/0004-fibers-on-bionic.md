# 0004: Fibers on Android

- Status: Proposed
- Date: 2026-11-18

## Context
Recompiled games need cooperative fibers (guest threads, coroutines). Android's libc
(bionic) has no getcontext/swapcontext.

## Decision
- Implement our own AArch64 context switch in assembly (save x19-x30, sp, d8-d15),
  plus an x86-64 version for the Linux host build.
- Fiber stacks are allocated with guard pages.
- Real threads are also offered by the host from day one (Xbox 360 and PS3 need them).

## Consequences
Small, testable assembly we own. Unit tests cover switch correctness and FP register
preservation.
