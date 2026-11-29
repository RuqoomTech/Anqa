# Anqa — Work Plan

As of 25 Nov 2026 (PS1 first, ADR 0010). Live copy: Claude doc "Anqa (عنقاء) — Claude Code Work Plan".

## Decisions

| Topic | Decision |
| --- | --- |
| Name | Anqa (عنقاء), the Arabic phoenix. Tagline: "The phoenix for your games" |
| Icon | Concept A, the rising wing: three flame feathers on a gold base, navy background (`branding/`) |
| Business model | Free, public source (ADR 0018), ads outside gameplay, paid ad removal (with the store release) |
| Consoles | PS1 first. Later PS2, PS3, Xbox 360 and original Xbox, in an order decided after PS1 ships. Windows games are a long-term idea |
| Test device | Galaxy S26 Ultra (Snapdragon 8 Elite Gen 5, Adreno 840). Add a mid-range phone before release |
| Repo | Private GitHub monorepo. Main project, worked on near full time |
| First games | Ridge Racer (NTSC-U, owned) |
| Console code | All ours: recompilers, decoders, runtimes, BIOS replacements. No third-party recompilers, decoders or emulator code (ADR 0010) |
| Delivery | Recompiled game code ships in game packs; users only supply their dump. No store release for now: testers get a direct APK with every runtime and pack bundled. Play Feature Delivery comes with the later store release |
| Tester updates | In-app update check against our server. Removed in the store build |
| Crash reporting | Sentry with native crash capture, plus a local log export |
| Controls | Per-game touch layout and controller mapping; users can move and resize buttons |
| Save sync | Not in v1. Local saves with manual export |
| Multiplayer | Not in v1 |
| Game pack protection | No game assets in packs, ever. No encryption |

## Licenses: what we can use

Ads plus paid ad removal is commercial use, and the license policy keeps GPL out of the shipped app (ADR 0001).

| Console | CPU | Existing tool | License | Decision |
| --- | --- | --- | --- | --- |
| PS1 | MIPS R3000A | [PSXRecomp](https://github.com/mstan/psxrecomp) | PolyForm Noncommercial | Can't use; write our own |
| PS2 | MIPS R5900 + VU0/VU1 | [PS2Recomp](https://github.com/ran-j/PS2Recomp) | GPL-3.0 | Can't use; write our own |
| PS3 | Cell (PPU + SPUs) | RPCS3-based forks | GPL-2.0 | Can't use; write our own |
| Xbox 360 | PowerPC (Xenon) | [XenonRecomp](https://github.com/hedge-dev/XenonRecomp), XenosRecomp | MIT | Not used (ADR 0010); write our own |
| Original Xbox | x86 (Pentium III) | [xboxrecomp](https://github.com/apexJCL/xboxrecomp) | MIT, with LGPL-2.1 files | Not used (ADR 0010); write our own |

Rules: clean room (no copying from GPL, LGPL or PolyForm code); an ADR per dependency;
game code ships, game data never does; no BIOS or firmware shipped; no Sony or Microsoft
branding. The repo is public and no step waits for a legal review (ADR 0018).

## Rough sizes (one person near full time with Claude Code; estimates)

| Phase | Rough size |
| --- | --- |
| 0. Foundation | 1 week |
| 1. Host layer and launcher shell | 3 to 5 weeks |
| 2. PS1, our own, Ridge Racer | 4 to 6 months |
| 3. Launcher product features | 4 to 6 weeks |
| 3b. Game packs and one-tap setup | 3 to 5 weeks |
| Later: first store release | 2 to 3 months |
| Later: Xbox 360, our own | 8 to 14 months |
| Later: original Xbox, our own | 6 to 12 months |
| Later: PS2 and PS3 | Open-ended research |

First friend plays Ridge Racer on their phone at the end of Phase 3b, roughly 6 to 9 months
after Phase 1 (done 2026-11-25 except the #45 controller check).
Review after Phase 1.

## Phase 0: Foundation

- [x] Monorepo skeleton (already started by this kit), CMake presets `linux-debug` and `android-arm64`, Gradle project
- [x] GitHub Actions: host build, Android build, tests, license audit
- [x] `tools/license_audit`: scans submodules and dependencies, fails on GPL, LGPL, AGPL and noncommercial licenses
- [x] Review ADRs 0001 to 0005 and mark them Accepted

Prompt:
```
Read CLAUDE.md, docs/PLAN.md, docs/architecture.md and docs/decisions. Complete Phase 0:
add CMake presets linux-debug and android-arm64, an empty Gradle launcher module, and
GitHub Actions for both builds. Write tools/license_audit/run.py and make CI fail on GPL,
LGPL, AGPL or noncommercial licenses. Keep the existing folders and files. Plan first.
```

Done when CI is green on the skeleton, and adding a GPL test dependency makes the audit fail.

## Phase 1: Host layer and launcher shell

- [ ] `host/include/phal.h`: video, audio, input, files, threads, fibers, timing, saves
- [ ] SDL3 on Android for window, input and audio; Vulkan device and swapchain on top
- [ ] Gamepad support, plus a touch overlay driven by a layout file
- [ ] Import through the Storage Access Framework into app storage (#46; replaced by reading the user's games folder in place, ADR 0019)
- [ ] ARM64 fiber context switch with unit tests; thread pool with core pinning
- [ ] Plugin loader: `dlopen` a runtime `.so`, check `abi_version`, call `rt_get_plugin`. Loads from any path
- [ ] Test plugin that draws a test pattern, plays a tone and shows live input

Prompt:
```
Design host/include/phal.h as a C API for video (Vulkan), audio, input, files, threads,
fibers and timing. Implement it on SDL3 for Linux and Android. Add the rt_plugin loader
and a test plugin that draws a test pattern, plays a 440 Hz tone and prints input. Write
the fiber switch in AArch64 assembly with tests. Plan first.
```

Done when the test plugin runs on the S26 Ultra at a steady 60 fps with controller, touch
and audio working, and the same plugin runs on the Linux host build.

## Phase 2: PS1, our own recompiler and runtime

Target: Ridge Racer (NTSC-U). Design in ADR 0011: game packs, our own MIPS interpreter as
the fallback and reference, the user's BIOS run in the interpreter, our own tests.

- [x] Test toolchain: our own PS1 test programs built with clang (`mipsel`) and lld
- [x] Disc and executable reader: CUE with several BINs, ISO9660, `SYSTEM.CNF`, PS-X EXE; `ps1_info` tool
- [x] MIPS R3000A decoder, COP0 and GTE instructions included
- [x] PS1 game database: Redump's datfile (every verified PS1 disc and its file hashes) plus our releases (manifest links, serials, status) in `manifests/db/`, checked by `tools/games_db/check.py` (ADR 0012)
- [x] Runtime skeleton: `rt_plugin`, memory map and mirrors, the user's BIOS from the imports root
- [x] Interpreter: every CPU instruction, delay slots, exceptions, COP0
- [x] Interrupts, timers, DMA and VBlank; the BIOS runs to its first GPU command
- [x] GPU on Vulkan: VRAM, primitives, textures and CLUTs, display. The BIOS boot screen shows
- [x] CD-ROM controller. The BIOS boots Ridge Racer in the interpreter
- [x] Pads and memory cards
- [x] GTE: every command, FLAG, the UNR division and the register quirks (ADR 0015)
- [x] SPU and CD audio
- [x] Recompiler: functions, jump tables, C output, dispatch table, interpreter fallback; recompiled code matches the interpreter (ADR 0021)
- [ ] Ridge Racer game pack (`packs/ps1/ridge-racer-ntsc-u`, public, owner 2026-11-28; #92): boot, menu, race
- [x] Dumps read in place: the user picks one games folder on the phone, holding their dumps (zipped too, read inside the zip) and BIOS; nothing is copied or extracted (ADRs 0019 and 0020, #110)
- [ ] Later in the phase or after: our own BIOS replacement (so no BIOS file is needed), MDEC, XA

Prompt:
```
Read docs/decisions/0010 and 0011. Write code from psx-spx and the MIPS R3000
documentation; other projects' docs and write-ups are fine for ideas, never their code.
Plan the next Phase 2 issue: files to touch and tests to add. Plan first.
```

Done when Ridge Racer is playable start to finish on the S26 Ultra.

## Phase 3: Launcher product features

- [ ] Dump import for CUE/BIN (PS1 first), then ISO and XISO for later consoles; CHD later through a permissive library
- [ ] SHA-256 check against manifests, with a clear message for unsupported releases
- [ ] Catalog screen with controller navigation, cover art and per-game settings
- [ ] Save states, memory cards and save backup
- [ ] Arabic and English UI with full right-to-left layout

Prompt:
```
Build the launcher's import flow: pick a file through the Storage Access Framework, hash
it, match it against manifests/, read it in place from the user's games folder (ADR 0019),
and show it in a Compose
catalog with controller navigation. Arabic and English, RTL-correct. Plan first.
```

Done when a user can import a dump, see it matched, launch it, save, quit and resume.

## Phase 3b: Game packs and one-tap setup

The app carries the recompiled code for each supported game, so a non-technical user only
picks their dump and plays.

- [ ] CI job that builds one game pack per manifest: arm64 game module, patches, manifest; no disc data
- [ ] Game packs bundled in the tester APK; Play Feature Delivery once on the store
- [ ] One-tap setup: pick dump, verify hash, extract assets into app storage, show Play
- [ ] Clear message for an unsupported or damaged dump, listing the releases that work
- [ ] Tester build: direct APK, ads off, in-app update check (needs the install-unknown-apps permission; the store build drops it)
- [ ] Sentry with NDK crash capture and symbol upload from CI
- [ ] Local log export: one button that zips logs and settings
- [ ] Per-game touch layout and controller mapping in each manifest, plus an in-app layout editor
- [ ] Tester documents in `testers/` finalised, in Arabic and English

Prompt:
```
Build the game pack pipeline: a CI job that recompiles and builds each game in
manifests/ for arm64 and packages module plus manifest plus patches, with no disc data.
Then the launcher's one-tap flow: pick dump, verify hash, extract assets, launch. Plan first.
```

Done when a friend with their own Ridge Racer disc installs the tester APK, picks their
dump and is playing within a few minutes, with no technical steps.

## Later phases (order decided after PS1 ships)

All of these are our own code (ADR 0010). Each starts with a plan-only issue and an ADR.

### First store release

- [ ] Ads SDK plus Play Billing for ad removal; ads never during gameplay
- [ ] Game packs through Play Feature Delivery (Play doesn't allow executable code downloaded from our own server)
- [ ] Privacy policy, store listing without Sony or Microsoft branding
- [ ] Fallback, if ever needed: on-device generation (embedded LLVM/clang or a direct ARM64 backend)

Done when a fresh store install runs a game from the user's
dump in one tap.

### Xbox 360, our own

- [ ] PowerPC (Xenon) recompiler with VMX, reusing the PS1 recompiler's analysis and C output
- [ ] Runtime: kernel export replacements, memory, six hardware threads, STFS and XISO, XAudio2, input
- [ ] Our own Xenos shader translator to SPIR-V
- [ ] Xenos command processing and EDRAM resolves to Vulkan

Done when one game you own reaches gameplay on the S26 Ultra.

### Original Xbox, our own

- [ ] x86 (Pentium III) recompiler: XBE loader, decoder from Intel's manuals, x87 and SSE
- [ ] Runtime: kernel exports from xboxdevwiki, the game's statically linked libraries, NV2A to Vulkan, audio, input
- [ ] Candidate games: Burnout 3: Takedown, then Halo: Combat Evolved as an internal stress test (never in the public catalog)

### PS2, our own

- [ ] Emotion Engine recompiler (R5900 with 128-bit MMI), reusing the PS1 MIPS decoder where it fits
- [ ] VU0 and VU1 microcode recompiler
- [ ] GS to Vulkan, IOP, SPU2, IPU

### PS3, our own (research)

- [ ] PPU recompiler, sharing the Xbox 360 PowerPC work
- [ ] SPU recompiler with real threads
- [ ] RSX to Vulkan, LV2 kernel replacement, firmware modules from the user's own firmware install

### Windows games (idea only)

Running PC games directly is a long-term idea, not planned.

## Open decisions

- [ ] Hash your Ridge Racer (USA) dump (`tools/hash_dump.py`) and dump your PS1 BIOS (note the console model)
- [ ] A mid-range Snapdragon phone for the device matrix
- [ ] Graphics fallback: Vulkan only, or OpenGL ES for low-end phones on PS1
- [ ] Public launch titles: no existing free port
- [ ] Trademark, domain and Play Store checks for "Anqa"
- [ ] Ads SDK
