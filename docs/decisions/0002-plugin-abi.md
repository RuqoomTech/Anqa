# 0002: Runtime plugin ABI

- Status: Proposed
- Date: 2026-11-18

## Context
Five consoles, added over years, must plug into one launcher and host without rewrites.

## Decision
- Each console runtime is a shared library exporting `rt_plugin* rt_get_plugin(void)`
  (see docs/architecture.md for the struct).
- The boundary is a plain C ABI with `abi_version`; the loader refuses a mismatch.
- Runtimes reach the device only through the host's `phal_*` C API.
- The loader loads from any path and never assumes the source (APK, Play Feature
  Delivery, on-device generation).

## Consequences
Adding a console is a new plugin plus manifests. ABI changes need a version bump and an ADR.
