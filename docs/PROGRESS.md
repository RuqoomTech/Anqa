# Progress

Read this at the start of every session. Update it at the end of every session.

## Current phase
Phase 1: Host layer ([milestone](https://github.com/RuqoomTech/Anqa/milestone/2)). Phase 0 ([milestone](https://github.com/RuqoomTech/Anqa/milestone/1)) is complete.

## Current task
Vulkan device, offscreen render and frame hash ([#34](https://github.com/RuqoomTech/Anqa/issues/34)), branch `phase1/vulkan-offscreen`, [PR #64](https://github.com/RuqoomTech/Anqa/pull/64) open.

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
| 2026-11-19 | Host CI workflow: linux-debug build + ctest, license audit job; green. Gate proved by throwaway [#16](https://github.com/RuqoomTech/Anqa/pull/16) (red on fake GPL, closed) (#7) | [#15](https://github.com/RuqoomTech/Anqa/pull/15) (merged) |
| 2026-11-19 | License audit reads `.gitmodules` with `git config` (Codex finding on #14) (#17) | [#18](https://github.com/RuqoomTech/Anqa/pull/18) (merged) |
| 2026-11-19 | Android CI workflow: pinned NDK, CMake android-arm64, APK build, apkanalyzer checks, APK artifact; Phase 0 boxes ticked in PLAN.md (#8) | [#19](https://github.com/RuqoomTech/Anqa/pull/19) (merged) |
| 2026-11-19 | Phase 1 planned; issues #20 to #46 created on the Phase 1 milestone | none (GitHub only) |
| 2026-11-19 | ADR 0007: SDL3 release-3.4.20 as a pinned submodule, nested licenses listed (#20) | [#47](https://github.com/RuqoomTech/Anqa/pull/47) (merged) |
| 2026-11-19 | License audit: reviewed exceptions list (`exceptions.json`), license named first wins (GPLv3 no longer labelled AGPL); ADR 0007 gets an explicit exception for public-domain and BSL-1.0 files after Codex review on #47; excepted files never count as the dependency license (Codex review on #48) (#21) | [#48](https://github.com/RuqoomTech/Anqa/pull/48) (merged) |
| 2026-11-19 | ADR 0008: platform Vulkan headers, validation layers 1.4.363.1 in debug APKs only (pinned by hash), lavapipe, aarch64 cross build + qemu in CI; floating Ubuntu packages documented after Codex review (#22) | [#49](https://github.com/RuqoomTech/Anqa/pull/49) (merged) |
| 2026-11-19 | ADR 0009: in-house check.h for C++; JUnit 6.1.3 and org.json 20260814 test-only for the launcher; no instrumented tests; per-target test builds clarified after Codex review (#23) | [#50](https://github.com/RuqoomTech/Anqa/pull/50) (merged) |
| 2026-11-19 | `phal.h` and `rt_plugin.h` (ABI v1, 30 host functions), C11 and C++20 ABI tests with layout asserts; host CI installs libvulkan-dev; loader check uses the fixed v1 size and `RT_HAS` after Codex review (#24) | [#51](https://github.com/RuqoomTech/Anqa/pull/51) (merged) |
| 2026-11-19 | Merge rule in CLAUDE.md: `/code-review` on every PR before Claude merges it, on the owner's request (#52) | [#53](https://github.com/RuqoomTech/Anqa/pull/53) (merged) |
| 2026-11-22 | `anqa_host` static library with a placeholder `phal_api` table, `check.h`, check self-test and API test; `linux-debug` is Linux-only and runs in WSL (#25); placeholders clear sized outputs and check.h hardened after Codex review and `/code-review` | [#54](https://github.com/RuqoomTech/Anqa/pull/54) (merged) |
| 2026-11-22 | `time_ns` (CLOCK_MONOTONIC), `sleep_ns` (absolute deadline, survives signals), `log` (stderr lines on Linux, logcat tag `anqa` on Android, bad level as ERROR, NULL as "(null)"); time/log test with 30 s timeout (#26); line breaks escaped, no allocation, retried writes after Codex review and two `/code-review` runs | [#55](https://github.com/RuqoomTech/Anqa/pull/55) (merged) |
| 2026-11-22 | Files: `anqa_host_set_root` (SAVES = the running game's own directory), paths walked from each open root with `openat(O_NOFOLLOW)`; `..`, absolute paths and every symlink inside a root refused; DATA and IMPORTS read-only; positional I/O safe across threads; files test (#27); root lock, listed-name filter, fd limits as NO_MEMORY and write-only handles after two `/code-review` runs and Codex review | [#56](https://github.com/RuqoomTech/Anqa/pull/56) (merged) |
| 2026-11-22 | Fibers on x86-64: own SysV switch in assembly (rbx, rbp, r12-r15, MXCSR, x87 control word), mmap stacks with a guard page, new fibers start with default FP control, misuse logs and aborts, a thread fiber can be destroyed to turn the thread back; arm64 keeps placeholders until #29; fiber test with death tests (#28); thread fibers stay on their thread, a fiber is handed to another thread only once it has switched away (owner decision: a fiber still running elsewhere aborts), death tests check the error message, after Codex review and three `/code-review` runs | [#57](https://github.com/RuqoomTech/Anqa/pull/57) (merged) |
| 2026-11-23 | Fibers on AArch64: own AAPCS64 switch (x19-x30, sp, d8-d15, FPCR), x18 never touched; `linux-aarch64` preset (Clang cross build, tests under qemu-user), `-ffixed-x18` on Linux arm64; same fiber test on both architectures plus an x18 test (#29); phal.h refuses `-fsanitize=shadow-call-stack` builds (fibers share x18, ADR 0004 note), toolchain comment on why no CMAKE_SYSROOT, after Codex review and two `/code-review` runs | [#58](https://github.com/RuqoomTech/Anqa/pull/58) (merged) |
| 2026-11-23 | CI job `Host aarch64 tests (qemu)`: `linux-aarch64` preset built and tested under qemu-user on every PR and main (#30); a throwaway PR with a broken x19 restore turned it red | [#59](https://github.com/RuqoomTech/Anqa/pull/59) (merged) |
| 2026-11-23 | Threads: `thread_create`/`thread_join` on pthreads, each thread pins itself before its function runs; cores classed once from sysfs (LITTLE = slowest group by `cpuinfo_max_freq`, BIG = every faster core, one speed or none known = both), and the kernel limits each pin to the cpuset the app has at that moment; `thread_pin_current`, `cpu_count`; internal `ThreadPool` for the host (owner decision: not in `phal_api`); sysfs fixtures and thread and pool tests (#31); classes from sysfs alone, tests accept kernel-trimmed pins and were run in a real cpuset, pool doc says only dequeue order is FIFO, after three `/code-review` runs and Codex review | [#61](https://github.com/RuqoomTech/Anqa/pull/61) (merged) |
| 2026-11-23 | Plugin loader: `anqa_plugin_open`/`_get`/`_close` in `anqa_host.h`; `dlopen(RTLD_NOW \| RTLD_LOCAL)` from any path, a bare name means the current directory (never the system library paths); refuses a missing file, a non-library, an unresolved symbol, no `rt_get_plugin`, a NULL table and a wrong ABI version with `plugin <path>: <reason>` messages, logged and returned; five fixture plugins and a loader test that finds them next to itself (#32); unreadable files as IO, full-length messages, err documented as log text, after two `/code-review` runs; Android temp fallback `/data/local/tmp` after Codex review | [#62](https://github.com/RuqoomTech/Anqa/pull/62) (merged) |
| 2026-11-23 | SDL3 `release-3.4.20` (`f00dc919`) as shallow submodule `third_party/SDL`, built from the root CMake (Linux static, Android `libSDL3.so`, no SDL test library); `host_sdl_test` checks the version and starts the event subsystem; six ADR 0007 exceptions in `exceptions.json`; host CI installs SDL's Linux build packages (#33); the Android job fetches submodules after the Gradle wrapper check (SDL's wrapper JAR matches no release), CI adds `libxtst-dev`, after `/code-review` and Codex review | [#63](https://github.com/RuqoomTech/Anqa/pull/63) (merged) |
| 2026-11-23 | Headless video: `anqa_host_video_start_headless`/`_stop`/`_info`/`_read_frame` in `anqa_host.h`; Vulkan loader opened at run time, 1.1 instance and device on the first GPU with a graphics queue, validation layer in debug builds with errors counted; `video_configure`/`begin_frame`/`end_frame`/`queue_submit` real, each frame copied back at `end_frame`; `host_video_test` draws colour bars with clear rectangles through `phal_api` only, checks every pixel and, on lavapipe, the first golden hash (FNV-1a 64, `tools/golden/offscreen_pattern.txt`); host CI installs lavapipe and the validation layer and requires both (#34) | [#64](https://github.com/RuqoomTech/Anqa/pull/64) (open) |

## Next up
Phase 1 issues in order (task N = issue #(19+N)); see the [milestone](https://github.com/RuqoomTech/Anqa/milestone/2).
1. #35 to #39: window/swapchain, audio, input, anqa_run, test plugin.
2. #40 to #46: Android native build, Vulkan, test plugin on device, frame stats, touch overlay, gamepad, SAF import (need the S26 Ultra).

## Blockers
- #29's on-device check (fiber test via adb on the S26 Ultra) waits for the phone tasks (#40 onward); `host_fiber_test` already builds in the android-arm64 preset.
- #40 onward needs the S26 Ultra connected with USB debugging; #45 also needs a Bluetooth controller.

## Notes for the next session
- The dev machine is Windows with CMake 4.3, Ninja, MSYS2 Clang and Python 3, plus WSL2 Ubuntu 24.04 (Clang 18.1.3, CMake 3.28, Ninja 1.11, Python 3.12, libvulkan-dev; same Clang as CI).
- Installed 2026-11-19 (owner approved, Android SDK License accepted): Temurin JDK 17.0.21; Android SDK at `%LOCALAPPDATA%\Android\Sdk` with cmdline-tools 23.0, platform-tools, `platforms;android-36`, `build-tools;37.0.0`, NDK 30.0.16248370. User env vars JAVA_HOME, ANDROID_HOME, ANDROID_NDK_HOME are set (open a new shell to pick them up).
- cmdline-tools 23 deprecates `sdkmanager`; use `android --sdk=<path> sdk install <pkg/version>` (paths use `/`, e.g. `ndk/30.0.16248370`).
- `linux-debug` only runs on Linux (preset condition, #25). From Windows, run it in WSL on this same checkout:
  `wsl -d Ubuntu-24.04 -- bash -lc 'cd /mnt/c/Users/Dell/Documents/GitHub/anqa && cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug'`.
  `build/linux-debug` now belongs to WSL; Windows keeps using `build/android-arm64`. The MSYS2 Vulkan headers are no longer needed for the host build.
- `android-arm64` builds locally (arm64 ELF for Android 29, NDK r30).
- The logcat path of `phal log` (#26) only compiles and links in CI; it is first checked on the S26 Ultra in #42.
- AGP 9.5.1 auto-installed `build-tools;36.0.0` (its default); 37.0.0 is unused for now.
- AGP 9 compiles Kotlin itself: don't add the `org.jetbrains.kotlin.android` plugin. Kotlin compiles in-process (`gradle.properties`) because the Kotlin daemon can't connect on this box.
- Run Gradle with `JAVA_HOME` and `ANDROID_HOME` set (new shells have them; older ones may not).
- CI: `host.yml` (Host build and tests, Host aarch64 tests (qemu), License audit) and `android.yml` (Android build). Actions are SHA-pinned; prefer releases at least two weeks old. The Android job uploads `launcher-debug-apk`.
- Reviewers: Codex (automatic on every PR) plus Claude's local `/code-review` before each merge (CLAUDE.md Workflow). Owner chose this over a Claude GitHub Action on 2026-11-19.
- The license audit scans whole dependency trees, so xboxrecomp (Phase 2) will fail on `src/apu/` and `src/nv2a/nv2a_regs.h` until a never-built exclusion list is added to `run.py`.
- CMake finds a native Windows Python 3.12 for ctest; the shell's `python3` is MSYS2 3.14. Tests pass on both.
- Cheap Agent (code worker) has no consent for this repo; the owner chose to have Claude write code directly.
- JUnit is EPL: allowed as test-only under the build-only rule (ADR 0009). #44 adds the first JVM test, the APK check for test classes and Gradle dependency verification.
- SDL's six audit exceptions (hidapi tri-license files, `test/COPYING`, the two BSL-1.0 CMake helpers) are in `tools/license_audit/exceptions.json` (#33). Updating SDL: re-run the audit, recheck ADR 0007's table. SDL's `android-project/gradle/wrapper/gradle-wrapper.jar` matches no Gradle release; nothing runs it, and `android.yml` fetches submodules only after setup-gradle has checked our own wrapper.
- Video (#34): `host_video_test` skips (exit 77) without a Vulkan loader or device, as in the aarch64 qemu job; `ANQA_REQUIRE_VULKAN=1` (host CI's Test step) turns that into a failure and also requires lavapipe and the validation layer. CTest picks lavapipe with `VK_LOADER_DRIVERS_SELECT=*lvp*`. Local WSL has lavapipe (Mesa 25.2.8) and `vulkan-validationlayers` 1.3.275 (installed 2026-11-23, owner approved). The pattern uses only 0 and 1 colour values, so the golden hash shouldn't move with Mesa updates; a re-record still needs its own PR (ADR 0008). `end_frame` waits for the GPU while headless; #35 replaces that with the present. Validation errors count since process start, so errors during `anqa_host_video_stop` show at the next start.
- #40 runs `host_sdl_test` on the phone: push `libSDL3.so` with it and set `LD_LIBRARY_PATH` (its RUNPATH is the build machine's). SDL on Android may need its Java side (`SDLActivity`) before `SDL_Init`; if the bare test fails there, run SDL's checks inside the launcher instead.
- Local WSL has none of SDL's Linux build packages, and SDL refuses to configure without X11 or Wayland, so configure locally with `cmake --preset linux-debug -DSDL_UNIX_CONSOLE_BUILD=ON` (no windows). Host CI installs the packages and builds the full SDL. #35 (window) needs them locally: ask the owner before installing (2026-11-23). `linux-aarch64` sets `SDL_UNIX_CONSOLE_BUILD=ON` in its preset; it only runs unit tests.
- Codex reviews every PR automatically (chatgpt-codex-connector). Read its inline comments before merging: `gh api repos/RuqoomTech/Anqa/pulls/<N>/comments`.
- Windows doesn't record the executable bit: new shell scripts need `git update-index --chmod=+x <file>`.
- Local Vulkan headers: MSYS2 `mingw-w64-ucrt-x86_64-vulkan-headers` (installed 2026-11-19, header 357). NDK r30 has header 335, Ubuntu 24.04 has 1.3.275. phal.h uses Vulkan 1.1 types only.
- ABI v1 rules live in the header comments of `phal.h`; the layout asserts in `host/tests/abi_test.c` fail on any accidental change.
- Host CI on ubuntu-24.04 uses the image's CMake 3.31.6, Clang 18.1.3 and Ninja 1.13.2 (nothing installed).
