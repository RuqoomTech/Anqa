# Dumping your own discs (outline, verify every step before sharing with testers)

Anqa never provides game data. Each tester makes their own dump from a disc they own.

## PS1 (first, Ridge Racer)
- A normal PC CD drive can usually read PS1 discs to CUE/BIN. Keep every track: many
  games, Ridge Racer among them, play their music from CD audio tracks.
- At first Anqa also needs a dump of your own console's BIOS. Steps to be written in
  Phase 2.
- Run `python3 tools/hash_dump.py <file>` or let Anqa check it on import.

## Original Xbox (later)
- Most PC DVD drives cannot read original Xbox discs directly.
- Common routes: an Xbox console that can copy the disc to its hard drive and transfer
  it to a PC, or a PC DVD drive with firmware that can read Xbox discs.
- Convert the result to XISO with extract-xiso (check its license before recommending it).

## Xbox 360, PS2, PS3 (later)
- To be written in their phases.

## What testers send us
- Never the dump. Only the hash if asked, and bug reports.

---

# نسخ أقراصك الخاصة (مخطط أولي، تحقق من كل خطوة قبل مشاركتها)

لا توفر عنقاء أي بيانات ألعاب. كل مختبِر ينسخ لعبته من قرص يملكه. الخطوات التفصيلية تُضاف
لكل جهاز في مرحلته.
