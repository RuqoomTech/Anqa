# 0019: Dumps read in place from the user's games folder

- Status: Accepted
- Date: 2026-11-28

## Context
The launcher's import (#46) copied every file the user picked into the app's private
`files/imports`, and the PS1 runtime read its BIOS and disc from there. A disc is hundreds of
MB, so each game took its size twice on the phone. Owner, 2026-11-26: "we need it to open the
disc, and stream from it, not copy it, as it waste size of the device". Owner, 2026-11-28:
the user selects one place on the phone, adds their dumps there, and the game reads from that
folder; the BIOS goes there too for now, and our own BIOS replacement comes later, so no
BIOS file will be needed (#110). The runtime already streams a disc sector by sector through
phal (ADR 0014); only where the files come from changes.

## Decision
- **One games folder.** The user picks it once with the system folder picker
  (`ACTION_OPEN_DOCUMENT_TREE`). The launcher takes a lasting read grant
  (`takePersistableUriPermission`), so it survives restarts and reboots, and releases the old
  grant when another folder replaces it. Nothing is copied. Framework APIs only (no AndroidX).
- **What is in it.** The launcher scans the folder's top level and one level of subfolders (a
  game per subfolder, or a `bios` subfolder): every `.cue` file is a game, so is every `.zip`
  that holds one (read inside the zip, never extracted: ADR 0020), and every file of exactly
  512 KiB is a BIOS. When there is one of a kind it is taken; with several, the user picks
  one from a list (Choose game, Choose BIOS). The choices are document ids in the folder, kept
  in `SharedPreferences`. Disc formats other than CUE/BIN (ISO and others) come with the
  runtimes that read them.
- **Names.** The PS1 runtime is unchanged: it still opens `ps1-bios.bin`, `ps1-disc.cue` and
  the CUE sheet's `FILE` names in the imports root, through phal. The launcher's `DumpFiles`
  maps the two fixed names to the chosen BIOS and CUE sheet, and any other name to the file of
  that name beside the CUE sheet: the exact name, else the only one that matches ignoring case
  (CUE sheets made on Windows often differ in case). A name with a `/` is not found (a
  `shortcut:` in the code).
- **The host.** `anqa_host_set_root_opener(root, fn, user)` (`anqa_host.h`, not part of the
  plugin ABI, so `phal.h` and ADR 0002 are unchanged) makes a read-only root whose files come
  from a callback that returns an open fd. phal checks the path first, as for any root, and
  refuses an fd that isn't a regular file open for reading (a pipe, which some cloud providers
  give, is `PHAL_ERR_DENIED`). `dir_list` on such a root is `PHAL_ERR_UNSUPPORTED`.
  `anqa_host_set_root` and the opener replace each other.
- **Android.** `host/android/main.cpp` sets the imports root's opener to a JNI call into
  `DumpFiles.open`, which opens the document with `openFileDescriptor(uri, "r")` and hands its
  fd to the host (`detachFd`), with where the entry is for a zipped game. The class is looked up on SDL's main thread; other threads are
  attached by `SDL_GetAndroidJNIEnv`. Paths cross as UTF-8 bytes, not `NewStringUTF`.
- **Lost access.** The launcher checks the folder and both choices each time it is shown. A
  folder whose grant is gone is forgotten, with a message to choose it again; a game or BIOS
  no longer in the folder is forgotten too, with a message. At run time a revoked grant reaches
  the runtime as `PHAL_ERR_DENIED` and a missing file as `PHAL_ERR_NOT_FOUND`, which it
  already handles: no CUE sheet is an empty drive, a CUE sheet that doesn't open fails the load.
- **The copy-import goes**, with `ImportCopy` and its tests. The app no longer reads
  `files/imports`; files already there stay until the app's data is cleared. Saves stay in
  `files/saves`.
- **Never in the app:** a BIOS. It is the console maker's code; the app reads the user's own
  until our replacement exists (PLAN.md Phase 2).

## License (for any new dependency)
None: no new dependency.

## Consequences
- A game costs no app storage, and the user manages the files with any file manager.
- Only document providers that give a seekable local file work (the phone's storage and its
  memory card). A cloud folder is refused at open time.
- Scanning runs on the UI thread (a `shortcut:`): fine for a folder of a few dozen games; a
  large library wants a background scan, with the Phase 3 catalog.
- The launcher knows the PS1 runtime's two fixed names. Game packs (Phase 3b) will name a
  game's files from its manifest instead.
