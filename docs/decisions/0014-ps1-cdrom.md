# 0014: PS1 CD-ROM controller

- Status: Accepted
- Date: 2026-11-26

## Context
#87 adds the PS1's CD-ROM controller, from psx-spx "CDROM Drive": the four ports at
1F801800h-1F801803h behind a bank register, the parameter and response FIFOs, INT1-INT5 with
their enable mask (IRQ 2), the commands, and the sector buffer read through 1F801802h or DMA
channel 3. Sectors come from the CUE/BIN reader (#81). With it the BIOS boots a disc's EXE.

## Decision
- **One device, `runtimes/ps1/hw/cdrom.{h,cpp}`**, in `anqa_ps1_system`. It keeps three events
  (a command's first response, its second, the next sector) and tells `System::run_until`
  when the next one is due. An INT is delivered only after the last one has been acknowledged
  and a short gap (`kAfterAck`, 2000 cycles) has passed. So a command, a second response or
  a sector waits for the acknowledge and is never lost.
- **Timings are psx-spx's averages**, in CPU cycles:
  - first response: C4E1h with the motor on, 5CF4h with it off; 13CCEh for Init;
  - GetID's second response: 4A00h after the first;
  - Pause's second response: 21181Ch at single speed, 10BD93h at double speed, 1DF2h if
    already paused;
  - sectors: 451584 cycles apart (33.8688 MHz / 75), half that at double speed.
  - psx-spx has no seek or spin-up time ("still unknown"). Seeks, spinning up (a read, Play
    or seek after Stop turns the motor on) and the second responses of Init, MotorOn and Stop
    take a fixed 100000 cycles.
- **The drive is the earliest retail one, vC0:** Test 20h answers 94h,11h,18h,C0h. ReadTOC
  (from vC1 on) answers as an unknown command.
- **GetID** answers a data disc as licensed with the region string `53h 43h 45h 41h`. These
  are protocol bytes the BIOS checks. They live only as hex bytes in the runtime, never in app
  strings, assets or store text (proposed in the #87 plan, which the owner approved on
  2026-11-26; the owner didn't single out this point). The region is
  America (NTSC-U), the owner's SCPH1001 console. An audio-only disc and no disc answer
  INT5 as psx-spx lists.
- **The disc**: the plugin opens `ps1-disc.cue` at the top of the imports root, its BINs
  beside it, through phal. It streams one sector at a time and never loads the dump whole.
  With no CUE sheet, the drive is empty and the BIOS finds no disc. A CUE sheet that doesn't
  open fails the load. The launcher maps these names to the user's own files in their games
  folder, read in place (ADR 0019).
- The plugin logs once when the CPU runs the disc's boot EXE. That means pc is in the EXE's
  load range and the EXE's first 64 words from its entry point are in RAM (the BIOS shell runs
  from that same range before it loads the EXE). `ps1_shot --disc <cue>` prints the same,
  reading the dump in place.

## License (for any new dependency)
None: no new dependency.

## Consequences
- SCPH1001 boots Ridge Racer (USA): its EXE runs from frame 581 on Linux. The game then needs
  the GTE (#89) to draw.
- **Shortcuts**, each marked `shortcut:` in the code:
  - no CD-DA or XA-ADPCM output: Play only moves the head; XA audio sectors are
    skipped, Setfilter or not; the volume and ADPCM ports are ignored. Replaced by #90
    (ADR 0017): Play sends CD-DA and XA sectors go to the SPU, through the volume matrix;
  - no report packets during Play;
  - ReadS reads like ReadN;
  - the busy bit is always 0;
  - a command sent before the last one answered replaces it, and a read or Play drops a
    second response still due: a late Stop or Pause leaves it be, and a seek still going
    ends without its INT2, the first sector after it;
  - the lid never opens, so there is no disc swap;
  - every data disc is licensed and the region is fixed;
  - Forward, Backward, SetSession, GetQ, Reset, the unlock commands and ReadTOC answer as
    unknown commands.
