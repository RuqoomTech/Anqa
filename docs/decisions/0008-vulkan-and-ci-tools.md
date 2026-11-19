# 0008: Vulkan stack and CI test tools

- Status: Accepted
- Date: 2026-11-19

## Context
Phase 1 brings up Vulkan (ADR 0003: Vulkan 1.1, validation layers in debug builds) and
needs CI to test two things a stock runner can't: rendering without a GPU, and the AArch64
fiber context switch (ADR 0004) on an x86-64 machine. ADR 0001 requires the license of
every new dependency before its code lands. ADR 0006 allows build-only tools outside the
allowed list.

## Decision

| Component | Use | License | Ships? |
| --- | --- | --- | --- |
| Vulkan headers and `libvulkan.so` from the NDK | Android build; the loader is the phone's system library | Apache-2.0 OR MIT (headers); loader is part of Android | No (system library) |
| Ubuntu `libvulkan-dev` ([Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers), [Vulkan-Loader](https://github.com/KhronosGroup/Vulkan-Loader)) | Linux build and CI | Apache-2.0 OR MIT (headers), Apache-2.0 (loader) | No |
| [Vulkan-ValidationLayers](https://github.com/KhronosGroup/Vulkan-ValidationLayers) Android binaries, `vulkan-sdk-1.4.363.1` (`android-binaries-1.4.363.1.zip`, sha256 `2c17b00a95b18fd63244b27332ef86f45c9269769f798a6261ce80b869c41af4`) | `libVkLayer_khronos_validation.so` in debug APKs only | Apache-2.0 (bundled parts more permissive, per the project's LICENSE.txt) | Debug APKs only, never release |
| Ubuntu `vulkan-validationlayers` | Validation in Linux debug runs and CI | Apache-2.0 | No |
| Mesa lavapipe (Ubuntu `mesa-vulkan-drivers`) | CPU Vulkan driver for headless rendering tests and golden frame hashes in CI | MIT | No (build-only) |
| Ubuntu `g++-aarch64-linux-gnu` (glibc, libstdc++ and libgcc for aarch64) | Target libraries for the aarch64 cross build of host tests, compiled with the runner's Clang | GPL-3.0 WITH GCC-exception-3.1, glibc LGPL-2.1 | No (build-only, test binaries stay in CI) |
| Ubuntu `qemu-user` | Runs the aarch64 host tests on the x86-64 runner | GPL-2.0 | No (build-only) |

- **Headers:** we use each platform's own Vulkan headers (NDK on Android, `libvulkan-dev`
  on Linux) and write code against Vulkan 1.1 only, so a newer header on either side
  changes nothing. No Vulkan-Headers submodule.
- **Validation layers on Android:** a build step downloads the pinned zip, checks the
  SHA-256 above and unpacks the arm64-v8a layer into a debug-only `jniLibs` directory in
  `build/`. Nothing is committed to the repo. The release build type has no such source,
  and CI checks the release APK has no `libVkLayer_*` (issue #41).
- **Tester builds are release builds**, so the layer never reaches anyone outside the team.
- **aarch64 tests:** built with `--target=aarch64-linux-gnu` and `-ffixed-x18`, so the
  compiler treats x18 as reserved the way Android does and the x18 test means the same
  thing. Bionic-specific behaviour is still checked on the S26 Ultra (issue #29).
- Ubuntu packages come from the CI runner's Ubuntu release (24.04) and **float**: apt
  updates and GitHub's image refreshes can change them without a change on our side. We
  don't pin exact apt versions, because Ubuntu drops old revisions from its archive and the
  install would break. Instead:
  - CI prints the installed versions of these packages in every run;
  - the golden hash test prints the Vulkan driver name and version (lavapipe reports its
    Mesa version) when it fails;
  - a golden hash is only re-recorded in its own reviewed PR that names the old and new
    Mesa versions.
- The validation layer zip is pinned by version and hash, so it never floats.

## License (for any new dependency)
See the table. The one part that ships, the validation layer in debug APKs, is Apache-2.0,
which ADR 0001 allows. Mesa (MIT), the GNU cross toolchain and qemu run only in CI and meet
ADR 0006's build-only rule: nothing of them ships, their output carries no obligation (the
GCC runtime exception covers libgcc and libstdc++; the test binaries are never
distributed), and none of their source is in our tree.

## Consequences
- Rendering is tested in CI without a GPU, and golden frame hashes are recorded on lavapipe
  only. Hashes from phone GPUs will differ and are not compared.
- AArch64 assembly is tested on every PR, under emulation. Timing and performance numbers
  from qemu mean nothing.
- Shader compilers (glslang, shaderc, SPIRV-Tools) are not part of Phase 1, which draws with
  clear rectangles only. Adding one needs its own ADR.
- Updating the validation layer means changing the version and hash in the build and here.
