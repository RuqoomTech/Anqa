# Architecture

Five layers. The launcher and host layer are written once. Each console adds one
runtime plugin, and each game adds one game pack, so adding a console never touches
the launcher.

| Layer | Language | Owns | Source |
| --- | --- | --- | --- |
| 1. Launcher | Kotlin, Jetpack Compose | Library, dump import and hash check, catalog, settings, updates, later ads and billing | Ours |
| 2. Host layer | C++20, Android NDK | Vulkan device, audio, input, files, threads and fibers, saves, timing. C API `phal_*` | Ours, on SDL3 (zlib) |
| 3. Console runtimes | C/C++ | Kernel or BIOS replacement, GPU to Vulkan, sound chip, disc and I/O. One `.so` per console | Original Xbox: ported from xboxrecomp (MIT parts). Others: ours |
| 4. Game packs | Generated C/C++ | Recompiled game code, patches, manifest, controls. One pack per game | Built by our private CI; assets always from the user's dump |
| 5. Recompilers | C++ | Decode, analyse, emit C; clang builds for arm64 | Xbox 360: XenonRecomp, XenosRecomp (MIT). Xbox: xboxrecomp (MIT). PS1/PS2/PS3: ours |

## Runtime plugin interface (stable C ABI)

```c
typedef struct phal_api phal_api;        // video, audio, input, files, threads
typedef struct rt_manifest rt_manifest;  // parsed game manifest

typedef struct {
  uint32_t    abi_version;
  const char* platform_id;               // "xbox", "x360", "ps1", "ps2", "ps3"
  int  (*init)(const phal_api* host);
  int  (*load)(const rt_manifest* m, const char* module_path);
  int  (*run_frame)(void);
  int  (*save_state)(void* buf, size_t* size);
  int  (*load_state)(const void* buf, size_t size);
  void (*shutdown)(void);
} rt_plugin;

rt_plugin* rt_get_plugin(void);          // exported by every runtime .so
```

The loader loads a runtime or game module from any path and never assumes where it came
from: bundled in the APK, Play Feature Delivery, or on-device generation.

## Game manifest

Same format for every console. Template: `manifests/_template.toml`.

## Rules across consoles

- **Graphics.** Vulkan 1.1 baseline (Android 10+, arm64-v8a). Runtimes translate their
  console's GPU to the host's Vulkan layer, never to the driver directly.
- **Byte order.** PS3 and Xbox 360 are big-endian. Swapping lives in their runtimes and
  generated code, never in the host layer.
- **Threads.** The host offers threads and fibers from day one. bionic has no
  `swapcontext`, so fibers use our own AArch64 context switch.
- **SIMD.** x86 SSE and PowerPC VMX map to NEON through SIMD Everywhere (MIT).
- **Delivery.** Tester builds bundle every runtime and game pack in one APK. The store
  build uses Play Feature Delivery.

## Repo layout

```
anqa/
  CLAUDE.md
  docs/            PLAN.md, architecture.md, decisions/
  launcher/        Kotlin app (Gradle)
  host/            phal_* C API, Vulkan, audio, input, fs, fibers
  runtimes/        xbox/ x360/ ps1/ ps2/ ps3/
  recompilers/     ps1/ ps2/ ps3/
  third_party/     submodules: xboxrecomp, XenonRecomp, XenosRecomp, SDL3, SIMDe
  manifests/       one manifest per supported game (no game data)
  branding/        icon sources and Android icon resources
  testers/         tester agreement, dumping guide, bug template
  tools/           license_audit/, golden/, hash_dump.py
  .github/workflows/
games-private/     separate private repo: configs, seeds, generated code
```
