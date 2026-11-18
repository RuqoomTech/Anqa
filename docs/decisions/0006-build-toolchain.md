# 0006: Build toolchain

- Status: Accepted
- Date: 2026-11-18

## Context
Phase 0 adds CMake, Gradle and CI. ADR 0001 requires an ADR naming the license of every
dependency before its code lands. Some build tools carry licenses outside the allowed list
(the JDK, Python), so we also need a rule for tools that run only at build time.

## Decision
Phase 0 uses these tools.

| Tool | Use | License | Ships in the APK? |
| --- | --- | --- | --- |
| [CMake](https://cmake.org/licensing/) 3.25+ | Host and runtime builds, presets, ctest | BSD-3-Clause | No |
| [Ninja](https://github.com/ninja-build/ninja) | CMake generator | Apache-2.0 | No |
| [Android NDK](https://developer.android.com/ndk) (Clang/LLVM) | arm64-v8a compiler and linker | Apache-2.0 WITH LLVM-exception; NDK package under the Android SDK License Agreement | No |
| NDK libc++ | C++ standard library for native code | Apache-2.0 WITH LLVM-exception | Yes |
| Android SDK (platform, build-tools) | Compile against `android.jar`, package the APK | Android SDK License Agreement | No |
| [Gradle](https://github.com/gradle/gradle) and its wrapper | Android build; wrapper jar is committed | Apache-2.0 | No |
| [Android Gradle Plugin](https://developer.android.com/build) | Android build | Apache-2.0 | No |
| [Kotlin](https://github.com/JetBrains/kotlin) compiler and stdlib | Launcher language | Apache-2.0 | Stdlib: yes |
| Clang (system, Linux) | `linux-debug` host build for development and CI | Apache-2.0 WITH LLVM-exception | No |
| [actions/checkout](https://github.com/actions/checkout), [actions/setup-java](https://github.com/actions/setup-java), [actions/upload-artifact](https://github.com/actions/upload-artifact), [gradle/actions](https://github.com/gradle/actions) | CI | MIT | No |
| JDK (Eclipse Temurin 17) | Runs Gradle | GPL-2.0 WITH Classpath-exception-2.0 | No |
| Python 3 (stdlib only) | `tools/` scripts: license audit, dump hashing | PSF-2.0 | No |

Rule for build-only tools: a tool that only runs on a developer machine or in CI may use a
license outside the ADR 0001 list if all of the following hold:
- none of its code is linked into, bundled with, or shipped in anything we distribute;
- its output carries no license obligation of its own;
- its own source is not vendored into this repo.

The JDK, Python, the Android SDK and the NDK package meet this rule. Everything that ships
(libc++, Kotlin stdlib, our own code) stays on the ADR 0001 list.

Exact versions are pinned in the build files (CMake presets, Gradle wrapper, plugin
versions, CI workflows). A version bump needs no ADR. A new tool or library does.

## License (for any new dependency)
See the table. Every library that ships is Apache-2.0, which ADR 0001 allows.

## Consequences
- The Linux `linux-debug` build exists for development and CI only and is never shipped.
- The launcher has no AndroidX or other library dependencies in Phase 0. The first one
  (Compose, AndroidX, SDL3) needs its own ADR.
- Apache-2.0 libraries that ship need their license text in the app's open-source notices
  screen before any public release (Phase 6).
- CI actions are pinned to a full commit SHA, so a moved tag cannot change what runs.
