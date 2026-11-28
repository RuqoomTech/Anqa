# 0001: License policy

- Status: Accepted
- Date: 2026-11-18

## Context
Anqa was closed source when this was decided (public since 2026-11-28, ADR 0018; this
policy stands) and will be monetized with ads and paid ad removal. GPL and LGPL
code would force us to publish source; noncommercial licenses forbid our model.

## Decision
- Allowed: MIT, BSD (2- and 3-clause), zlib, Apache-2.0 (including LLVM exception).
- Forbidden in any shipped or build-linked code: GPL, LGPL, AGPL, PolyForm Noncommercial,
  CC-NC, and anything unlicensed or unclear.
- Clean room: no copying, porting or translating code from forbidden projects. Work from
  hardware documentation.
- Every new dependency gets an ADR naming its license before it is merged.
- CI runs tools/license_audit and fails on a forbidden license.

## Known cases
(2026-11-25: ADR 0010 drops xboxrecomp, XenonRecomp and XenosRecomp; all console code is
our own.)
- xboxrecomp: MIT, except src/apu/ and src/nv2a/nv2a_regs.h (LGPL-2.1, from xemu).
  Not used (ADR 0010).
- XenonRecomp, XenosRecomp: MIT. Not used (ADR 0010): no third-party console code.
- PSXRecomp (PolyForm NC), PS2Recomp (GPL-3.0), RPCS3 forks (GPL-2.0): forbidden.
- ReXGlue: license unconfirmed; forbidden until checked.

## Consequences
We write our own PS1, PS2 and PS3 recompilers and runtimes, and our own Xbox 360 runtime.
