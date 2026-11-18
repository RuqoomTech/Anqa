# Anqa

Closed-source, ad-supported Android app. Runs console games (original Xbox,
Xbox 360, PS1, PS2, PS3) natively via static recompilation. Recompiled game
code ships in game packs; every user supplies their own dump for all game assets.

Full plan: docs/PLAN.md. Architecture: docs/architecture.md. Decisions: docs/decisions/.

## Hard rules
- NEVER copy, paste, port or translate code from GPL, LGPL or noncommercial
  projects (PSXRecomp, PS2Recomp, RPCS3, PCSX2, xemu, Xenia forks, DuckStation,
  Unleashed Recompiled and other GPL game ports).
  Use hardware docs (psx-spx, ps2tek, xboxdevwiki, PS3 Developer Wiki) instead.
- Allowed third-party code: MIT, BSD, zlib, Apache-2.0 only. New dependency =
  new ADR in docs/decisions/ with its license, before the code lands.
- In third_party/xboxrecomp, the files under src/apu/ and src/nv2a/nv2a_regs.h
  are LGPL-2.1. Never build, link or copy them. We write our own replacements.
- Never commit disc images, BIOS, firmware or game assets. Generated game code
  lives only in games-private/ (its own private repo, never public).
- Game packs contain code, patches and manifests only. Never put game assets in a pack.
- No Sony or Microsoft names or logos in app strings, assets or store text.

## Layout
launcher/ Kotlin app | host/ phal_* C API | runtimes/<console>/ plugins
recompilers/<console>/ | manifests/ | tools/ | docs/decisions/ | branding/ | testers/

## Conventions
- C++20 for host and runtimes, C ABI at every plugin boundary (rt_plugin).
- Every runtime talks to the device only through phal_*.
- The plugin loader loads a runtime .so from any path and never assumes where it came from.
- Every change ships with a test: unit test, golden frame hash, or both.
- UI strings in Arabic and English; layouts must be RTL-correct.

## Commands (created in Phase 0)
- Host build:     cmake --preset linux-debug && cmake --build --preset linux-debug
- Android build:  ./gradlew :launcher:assembleDebug
- Tests:          ctest --preset linux-debug
- License audit:  python3 tools/license_audit/run.py
- Install:        adb install -r launcher/build/outputs/apk/debug/launcher-debug.apk

## How to work
1. Plan mode first. List files to touch and tests to add. No code until the plan is approved.
2. One task per branch. Run build, tests and license audit before saying a task is done.
3. A plan that adds a dependency without an ADR is rejected.
