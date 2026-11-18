# Progress

Read this at the start of every session. Update it at the end of every session.

## Current phase
Phase 0: Foundation ([milestone](https://github.com/RuqoomTech/Anqa/milestone/1))

## Current task
Set up workflow and progress tracking ([#1](https://github.com/RuqoomTech/Anqa/issues/1)), branch `setup/workflow`, [PR #9](https://github.com/RuqoomTech/Anqa/pull/9) open, waiting for the owner's review.

## Done
| Date | Task | PR |
| --- | --- | --- |
| 2026-11-18 | Labels, milestones (Phases 0 to 3b) and Phase 0 issues #2 to #8 created on GitHub | none (GitHub only) |
| 2026-11-18 | Workflow rules, PROGRESS.md, PR and issue templates (#1) | [#9](https://github.com/RuqoomTech/Anqa/pull/9) (open) |

## Next up
Phase 0, in order. Each is one issue, one `phase0/<short-name>` branch and one PR.
1. [#2](https://github.com/RuqoomTech/Anqa/issues/2) Review ADRs 0001 to 0004 and mark them Accepted (`phase0/adr-review`)
2. [#3](https://github.com/RuqoomTech/Anqa/issues/3) ADR 0006: build toolchain and licenses (`phase0/adr-toolchain`)
3. [#4](https://github.com/RuqoomTech/Anqa/issues/4) CMake presets linux-debug and android-arm64 (`phase0/cmake-presets`)
4. [#5](https://github.com/RuqoomTech/Anqa/issues/5) Empty Gradle launcher module (`phase0/gradle-launcher`)
5. [#6](https://github.com/RuqoomTech/Anqa/issues/6) License audit tool (`phase0/license-audit`)
6. [#7](https://github.com/RuqoomTech/Anqa/issues/7) CI: host build, tests and license audit (`phase0/ci-host`)
7. [#8](https://github.com/RuqoomTech/Anqa/issues/8) CI: Android build (`phase0/ci-android`)

## Blockers
- Phase 0 task plan waits for the owner's approval.

## Notes for the next session
- ADR 0006 (toolchain) must merge before any build code (CLAUDE.md: dependency needs an ADR first).
- The dev machine is Windows. The `linux-debug` preset runs in CI; locally it needs WSL or a Linux box.
- JUnit is EPL, which is not on the allowed list. Phase 0 has no JVM unit tests; decide before Phase 1.
- xboxrecomp's LGPL files will trip the license audit in Phase 2. Add an exclusion list for never-built paths then.
