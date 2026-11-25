# 0010: PS1 first, all console code our own

- Status: Accepted
- Date: 2026-11-25

## Context
The plan made original Xbox the first console, on top of xboxrecomp (MIT, with LGPL
files), with Xbox 360 on XenonRecomp and XenosRecomp, and a PS1 decoder from rabbitizer.
The owner wants every line of console code to be ours, and a first console whose CPU and
hardware are simple enough to get fully right before the harder ones.

## Decision
- **PS1 is the first console.** The first game is Ridge Racer (NTSC-U), which the owner
  owns: one data track whose boot EXE (about 430 KB) fits in the 2 MB of RAM, and its
  music is CD audio.
- **All console code is ours:** recompilers, decoders, runtimes and BIOS or kernel
  replacements, written from hardware documentation (psx-spx, ps2tek, xboxdevwiki,
  PS3 Developer Wiki, the CPU makers' manuals). No third-party recompilers, decoders or
  emulator code, whatever their license. This drops xboxrecomp, XenonRecomp, XenosRecomp
  and rabbitizer from the plan.
- **Games still ship as pre-built game packs** (ADR 0005): recompiled ahead of time,
  native ARM64, no game data.
- **The other consoles stay, later:** PS2, PS3, Xbox 360 and original Xbox, each our own
  code. Their order is decided once PS1 ships. Windows games are a long-term idea, not
  planned.
- Third-party code is still allowed outside console code under ADR 0001 (SDL3 in the host
  layer, build tools, test frameworks), each with its own ADR.

## License (for any new dependency)
None added. Three planned dependencies are removed: xboxrecomp, XenonRecomp/XenosRecomp
and rabbitizer (all MIT; xboxrecomp also LGPL-2.1 in `src/apu/` and
`src/nv2a/nv2a_regs.h`). Because xboxrecomp is never added, its LGPL files can't enter
the tree.

## Consequences
- More work per console: we write every decoder and every runtime. PS1 grows from 3–5 to
  4–6 months; Xbox 360 and original Xbox grow the most, since their recompilers were
  going to be reused.
- One design across consoles: the PS1 recompiler's analysis and C output are written to
  be reused by the later ones.
- No upstream to follow or wait for, and no third-party license to watch in console code.
- The first playable game is a PS1 game, so testers see Ridge Racer, not Burnout 3. Burnout
  3 and Halo leave the first-games list until original Xbox is planned again.
