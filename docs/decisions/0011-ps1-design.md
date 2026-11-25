# 0011: PS1 design

- Status: Accepted
- Date: 2026-11-25

## Context
ADR 0010 puts PS1 first, with all of its code ours. This records the owner's choices
(2026-11-25) on how PS1 games run, how the BIOS is handled and how we test, before any
PS1 code lands.

## Decision

**Game packs plus an interpreter fallback.**
- `recompilers/ps1` (C++20, runs on a PC or in private CI) reads the user's CUE/BIN dump
  (a CUE with one or more BIN files), the ISO9660 file system, `SYSTEM.CNF` and the
  PS-X EXE, plus any overlays the game's manifest lists. Our own MIPS R3000A decoder,
  including COP0 and GTE (COP2) instructions, is written from psx-spx and the MIPS R3000
  documentation.
- Analysis finds functions from the entry point and call targets, jump tables, branch and
  load delay slots, and BIOS calls (`A0h`, `B0h`, `C0h` with the function number in
  `t1`). Output is C functions over a guest-state struct, built by NDK clang into the
  game pack's module.
- `runtimes/ps1` is an `rt_plugin` with our own MIPS interpreter. A jump to an address the
  pack has no function for runs in the interpreter and is logged, so the next pack build
  can add it. Self-modifying code and code built at runtime take the same path.
- The interpreter is written first: Ridge Racer boots in the interpreter before the
  recompiler exists. That checks each piece of hardware on its own, and the interpreter is
  the reference the recompiler's output is compared against.

**BIOS: the user's dump first, ours later.**
- At first the user imports their own BIOS dump. It runs in the interpreter on the phone,
  never through the recompiler: Sony's code never enters a game pack, and PS1 is slow
  enough that interpreting it is cheap.
- Our own BIOS replacement, from psx-spx, comes after Ridge Racer is playable and then
  makes the user's BIOS optional.

**Hardware:** memory map with mirrors, interrupts, timers, DMA, GPU, GTE, SPU with CD
audio and XA, CD-ROM controller, pads and memory cards. MDEC video comes when a game needs
it. Ridge Racer needs CD audio early (its music is 13 audio tracks).

**Graphics: accurate first.** The GPU draws into a 1024x512 VRAM image on Vulkan and shows
the original resolution. Higher resolution, widescreen and texture filtering come after
games are correct.

**Tests: our own, no outside reference.**
- Small PS1 test programs we write ourselves (C and assembly), built with the system
  clang for `mipsel` and linked with lld using our own startup code and linker script.
  No console SDK is ever used.
- CPU: each test runs on the interpreter and on the recompiled code, and both must match
  the values worked out from the documentation.
- GPU: golden frame hashes of our test programs, checked by eye the first time.
- Games are checked by eye on the phone.

## License (for any new dependency)
- [LLD](https://lld.llvm.org/), the LLVM linker: Apache-2.0 WITH LLVM-exception. Build-only
  (links PS1 test programs on a developer machine and in CI); nothing of it ships. Clang is
  already ours under ADR 0006.
- llvm-objcopy and llvm-objdump, from the same LLVM release as the system clang:
  Apache-2.0 WITH LLVM-exception. Build-only: objcopy turns a linked test program into a
  PS-X EXE, objdump feeds the check that the code is valid for the R3000A.

## Consequences
- The interpreter is on the critical path, but it's needed three times over: fallback,
  reference and BIOS runner.
- Without an outside reference, a misreading of the documentation can be shared by the
  interpreter, the recompiler and the tests; only games will show it. psx-spx is the
  authority when they disagree.
- Packs never need regenerating for a BIOS change, and a missing function degrades speed,
  not correctness.
