# 0005: Game code distribution

- Status: Accepted
- Date: 2026-11-18

## Context
Users are often non-technical. They should only pick their dump and play.

## Decision
- Recompiled game code ships inside the app as game packs (module, patches, manifest,
  controls). No device lock.
- Game packs never contain game assets. Every user supplies their own dump; the app
  verifies its hash and extracts assets locally.
- Generated code lives only in the private games-private repo and private CI.
- Tester builds bundle packs in the APK; the store build uses Play Feature Delivery.
- On-device generation stays a ready fallback if legal review requires it.

## Consequences
Simplest user experience. Higher legal exposure than shipping no game code; legal review
is required before any public release.
