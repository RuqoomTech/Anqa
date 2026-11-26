# 0012: PS1 game database on Redump's datfile

- Status: Accepted
- Date: 2026-11-25

## Context
Game support needs a list of PS1 releases (owner, 2026-11-25): to identify a user's dump,
to link each release to its manifest and game pack, and to track how far each one runs.
Sources checked on 2026-11-25:

| Source | Data | Terms |
| --- | --- | --- |
| Redump (redump.org) | 10,914 PS1 discs in its datfile: name, category, every file's size, CRC-32, MD5 and SHA-1; serials only on its web pages | "© 2005–2026 Redump Team", no license or permission statement |
| libretro-database | Datfiles; PS1 is a bulk import from Redump | CC-BY-SA-4.0 |
| OpenVGDB | Titles, hashes | No license stated |
| psxdatacenter | Titles, serials | No license |
| Wikipedia list of PS1 games | Titles, no serials | CC BY-SA |
| Wikidata | 2,674 PS1 game items, about 381 with a serial | Structured data CC0 |
| Emulator game databases | Titles, serials, fixes | GPL or noncommercial: forbidden (CLAUDE.md) |

Redump is the only source with every verified PS1 disc and its file hashes, and its dumps
are the ones users have: the owner's Ridge Racer (USA) dump matches Redump's cue and track 1
SHA-1.

## Decision
- **The owner chose Redump (2026-11-25).** Its PS1 datfile is kept as downloaded (header
  and version included) in `manifests/db/redump-ps1.dat`, from
  `http://redump.org/datfile/psx/` (version 2026-06-15 11-55-46, SHA-256
  `0d5cffb7feb15aa4297ccaf722c62d2b08f17eb859d6ab7890088d481bf8a18e`, the same as the .dat in
  Redump's zip; `.gitattributes` keeps its CRLF line endings). Updating it is a PR that
  replaces the file and runs the check. It sits outside `third_party/` because it is data,
  not code we build; the license audit, which needs a license file in each `third_party/`
  directory, doesn't see it.
- **This is an exception to ADR 0001's license list:** Redump publishes no license, so its
  data is used without one. Legal counsel must review it before any public release
  (PLAN.md, Open decisions), together with whether the app may ship it.
- `manifests/db/ps1.toml` is ours: one `[[game]]` per release we work on, with `id`
  (the manifest id), `title`, `region`, `redump` (the game's name in the datfile),
  optional `serials` (from SYSTEM.CNF's `BOOT` line, as `ps1_info` prints it), `status`
  (`untested`, `boots`, `playable`) and optional `notes`.
- A manifest's `[[dump]]` entries carry `file`, `size`, `sha1` and `sha256`
  (`tools/hash_dump.py` prints all of them); their files, sizes and SHA-1s must equal the
  linked Redump entry's, so every pack is pinned to a verified dump.
- `boots` and `playable` need the manifest, so every status is tied to an exact dump.
- `tools/games_db/check.py` checks all of this under ctest, using only the Python standard
  library (`tomllib` needs Python 3.11 or newer).
- Disc image archives are never a source of data or test dumps.

## License (for any new dependency)
Redump PS1 datfile, redump.org: no license published (see Decision). No code dependency.

## Consequences
- Every Redump-verified PS1 dump can be identified by its file hashes; a dump that matches no
  entry is bad or unverified, and the app can say so.
- The datfile has no serials, so a dump not in it can only be named by the serial
  `ps1_info` reads, and only if our own `ps1.toml` lists it.
- The legal question is open until counsel reviews it; removing the datfile would leave
  `ps1.toml` and the manifests' own hashes working, without the Redump cross-check.
- No Sony names reach app strings from the datfile: its header is not shown in the app.
