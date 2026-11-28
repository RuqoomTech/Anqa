# 0018: Public repo, no legal review gate

- Status: Accepted
- Date: 2026-11-28

## Context
GitHub refused to start any CI job on the private repo ("recent account payments have
failed or your spending limit needs to be increased"), so no PR could get a green check.
Public repos run GitHub's standard runners for free. Several documents also made a legal
review a condition for a public release (PLAN.md, ADR 0005, ADR 0012).

## Decision
- **The repo is public** (owner, 2026-11-28): github.com/RuqoomTech/Anqa, its code and its
  history. The app's code is public.
- **No legal review gate** (owner, 2026-11-28): no release, store submission or public step
  waits for legal counsel or a legal review. This replaces those conditions in PLAN.md,
  ADR 0005 and ADR 0012; Redump's datfile (ADR 0012) stays in the repo as it is.
- Unchanged: the clean-room and license rules (ADRs 0001 and 0010), no game assets, discs,
  BIOS or firmware in the repo or a pack, no Sony or Microsoft branding, and generated game
  code only in games-private.

## License (for any new dependency)
None: no new dependency.

## Consequences
- CI runs on every PR again.
- Everything committed is world-readable at once: the rules above about dumps, BIOS and
  generated game code matter more, not less.
