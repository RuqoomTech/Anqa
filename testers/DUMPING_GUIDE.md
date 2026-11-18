# Dumping your own discs (outline, verify every step before sharing with testers)

Anqa never provides game data. Each tester makes their own dump from a disc they own.

## Original Xbox (Burnout 3, Halo)
- Most PC DVD drives cannot read original Xbox discs directly.
- Common routes: an Xbox console that can copy the disc to its hard drive and transfer
  it to a PC, or a PC DVD drive with firmware that can read Xbox discs.
- Convert the result to XISO with extract-xiso (check its license before recommending it).
- Run `python3 tools/hash_dump.py <file>` or let Anqa check it on import.

## Xbox 360 (later)
- To be written in Phase 5.

## PS1 (later)
- To be written in Phase 4. A normal PC CD drive can usually read PS1 discs to CUE/BIN.

## What testers send us
- Never the dump. Only the hash if asked, and bug reports.

---

# نسخ أقراصك الخاصة (مخطط أولي، تحقق من كل خطوة قبل مشاركتها)

لا توفر عنقاء أي بيانات ألعاب. كل مختبِر ينسخ لعبته من قرص يملكه. الخطوات التفصيلية تُضاف
لكل جهاز في مرحلته.
