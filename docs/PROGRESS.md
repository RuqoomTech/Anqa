# Progress

Read this at the start of every session. Update it at the end of every session.

## Current phase
Phase 0: Foundation ([milestone](https://github.com/RuqoomTech/Anqa/milestone/1))

## Current task
CMake presets ([#4](https://github.com/RuqoomTech/Anqa/issues/4)), branch `phase0/cmake-presets`, [PR #12](https://github.com/RuqoomTech/Anqa/pull/12) open, waiting for the owner's review.

## Done
| Date | Task | PR |
| --- | --- | --- |
| 2026-11-18 | Labels, milestones (Phases 0 to 3b) and Phase 0 issues #2 to #8 created on GitHub | none (GitHub only) |
| 2026-11-18 | Workflow rules, PROGRESS.md, PR and issue templates (#1) | [#9](https://github.com/RuqoomTech/Anqa/pull/9) (merged) |
| 2026-11-18 | ADRs 0001 to 0004 marked Accepted; x18 rule added to 0004 (#2) | [#10](https://github.com/RuqoomTech/Anqa/pull/10) (merged) |
| 2026-11-18 | ADR 0006 build toolchain, with the build-only tool rule (#3) | [#11](https://github.com/RuqoomTech/Anqa/pull/11) (merged) |
| 2026-11-19 | CMake presets linux-debug and android-arm64, C++20 smoke test (#4) | [#12](https://github.com/RuqoomTech/Anqa/pull/12) (open) |

## Next up
Phase 0, in order. Each is one issue, one `phase0/<short-name>` branch and one PR.
1. [#5](https://github.com/RuqoomTech/Anqa/issues/5) Empty Gradle launcher module (`phase0/gradle-launcher`)
2. [#6](https://github.com/RuqoomTech/Anqa/issues/6) License audit tool (`phase0/license-audit`)
3. [#7](https://github.com/RuqoomTech/Anqa/issues/7) CI: host build, tests and license audit (`phase0/ci-host`)
4. [#8](https://github.com/RuqoomTech/Anqa/issues/8) CI: Android build (`phase0/ci-android`)

## Blockers
- None.

## Notes for the next session
- The dev machine is Windows with CMake 4.3, Ninja, MSYS2 Clang and Python 3. WSL is not installed.
- Installed 2026-11-19 (owner approved, Android SDK License accepted): Temurin JDK 17.0.21; Android SDK at `%LOCALAPPDATA%\Android\Sdk` with cmdline-tools 23.0, platform-tools, `platforms;android-36`, `build-tools;37.0.0`, NDK 30.0.16248370. User env vars JAVA_HOME, ANDROID_HOME, ANDROID_NDK_HOME are set (open a new shell to pick them up).
- cmdline-tools 23 deprecates `sdkmanager`; use `android --sdk=<path> sdk install <pkg/version>` (paths use `/`, e.g. `ndk/30.0.16248370`).
- The `linux-debug` preset has no host condition on purpose: it builds and tests on this Windows box with MSYS2 Clang. Real Linux runs in CI (#7).
- `android-arm64` builds locally (arm64 ELF for Android 29, NDK r30).
- Cheap Agent (code worker) has no consent for this repo; the owner chose to have Claude write code directly.
- JUnit is EPL, which is not on the allowed list. Phase 0 has no JVM unit tests; decide before Phase 1.
- xboxrecomp's LGPL files will trip the license audit in Phase 2. Add an exclusion list for never-built paths then.
