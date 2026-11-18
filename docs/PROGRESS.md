# Progress

Read this at the start of every session. Update it at the end of every session.

## Current phase
Phase 0: Foundation ([milestone](https://github.com/RuqoomTech/Anqa/milestone/1))

## Current task
None in progress. Next: CMake presets ([#4](https://github.com/RuqoomTech/Anqa/issues/4)).

## Done
| Date | Task | PR |
| --- | --- | --- |
| 2026-11-18 | Labels, milestones (Phases 0 to 3b) and Phase 0 issues #2 to #8 created on GitHub | none (GitHub only) |
| 2026-11-18 | Workflow rules, PROGRESS.md, PR and issue templates (#1) | [#9](https://github.com/RuqoomTech/Anqa/pull/9) (merged) |
| 2026-11-18 | ADRs 0001 to 0004 marked Accepted; x18 rule added to 0004 (#2) | [#10](https://github.com/RuqoomTech/Anqa/pull/10) (merged) |
| 2026-11-18 | ADR 0006 build toolchain, with the build-only tool rule (#3) | [#11](https://github.com/RuqoomTech/Anqa/pull/11) (merged) |

## Next up
Phase 0, in order. Each is one issue, one `phase0/<short-name>` branch and one PR.
1. [#4](https://github.com/RuqoomTech/Anqa/issues/4) CMake presets linux-debug and android-arm64 (`phase0/cmake-presets`)
2. [#5](https://github.com/RuqoomTech/Anqa/issues/5) Empty Gradle launcher module (`phase0/gradle-launcher`)
3. [#6](https://github.com/RuqoomTech/Anqa/issues/6) License audit tool (`phase0/license-audit`)
4. [#7](https://github.com/RuqoomTech/Anqa/issues/7) CI: host build, tests and license audit (`phase0/ci-host`)
5. [#8](https://github.com/RuqoomTech/Anqa/issues/8) CI: Android build (`phase0/ci-android`)

## Blockers
- None.

## Notes for the next session
- The dev machine is Windows with CMake 4.3, Ninja, MSYS2 Clang, Python 3 and WSL. No JDK, Android SDK or NDK yet: Android builds run in CI only until they are installed.
- JUnit is EPL, which is not on the allowed list. Phase 0 has no JVM unit tests; decide before Phase 1.
- xboxrecomp's LGPL files will trip the license audit in Phase 2. Add an exclusion list for never-built paths then.
