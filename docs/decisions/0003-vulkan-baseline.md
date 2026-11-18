# 0003: Vulkan 1.1 baseline

- Status: Proposed
- Date: 2026-11-18

## Context
Xbox 360 and PS3 GPU translation realistically needs Vulkan. Android 10+ on arm64
devices broadly supports Vulkan 1.1.

## Decision
- Minimum: Android 10 (API 29), arm64-v8a, Vulkan 1.1.
- Every runtime renders through the host's Vulkan layer.
- An OpenGL ES fallback is not planned; revisit for low-end phones on PS1 only.
- Debug builds enable Vulkan validation layers.

## Consequences
Low-end and older phones are excluded. Per-driver workarounds live in the host layer.
