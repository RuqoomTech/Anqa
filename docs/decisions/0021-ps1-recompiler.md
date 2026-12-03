# 0021: PS1 recompiler

- Status: Accepted
- Date: 2026-11-28

## Context
#91 adds the recompiler that ADR 0011 plans: it turns a game's PS-X EXE into C, built into a
module that the runtime runs in place of the interpreter wherever it has code. The
interpreter (#84 on) stays the reference: recompiled code must end every program in the
same state, cycle for cycle. The 2026-11-26 phone run showed why it's needed: Ridge Racer at
about 11 FPS on the debug interpreter. Several choices sit outside the hardware: the
module's ABI, how cycles, load delays, exceptions and I/O stay exact, how changed code is
caught, and what the analysis can find on its own.

## Decision
- **Tools.** `recompilers/ps1/analysis.{h,cpp}` cuts an EXE into functions and blocks;
  `emit_c.{h,cpp}` writes the module's C; `ps1_recomp <program.exe | dump.cue> -o <out.c>
  [--entry hex]...` runs both (a CUE is read in place for its boot EXE). The output is
  built with `clang -O2 -shared -fPIC` against `runtimes/ps1/recomp/helpers.h`.
- **A C ABI between the two** (`runtimes/ps1/recomp/guest.h`, `PS1_MODULE_ABI` 1). The CPU
  state is one struct, `ps1_cpu`, that the interpreter uses as its own state too, so
  switching between them copies nothing. `ps1_guest` adds the slice's deadline, RAM and the
  scratchpad, the code page stamps and `ps1_ops`, the runtime's calls: memory beyond the
  fast path, exceptions, the GTE, verify and indirect calls. A module exports one symbol,
  `anqa_ps1_module`, returning its functions (span and FNV-1a 64 hash of their words) and
  its entry points sorted by address.
- **One C function per guest function.** It starts with a `switch` on `pc` to each of its
  blocks, so any block start can be entered from the runtime. Each block checks the
  slice's deadline before it runs and adds its instruction count to the cycle counter
  (one cycle per instruction, as the interpreter counts); every exit takes back the cycles
  not run, and before each runtime call the counter is set to that instruction's cycle, so
  I/O sees the same time as under the interpreter.
- **Load delays, statically.** A load's value lands after the next instruction unless that
  one writes the same register; `lwl` and `lwr` merge with a value still in flight. At a
  branch the value lands early when the target's first instruction doesn't touch the
  register; otherwise the code exits with the load pending, which the interpreter finishes.
- **Memory.** Aligned accesses to RAM (and its mirrors) and the scratchpad in kernel mode
  are inlined; stores also need the cache not isolated. Everything else goes through
  `ps1_ops`, which runs the interpreter's own access code, its exceptions included. After
  such a call the code returns to the runtime if an interrupt is now due, the CPU stopped,
  or code may have changed.
- **What the interpreter keeps.** COP0 moves, `rfe`, a branch in a delay slot, a delay slot
  past the image's end, user mode and a pending interrupt on entry: the code exits before
  them and the interpreter runs from there. `syscall`, `break`, overflow and the GTE's
  coprocessor-unusable check raise their exceptions from recompiled code. The BIOS ROM and
  the kernel's RAM are never recompiled (ADR 0011: the user's BIOS is interpreted).
- **Calls.** A `jal` to a known function is a C call; when it returns to the expected
  address with nothing pending, the caller goes on in C, otherwise it returns to the
  runtime. `jalr` goes through the runtime's lookup. `jr ra` and a `j` to another
  function's start (a tail call) leave the function; any other `jr` re-enters its `switch`.
- **Changed code is caught.** The bus stamps a generation on every write to a RAM page that
  holds recompiled code, from the CPU or DMA, and so does the inlined store path. A
  function is entered only if its words hash to what was recompiled since its pages last
  changed; a store into the running function's own pages returns to the runtime. Code that
  doesn't match runs in the interpreter, which also covers code built at run time.
- **Dispatch** (`runtimes/ps1/recomp/dispatch.{h,cpp}`, class `Recompiled`): a table maps
  each RAM word to its entry point. Each step either runs recompiled code from the current
  `pc` or, without progress, one interpreted instruction. Lines are logged once each: an
  address with no recompiled code outside the kernel's RAM and every function (16 at most,
  then one line saying so), and a function whose code changed after it matched.
- **Analysis.** Functions start at the entry point, every `jal` and `bal` target and each
  `--entry`. Blocks start at targets, after delay slots and calls, and after the
  instructions the interpreter keeps. Jump tables are found from `jr`'s load, the table's
  `lui`/`addiu` address added to an index, and a `sltiu` bound (without one, entries are
  read to the first word that isn't a code address). Branches that always or never go
  (`beq $x, $x`, `bgez $0`, `bc2f`) have one successor.
- **Game packs** (#92): a game's module is `packs/ps1/<id>/module.c`, committed (the owner,
  2026-11-28: public, as ADR 0018 allows) and built by CMake's `anqa_ps1_pack` into
  `libanqa_pack_<id>.so`, always at `-O2`; the APK packages it, and `--es game <id>` passes it
  to the runtime. `tools/ps1_pack/make.py` makes it: it checks the dump beside the CUE against
  the manifest's `[[dump]]` sizes and SHA-1s, then runs `ps1_recomp` with the manifest's
  `[recomp] entries`, the functions only reached through pointers. Those come from running the
  game: the calls the interpreter ran after boot, and the log's misses, which start only once
  some function has matched (before that it's the BIOS shell, from the same RAM). The pack's
  test, `ps1_pack_<id>`, runs the dump both ways on a PC that has it and is skipped elsewhere.
- **Where it runs.** `use_module` on `System`; the plugin loads one with `--module` (and,
  later, from the game pack, #92); `ps1_shot --module` and `ps1_system_test --recompiled`
  compare it with the interpreter.

## License (for any new dependency)
None: no new dependency. The runtime now links the system's `dl` (part of libc on Android and
glibc).

## Consequences
- Tests: every test program (`tools/ps1_testprogs`) is recompiled and run both ways, and the
  two must end in the same CPU state, exceptions, RAM and scratchpad; so must 32 random
  programs (`ps1_fuzz_exe`: every ALU, load, store, GTE and branch form, I/O reads and
  writes, stores with the cache isolated, exceptions in and out of calls, timer IRQs at any
  instruction, and loads still in flight at branch targets and at returns). Mutants of the
  emitter, the dispatcher, the helpers and the analysis check that these tests catch what
  they should. `recomp_calls` and `recomp_smc` cover jump tables,
  recursion, function pointers and code changed at run time.
- Ridge Racer (USA), recompiled from the owner's dump in place (output kept local): 214
  functions, 2569 blocks. After 3000 frames on Linux (release build) the frame hash is the
  same as the interpreter's, in about half the time (27.5 s against 13.9 s, and 30.9 s against
  15.5 s in a second run), and about 85% of the cycles after boot
  run recompiled. The rest is the BIOS (kernel calls) and code only reached through
  pointers the analysis can't follow; the game pack's manifest can list those with
  `--entry` (#92).
- Ridge Racer's pack (#92) lists 129 such functions: 382 functions, 5170 blocks, the same frame
  hash at 3000 frames, and about 96% of the cycles after boot recompiled (from 85%). Most of
  the rest is slices that end inside a block, which the interpreter finishes.
- Overlays loaded from the disc later aren't recompiled yet: they run in the interpreter
  until a manifest lists them.
- #91 commits no game's generated code: where Ridge Racer's lives is #92's call (ADR 0018
  allows this repo or `games-private/`).
