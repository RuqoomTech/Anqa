# Progress

Read this at the start of every session. Update it at the end of every session.

## Current phase
Phase 0: Foundation ([milestone](https://github.com/RuqoomTech/Anqa/milestone/1))

## Current task
CI host build, tests and license audit ([#7](https://github.com/RuqoomTech/Anqa/issues/7)), branch `phase0/ci-host`, [PR #15](https://github.com/RuqoomTech/Anqa/pull/15) open and green, waiting for the owner's review. Also open: [PR #18](https://github.com/RuqoomTech/Anqa/pull/18) (bug [#17](https://github.com/RuqoomTech/Anqa/issues/17), `.gitmodules` parsing in the license audit).

## Done
| Date | Task | PR |
| --- | --- | --- |
| 2026-11-18 | Labels, milestones (Phases 0 to 3b) and Phase 0 issues #2 to #8 created on GitHub | none (GitHub only) |
| 2026-11-18 | Workflow rules, PROGRESS.md, PR and issue templates (#1) | [#9](https://github.com/RuqoomTech/Anqa/pull/9) (merged) |
| 2026-11-18 | ADRs 0001 to 0004 marked Accepted; x18 rule added to 0004 (#2) | [#10](https://github.com/RuqoomTech/Anqa/pull/10) (merged) |
| 2026-11-18 | ADR 0006 build toolchain, with the build-only tool rule (#3) | [#11](https://github.com/RuqoomTech/Anqa/pull/11) (merged) |
| 2026-11-19 | CMake presets linux-debug and android-arm64, C++20 smoke test (#4) | [#12](https://github.com/RuqoomTech/Anqa/pull/12) (merged) |
| 2026-11-19 | Gradle 9.9.1 wrapper, AGP 9.5.1, empty launcher com.ruqoomtech.anqa (#5); gradlew made executable after Codex review | [#13](https://github.com/RuqoomTech/Anqa/pull/13) (merged) |
| 2026-11-19 | License audit tool, 16 unit tests, both under ctest (#6); SPDX grouping fixed after Codex review | [#14](https://github.com/RuqoomTech/Anqa/pull/14) (merged) |
| 2026-11-19 | Host CI workflow: linux-debug build + ctest, license audit job; green. Gate proved by throwaway [#16](https://github.com/RuqoomTech/Anqa/pull/16) (red on fake GPL, closed) (#7) | [#15](https://github.com/RuqoomTech/Anqa/pull/15) (open) |
| 2026-11-19 | License audit reads `.gitmodules` with `git config` (Codex finding on #14) (#17) | [#18](https://github.com/RuqoomTech/Anqa/pull/18) (open) |

## Next up
Phase 0, in order. Each is one issue, one `phase0/<short-name>` branch and one PR.
1. [#8](https://github.com/RuqoomTech/Anqa/issues/8) CI: Android build (`phase0/ci-android`)

## Blockers
- None.

## Notes for the next session
- The dev machine is Windows with CMake 4.3, Ninja, MSYS2 Clang and Python 3. WSL is not installed.
- Installed 2026-11-19 (owner approved, Android SDK License accepted): Temurin JDK 17.0.21; Android SDK at `%LOCALAPPDATA%\Android\Sdk` with cmdline-tools 23.0, platform-tools, `platforms;android-36`, `build-tools;37.0.0`, NDK 30.0.16248370. User env vars JAVA_HOME, ANDROID_HOME, ANDROID_NDK_HOME are set (open a new shell to pick them up).
- cmdline-tools 23 deprecates `sdkmanager`; use `android --sdk=<path> sdk install <pkg/version>` (paths use `/`, e.g. `ndk/30.0.16248370`).
- The `linux-debug` preset has no host condition on purpose: it builds and tests on this Windows box with MSYS2 Clang. Real Linux runs in CI (#7).
- `android-arm64` builds locally (arm64 ELF for Android 29, NDK r30).
- AGP 9.5.1 auto-installed `build-tools;36.0.0` (its default); 37.0.0 is unused for now.
- AGP 9 compiles Kotlin itself: don't add the `org.jetbrains.kotlin.android` plugin. Kotlin compiles in-process (`gradle.properties`) because the Kotlin daemon can't connect on this box.
- Run Gradle with `JAVA_HOME` and `ANDROID_HOME` set (new shells have them; older ones may not).
- #8's CI should check the APK: `apkanalyzer manifest application-id` must print `com.ruqoomtech.anqa`.
- The license audit scans whole dependency trees, so xboxrecomp (Phase 2) will fail on `src/apu/` and `src/nv2a/nv2a_regs.h` until a never-built exclusion list is added to `run.py`.
- CMake finds a native Windows Python 3.12 for ctest; the shell's `python3` is MSYS2 3.14. Tests pass on both.
- Cheap Agent (code worker) has no consent for this repo; the owner chose to have Claude write code directly.
- JUnit is EPL, which is not on the allowed list. Phase 0 has no JVM unit tests; decide before Phase 1.
- Codex reviews every PR automatically (chatgpt-codex-connector). Read its inline comments before merging: `gh api repos/RuqoomTech/Anqa/pulls/<N>/comments`.
- Windows doesn't record the executable bit: new shell scripts need `git update-index --chmod=+x <file>`.
- Host CI on ubuntu-24.04 uses the image's CMake 3.31.6, Clang 18.1.3 and Ninja 1.13.2 (nothing installed).
- PRs opened before #15 merges show no checks (the workflow isn't on `main` yet); #18 gets CI once #15 merges and #18 is updated.
