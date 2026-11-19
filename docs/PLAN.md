# Anqa — Work Plan

As of 18 Nov 2026. Live copy: Claude doc "Anqa (عنقاء) — Claude Code Work Plan".

## Decisions

| Topic | Decision |
| --- | --- |
| Name | Anqa (عنقاء), the Arabic phoenix. Tagline: "The phoenix for your games" |
| Icon | Concept A, the rising wing: three flame feathers on a gold base, navy background (`branding/`) |
| Business model | Free, closed source, ads outside gameplay, paid ad removal (with the store release) |
| Consoles | Original Xbox, Xbox 360, PS1, PS2, PS3 |
| Test device | Galaxy S26 Ultra (Snapdragon 8 Elite Gen 5, Adreno 840). Add a mid-range phone before release |
| Repo | Private GitHub monorepo. Main project, worked on near full time |
| First games | Burnout 3: Takedown (owned), then Halo: Combat Evolved as an internal stress test. Halo stays out of the public catalog |
| Delivery | Recompiled game code ships in game packs; users only supply their dump. No store release for now: testers get a direct APK with every runtime and pack bundled. Play Feature Delivery comes with the later store release |
| Tester updates | In-app update check against our server. Removed in the store build |
| Crash reporting | Sentry with native crash capture, plus a local log export |
| Controls | Per-game touch layout and controller mapping; users can move and resize buttons |
| Save sync | Not in v1. Local saves with manual export |
| Multiplayer | Not in v1 |
| Game pack protection | No game assets in packs, ever. No encryption |

## Licenses: what we can use

Ads plus paid ad removal is commercial use, and closed source rules out GPL in the shipped app.

| Console | CPU | Existing tool | License | Decision |
| --- | --- | --- | --- | --- |
| Original Xbox | x86 (Pentium III) | [xboxrecomp](https://github.com/apexJCL/xboxrecomp) | MIT, except `src/apu/` and `src/nv2a/nv2a_regs.h` (LGPL-2.1, from xemu) | Use the MIT parts; write our own replacements for the LGPL files |
| Xbox 360 | PowerPC (Xenon) | [XenonRecomp](https://github.com/hedge-dev/XenonRecomp), XenosRecomp | MIT | Use both; we write the runtime |
| Xbox 360 | PowerPC (Xenon) | [ReXGlue](https://github.com/rexglue/rexglue-sdk) | Not confirmed | Don't use until its LICENSE file is checked |
| PS1 | MIPS R3000A | [PSXRecomp](https://github.com/mstan/psxrecomp) | PolyForm Noncommercial | Can't use; write our own |
| PS2 | MIPS R5900 + VU0/VU1 | [PS2Recomp](https://github.com/ran-j/PS2Recomp) | GPL-3.0 | Can't use; write our own |
| PS3 | Cell (PPU + SPUs) | RPCS3-based forks | GPL-2.0 | Can't use; write our own, last |

Rules: clean room (no copying from GPL, LGPL or PolyForm code); an ADR per dependency;
game code ships, game data never does; no BIOS or firmware shipped; no Sony or Microsoft
branding. Get legal advice before any public release.

## Rough sizes (one person near full time with Claude Code; estimates)

| Phase | Rough size |
| --- | --- |
| 0. Foundation | 1 week |
| 1. Host layer and launcher shell | 3 to 5 weeks |
| 2. Original Xbox, Burnout 3 | 2 to 4 months |
| 3. Launcher product features | 4 to 6 weeks |
| 3b. Game packs and one-tap setup | 3 to 5 weeks |
| 4. PS1, our own | 3 to 5 months |
| 5. Xbox 360 | 4 to 8 months |
| 6. First store release | 2 to 3 months |
| 7 and 8. PS2 and PS3 | Open-ended research |

First friend plays Burnout 3 on their phone at the end of Phase 3b, roughly 5 to 8 months in.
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
- [ ] Import through the Storage Access Framework into app storage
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

## Phase 2: Original Xbox, the first real game

Targets: Burnout 3: Takedown first (the only game that completes a full xboxrecomp pass
today). Halo: Combat Evolved second, as an internal stress test for the Vulkan GPU path.

- [ ] Build xboxrecomp and Burnout 3 on PC following its README; record golden frames
- [ ] ADR: replace the LGPL files with our own, written from xboxdevwiki
- [ ] Port the kernel layer from Win32 to `phal_*`
- [ ] Replace D3D8-to-D3D11 with D3D8-to-Vulkan through the host
- [ ] DirectSound to `phal` audio, XInput to `phal` input, Media Foundation FMV to Android MediaCodec
- [ ] Build the generated C for arm64: x87 and SSE behaviour through SIMD Everywhere, with floating-point edge-case tests
- [ ] Wrap the runtime as `runtimes/xbox` behind `rt_plugin`

Prompt:
```
Read third_party/xboxrecomp and list every Win32, D3D11, Media Foundation and XInput
dependency in its runtime, grouped by component. Propose a port plan to phal_* and Vulkan.
List the LGPL files and what our replacements need from xboxdevwiki. Don't copy any LGPL
code. Plan only.
```

Done when Burnout 3 reaches gameplay on the phone and its first 600 frames match the PC
golden frames within the agreed threshold.

## Phase 3: Launcher product features

- [ ] Dump import for XISO, ISO and CUE/BIN; CHD later through a permissive library
- [ ] SHA-256 check against manifests, with a clear message for unsupported releases
- [ ] Catalog screen with controller navigation, cover art and per-game settings
- [ ] Save states, memory cards and save backup
- [ ] Arabic and English UI with full right-to-left layout

Prompt:
```
Build the launcher's import flow: pick a file through the Storage Access Framework, hash
it, match it against manifests/, copy it into app storage, and show it in a Compose
catalog with controller navigation. Arabic and English, RTL-correct. Plan first.
```

Done when a user can import a dump, see it matched, launch it, save, quit and resume.

## Phase 3b: Game packs and one-tap setup

The app carries the recompiled code for each supported game, so a non-technical user only
picks their dump and plays.

- [ ] Private CI job that builds one game pack per manifest: arm64 game module, patches, manifest; no disc data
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
Build the game pack pipeline: a private CI job that recompiles and builds each game in
manifests/ for arm64 and packages module plus manifest plus patches, with no disc data.
Then the launcher's one-tap flow: pick dump, verify hash, extract assets, launch. Plan first.
```

Done when a friend with their own Burnout 3 disc installs the tester APK, picks their
dump and is playing within a few minutes, with no technical steps.

## Phase 4: PS1, our own recompiler and runtime

- [ ] Recompiler: executables and overlays, MIPS R3000A decoding with rabbitizer (MIT), function discovery, branch and load delay slots, C output
- [ ] Runtime: memory map, interrupts, timers, DMA, GPU to Vulkan, GTE, SPU, CD-ROM with XA, MDEC, pads, memory cards
- [ ] Our own high-level BIOS replacement, with optional import of the user's BIOS dump
- [ ] CPU and GPU test programs whose licenses allow use, run in CI

Prompt:
```
Using only psx-spx documentation and rabbitizer, design recompilers/ps1: input PS-X EXE
plus overlays, output C functions that use a guest-state struct. Cover delay slots, jump
tables and self-modifying code. Don't look at or copy PSXRecomp. Plan only, with a test
strategy.
```

Done when one PS1 game you own is playable start to finish on the phone.

## Phase 5: Xbox 360

- [ ] XenonRecomp on a game you own; arm64 build through SIMD Everywhere
- [ ] Our runtime: kernel export replacements, memory, six hardware threads, STFS and XISO, XAudio2, input
- [ ] Shaders: XenosRecomp output (HLSL) compiled to SPIR-V; compiler license in an ADR
- [ ] Xenos command processing and EDRAM resolves to Vulkan

Prompt:
```
Read third_party/XenonRecomp and XenosRecomp. List everything a game's output expects
the runtime to provide: kernel imports, memory layout, threading, shader pipeline.
Propose runtimes/x360 on phal_*. Don't use code from Xenia forks or GPL game ports.
Plan only.
```

Done when one game you own reaches gameplay on the S26 Ultra.

## Phase 6: First store release

- [ ] Legal review
- [ ] Ads SDK plus Play Billing for ad removal; ads never during gameplay
- [ ] Game packs through Play Feature Delivery (Play doesn't allow executable code downloaded from our own server)
- [ ] Privacy policy, store listing without Sony or Microsoft branding
- [ ] Fallback, only if legal review requires it: on-device generation (embedded LLVM/clang or a direct ARM64 backend)

Done when legal review is complete and a fresh store install runs a game from the user's
dump in one tap.

## Phase 7: PS2, our own

- [ ] Emotion Engine recompiler (R5900 with 128-bit MMI), reusing the PS1 MIPS decoder where it fits
- [ ] VU0 and VU1 microcode recompiler
- [ ] GS to Vulkan, IOP, SPU2, IPU

## Phase 8: PS3, our own (research)

- [ ] PPU recompiler; study the MIT XenonRecomp design first (also PowerPC with VMX)
- [ ] SPU recompiler with real threads
- [ ] RSX to Vulkan, LV2 kernel replacement, firmware modules from the user's own firmware install

## Open decisions

- [ ] Hash your Burnout 3 and Halo CE discs (`tools/hash_dump.py`)
- [ ] A mid-range Snapdragon phone for the device matrix
- [ ] ReXGlue: read its LICENSE file
- [ ] Graphics fallback: Vulkan only, or OpenGL ES for low-end phones on PS1
- [ ] Public launch titles: no existing free port, lower legal exposure
- [ ] Trademark, domain and Play Store checks for "Anqa"
- [ ] Ads SDK
- [ ] Legal counsel, before any public release
