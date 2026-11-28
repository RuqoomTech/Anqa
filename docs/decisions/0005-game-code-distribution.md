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
- Generated code may live in this public repo and its CI, or in games-private (ADR 0018).
- Tester builds bundle packs in the APK; the store build uses Play Feature Delivery.
- On-device generation stays a ready fallback if ever needed.

## Consequences
Simplest user experience. No legal review is required before a public release (ADR 0018).
