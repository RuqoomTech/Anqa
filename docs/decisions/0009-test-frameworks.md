# 0009: Test frameworks

- Status: Accepted
- Date: 2026-11-19

## Context
CLAUDE.md requires a test with every change. Phase 1 adds C++ host code (fibers, threads,
files, plugin loader, Vulkan) and the first Kotlin logic in the launcher (touch overlay
layout, file import). Python tools already use the standard library's `unittest`. ADR 0001
requires an ADR for every new dependency. JUnit is EPL, which is not on the allowed list.

## Decision

**C++: our own `host/tests/check.h`, no dependency.**
- Each test is a small executable registered with `add_test`, so ctest runs it and the
  exit code is the result.
- `check.h` gives `CHECK(cond)` and `CHECK_EQ(a, b)`: on failure they print file, line,
  the expression and both values, count the failure and keep going. `check_result()`
  returns the exit code (non-zero if any check failed).
- Death tests (guard page overflow, issue #28) `fork()`, run the crashing code in the
  child, and check with `waitpid` that the child died from the expected signal.
- The same test sources are built once per target: x86-64 Linux (`linux-debug`), aarch64
  glibc for qemu in CI (ADR 0008), and the NDK `android-arm64` build pushed to the phone
  over `adb`. The binaries differ (glibc versus bionic); the tests and their results don't.
- GoogleTest (BSD-3-Clause) would also be allowed. We don't need its features yet, and a
  header of under 100 lines builds the same everywhere. If check.h grows past that, revisit.

**JVM (launcher): JUnit 6 as a test-only dependency.**

| Artifact | Version | License | Configuration |
| --- | --- | --- | --- |
| `org.junit:junit-bom`, `org.junit.jupiter:junit-jupiter` | 6.1.3 (2026-08-07) | EPL-2.0 | `testImplementation` |
| `org.junit.platform:junit-platform-launcher` | 6.1.3 | EPL-2.0 | `testRuntimeOnly` |
| Their dependencies: `opentest4j` 1.3.0, `apiguardian-api` 1.1.2, `jspecify` 1.0.0 | | Apache-2.0 | test classpath only |
| `org.json:json` | 20260814 (2026-08-14) | Public domain | `testImplementation` |

- These are local JVM tests (`launcher/src/test`), run by Gradle with `useJUnitPlatform()`.
  JUnit 6 needs Java 17, which ADR 0006 already uses.
- `org.json:json` is needed because the `android.jar` stubs throw on `org.json` in local
  JVM tests. On the device the launcher uses Android's built-in `org.json`, so nothing of
  this artifact ships.
- No instrumented (on-device) test framework. Device behaviour is checked by native test
  binaries over `adb` and by the manual checklists in the issues. Adding AndroidX Test
  needs its own ADR.
- Kotlin code under test stays free of Android framework calls where it can (layout
  parsing, copy logic), so plain JVM tests reach it.

**Python: standard library `unittest`, as today.**

## License (for any new dependency)
JUnit is EPL-2.0 and `org.json:json` is public domain. Neither is on the ADR 0001 list.
Both are allowed as test-only dependencies under ADR 0006's build-only rule: they are
only on the test classpath and never packaged, tests produce no distributed output, and
their source is not in our tree. The rest of JUnit's dependencies are Apache-2.0.

How we make sure they never ship:
- Only `testImplementation` and `testRuntimeOnly`. AGP never packages those into an APK.
  Putting a test dependency in any other configuration is a review blocker.
- When the first JVM test lands (issue #44), Android CI checks every APK it builds with
  `apkanalyzer dex packages` and fails if it finds `org.junit`, `org.opentest4j`,
  `org.apiguardian` or `org.jspecify`.
- The same PR turns on Gradle dependency verification (`gradle/verification-metadata.xml`,
  SHA-256), so a changed artifact for a pinned version fails the build.

## Consequences
- C++ tests need nothing outside the repo and look the same on Linux, qemu and Android.
- check.h has no fixtures, filters or parameterised tests. Tests stay small and
  numerous, one executable per area.
- Kotlin logic that needs the Android framework can't be unit tested without Robolectric or
  AndroidX Test. Keep such code thin, or add an ADR when it can't be avoided.
- A JUnit or org.json version bump needs no ADR, but must update the verification metadata.
