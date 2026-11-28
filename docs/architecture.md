# Architecture

Five layers. The launcher and host layer are written once. Each console adds one
runtime plugin, and each game adds one game pack, so adding a console never touches
the launcher.

| Layer | Language | Owns | Source |
| --- | --- | --- | --- |
| 1. Launcher | Kotlin, Jetpack Compose | Library, dump import and hash check, catalog, settings, updates, later ads and billing | Ours |
| 2. Host layer | C++20, Android NDK | Vulkan device, audio, input, files, threads and fibers, saves, timing. C API `phal_*` | Ours, on SDL3 (zlib) |
| 3. Console runtimes | C/C++ | Kernel or BIOS replacement, GPU to Vulkan, sound chip, disc and I/O. One `.so` per console | Ours (ADR 0010). PS1 first: interpreter, hardware, user's BIOS (ADR 0011) |
| 4. Game packs | Generated C/C++ | Recompiled game code, patches, manifest, controls. One pack per game | Built by our CI; assets always from the user's dump |
| 5. Recompilers | C++ | Decode, analyse, emit C; clang builds for arm64 | Ours for every console (ADR 0010). PS1 first |

## Runtime plugin interface (stable C ABI)

The ABI (version 1) is defined in two headers, which are the reference:

- [`host/include/rt_plugin.h`](../host/include/rt_plugin.h): every runtime `.so` exports
  `const rt_plugin* rt_get_plugin(void)`. The host calls `init`, `load`, `run_frame` once
  per frame, `save_state` / `load_state` between frames, and `shutdown`.
- [`host/include/phal.h`](../host/include/phal.h): the `phal_api` table the host passes to
  `init`: logging, time, files (by root: data, imports, saves, cache), threads with core
  hints, fibers, Vulkan (the plugin renders into a host-owned frame image; the host
  presents), audio (float32 push) and input (virtual pads with positional button names).

Both start with `abi_version` and `size`. The loader refuses a different `abi_version`.
New members are appended without a version bump; a plugin checks for them with `PHAL_HAS`.

The loader loads a runtime or game module from any path and never assumes where it came
from: bundled in the APK, Play Feature Delivery, or on-device generation.

The loader is `anqa_plugin_open` / `anqa_plugin_close` in
[`host/include/anqa_host.h`](../host/include/anqa_host.h): it loads with every symbol
resolved, and refuses a wrong ABI version, a missing `rt_get_plugin` or a bad table with
a message naming the file.

## Game manifest

Same format for every console. Template: `manifests/_template.toml`.

## Rules across consoles

- **Graphics.** Vulkan 1.1 baseline (Android 10+, arm64-v8a). Runtimes translate their
  console's GPU to the host's Vulkan layer, never to the driver directly.
- **Byte order.** PS3 and Xbox 360 are big-endian. Swapping lives in their runtimes and
  generated code, never in the host layer.
- **Threads.** The host offers threads and fibers from day one. bionic has no
  `swapcontext`, so fibers use our own AArch64 context switch.
- **SIMD.** x86 SSE and PowerPC VMX map to NEON; how (SIMD Everywhere, MIT, or our own) is
  decided in that console's ADR. PS1 has no SIMD.
- **Missed code.** A game module covers the code its recompiler found. A jump to anything
  else runs in the runtime's own interpreter and is logged for the next pack build
  (ADR 0011). BIOS code always runs in the interpreter and never enters a pack. Code that
  changed since it was recompiled runs there too: a module's functions carry the hash of the
  words they came from (PS1: ADR 0021).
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
  recompilers/     ps1/ (first), later ps2/ ps3/ x360/ xbox/
  third_party/     submodules: SDL3 (host layer only; no console code, ADR 0010)
  manifests/       one manifest per supported game (no game data)
  branding/        icon sources and Android icon resources
  testers/         tester agreement, dumping guide, bug template
  tools/           license_audit/, golden/, hash_dump.py
  .github/workflows/
games-private/     optional separate repo: configs, seeds, generated code (ADR 0018)
```
