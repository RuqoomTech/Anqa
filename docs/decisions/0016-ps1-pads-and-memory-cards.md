# 0016: PS1 pads and memory cards: host input on port 1, a raw card file in SAVES

- Status: Accepted
- Date: 2026-11-26

## Context
#88 adds SIO0, the PS1's controller and memory card port, from psx-spx "Controllers and
Memory Cards". Two choices sit outside the hardware: which host pads drive which PS1 port,
and how a memory card's 128 KiB is kept between runs. A save must survive the app being
killed (Android force-stops and crashes skip the runtime's shutdown), and a file we didn't
write must never be overwritten.

## Decision
- **Input.** Port 1 has a digital pad driven by every connected host pad together, so the
  keyboard, the touch overlay and a gamepad all play as player 1. Buttons map by position:
  the face buttons by where they sit (bottom, right, left, top), shoulders as L1/R1, a
  trigger past halfway as L2/R2, Start, Select and the D-pad as they are. Port 2 has no pad.
- **Card file.** Slot 1's card is `memcard1.mcd` at the top of the SAVES root: the card's
  131072 bytes and nothing else (the raw layout psx-spx lists for .mcd/.mcr images), so a
  user can move it to and from other tools. Slot 2 has no card.
- **New card.** With no file, the runtime writes a formatted card (the header, 15 free
  directory frames, an empty broken sector list, as psx-spx describes), so a game doesn't ask
  to format it first.
- **Writes.** Each sector a game writes goes to the file at the end of the host frame it was written
  in (one 128-byte positional write), not at shutdown, so a kill loses nothing already
  written. A failed write is logged once and tried again each frame. A new file whose first
  write fails is removed, so the next start creates it again.
- **Refusals.** A file of any size but 131072 bytes, or one that can't be read, is left
  alone and slot 1 is empty (logged as an error). Without a SAVES root the card lives in
  memory only (logged as a warning).
- **Where SAVES is.** `anqa_run --saves DIR`. The Android app uses `files/saves/<runtime>`
  until game packs (Phase 3) give each game its own directory; until then every PS1 game
  shares one card, as on a console.

## License (for any new dependency)
None: no new dependency.

## Consequences
- Card files can be exported and imported as they are (Phase 3's save backup).
- Two-player games and a second card need a port 2 mapping later (a pad per host slot, or a
  setting).
- Only the digital pad exists: games that need an analog pad or a multitap wait for one.
- Writes aren't synced to storage (phal has no fsync): a kill keeps them, a power loss right
  after a save may not. A `file_sync` in phal would close that.
- Per-game cards (Phase 3) will start empty unless the launcher copies the shared card.
