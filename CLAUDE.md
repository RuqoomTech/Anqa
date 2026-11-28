# Anqa

Closed-source, ad-supported Android app. Runs console games natively via static
recompilation: PS1 first (Ridge Racer), later PS2, PS3, Xbox 360 and original
Xbox. Recompiled game code ships in game packs; every user supplies their own dump
for all game assets.

Full plan: docs/PLAN.md. Architecture: docs/architecture.md. Decisions: docs/decisions/.
Progress: docs/PROGRESS.md.

## Project facts
- Company: RuqoomTech
- Android package name: com.ruqoomtech.anqa
- Repo: github.com/RuqoomTech/Anqa (public since 2026-11-28, owner's decision, so CI runs
  on GitHub's free minutes)

## Session routine
- Every session starts by reading docs/PROGRESS.md.
- Every session ends by updating docs/PROGRESS.md (current task, done, next up,
  blockers, notes for the next session).

## Hard rules
- NEVER copy, paste, port or translate code from GPL, LGPL or noncommercial
  projects (PSXRecomp, PS2Recomp, RPCS3, PCSX2, xemu, Xenia forks, DuckStation,
  Unleashed Recompiled and other GPL game ports).
  Use hardware docs (psx-spx, ps2tek, xboxdevwiki, PS3 Developer Wiki) instead.
- Other projects' docs, write-ups and discussions may be read for ideas and insight
  (owner, 2026-11-25); never read, copy or port their source code.
- All console code is ours: recompilers, decoders, runtimes, BIOS and kernel
  replacements. No third-party recompilers, decoders or emulator code, whatever
  their license (ADR 0010). xboxrecomp, XenonRecomp and XenosRecomp are not used.
- Allowed third-party code elsewhere (host layer, build, tests): MIT, BSD, zlib,
  Apache-2.0 only. New dependency = new ADR in docs/decisions/ with its license,
  before the code lands.
- One owner-approved exception: Redump's PS1 datfile (`manifests/db/redump-ps1.dat`),
  which has no license (ADR 0012, owner, 2026-11-25). It is not a precedent: any other
  unlicensed data or code needs the owner's own decision and its own ADR.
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
On Windows, run the host build and tests inside WSL Ubuntu (docs/PROGRESS.md notes).
- Host build:     cmake --preset linux-debug && cmake --build --preset linux-debug
- Android build:  ./gradlew :launcher:assembleDebug
- Tests:          ctest --preset linux-debug
- License audit:  python3 tools/license_audit/run.py
- Install:        adb install -r launcher/build/outputs/apk/debug/launcher-debug.apk

## Workflow
- One issue = one branch = one pull request. Branch names: phase0/<short-name>
  (phase1/, phase2/ ... in later phases). Link the issue in the PR ("Closes #N").
- Commit messages follow Conventional Commits: feat:, fix:, chore:, docs:, ci:, test:.
- Plan first: list files to touch and tests to add, wait for the owner's approval,
  then implement. No code before the plan is approved.
- A plan that adds a dependency without an ADR is rejected.
- Run build, tests and license audit before saying a task is done.
- Never merge with failing CI. Claude merges a pull request only when the owner asks
  (owner decision, 2026-11-19), and only after all of:
  - CI is green on the head commit;
  - Codex's latest review is read and covers every code or docs change (a last commit
    that only adds the PR link to PROGRESS.md needs no review of its own). Paused by the
    owner on 2026-11-25 (Codex hit its usage limit): skip this step until the owner turns
    it back on;
  - Claude has run `/code-review` on the PR and dealt with every finding: fixed, or
    explained in the PR why no change is needed.

  After a fix is pushed: CI green again and Codex's review of the fix read (while Codex is
  paused, CI only). `/code-review` runs again only if the fix changes more than the lines the findings named.
