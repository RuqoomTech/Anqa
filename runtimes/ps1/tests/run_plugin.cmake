# The PS1 runtime through the plugin loader and anqa_run (#83):
#   cmake -DANQA_RUN=<anqa_run> -DPLUGIN=<libanqa_runtime_ps1.so> -DWORK=<dir>
#         [-DEMULATOR=<command|args>] [-DROM=<rom.bin> -DGOLDEN=<file> [-DMODULE=<module.so>] | -DCARD_ROM=<rom.bin>]
#         -P run_plugin.cmake
# EMULATOR runs a cross-built anqa_run (qemu), its arguments separated by "|".
# Imports roots made here: a 512 KiB stand-in BIOS (filler bytes, never a dump), one of the
# wrong size, none, and the stand-in with a filler disc, a CUE sheet without its BIN, or one that won't open. With ROM, only that ROM (#86: our own GPU test ROM, never a
# dump) as the BIOS, its last frame checked against GOLDEN. With CARD_ROM (#88: our own
# memory card ROM), its card file across two runs with --saves. Skipped without a Vulkan device
# unless ANQA_REQUIRE_VULKAN=1.
cmake_minimum_required(VERSION 3.16)

file(REMOVE_RECURSE ${WORK})
if(DEFINED ROM)
  file(MAKE_DIRECTORY ${WORK}/rom)
  file(COPY_FILE ${ROM} ${WORK}/rom/ps1-bios.bin)
endif()
file(MAKE_DIRECTORY ${WORK}/good ${WORK}/short ${WORK}/none ${WORK}/disc ${WORK}/nobin ${WORK}/link)
string(REPEAT "A" 524288 bios)
file(WRITE ${WORK}/good/ps1-bios.bin "${bios}")
# #87: a disc beside the stand-in BIOS, its one data track 20 sectors of filler bytes (no file
# system, so no boot EXE); and a CUE sheet whose BIN is missing.
file(WRITE ${WORK}/disc/ps1-bios.bin "${bios}")
file(WRITE ${WORK}/nobin/ps1-bios.bin "${bios}")
file(WRITE ${WORK}/link/ps1-bios.bin "${bios}")
file(WRITE ${WORK}/disc/ps1-disc.cue "FILE \"track 1.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")
file(WRITE ${WORK}/nobin/ps1-disc.cue "FILE \"missing.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")
# A CUE sheet that's there but won't open: a link out of the imports root, which the host refuses.
file(CREATE_LINK ${WORK}/disc/ps1-disc.cue ${WORK}/link/ps1-disc.cue SYMBOLIC)
string(REPEAT "A" 47040 track)
file(WRITE "${WORK}/disc/track 1.bin" "${track}")
string(REPEAT "A" 1000 bios)
file(WRITE ${WORK}/short/ps1-bios.bin "${bios}")

# Runs two host frames on the imports root `dir`; fails unless the exit code is `want` and the
# output matches each of the regular expressions after it.
function(check dir want)
  string(REPLACE "|" ";" emulator "${EMULATOR}")
  execute_process(COMMAND ${emulator} ${ANQA_RUN} --headless --frames 2 --imports ${WORK}/${dir} ${extra} ${PLUGIN}
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE out)
  string(FIND "${out}" "libanqa_runtime_ps1.so: platform ps1, ABI v1" loaded)
  if(loaded EQUAL -1)
    message(FATAL_ERROR "${dir}: the loader didn't report the ps1 plugin:\n${out}")
  endif()
  if(code EQUAL 4)  # video can't start
    if("$ENV{ANQA_REQUIRE_VULKAN}" STREQUAL "1")
      message(FATAL_ERROR "${dir}: no Vulkan device:\n${out}")
    endif()
    message("ps1 plugin test: skipped (no Vulkan device)")
    return()
  endif()
  if(NOT code EQUAL want)
    message(FATAL_ERROR "${dir}: exit ${code} (want ${want}):\n${out}")
  endif()
  foreach(text ${ARGN})  # regular expressions, which can't hold ";" (it would split them)
    if(NOT out MATCHES "${text}")
      message(FATAL_ERROR "${dir}: looking for \"${text}\" in:\n${out}")
    endif()
    set(match1 "${CMAKE_MATCH_1}" PARENT_SCOPE)  # the last text's groups, for the caller
    set(match2 "${CMAKE_MATCH_2}" PARENT_SCOPE)
  endforeach()
endfunction()

if(DEFINED CARD_ROM)
  # #88: the ROM (sio_rom.S) adds 1 to each byte of the card's sector 100. The first run
  # creates a formatted card file (01h there), the second loads it (02h).
  file(MAKE_DIRECTORY ${WORK}/card ${WORK}/saves ${WORK}/odd)
  file(COPY_FILE ${CARD_ROM} ${WORK}/card/ps1-bios.bin)
  set(card ${WORK}/saves/memcard1.mcd)
  set(extra --saves ${WORK}/saves)
  check(card 0 "ps1: memory card (memcard1.mcd) created")
  if(NOT DEFINED match1)  # skipped
    return()
  endif()
  check(card 0 "ps1: memory card memcard1.mcd loaded")
  file(SIZE ${card} size)
  file(READ ${card} header LIMIT 2 HEX)
  file(READ ${card} sector OFFSET 12800 LIMIT 128 HEX)
  string(REPEAT "02" 128 want)
  if(NOT size EQUAL 131072 OR NOT header STREQUAL "4d43" OR NOT sector STREQUAL want)
    message(FATAL_ERROR "card: ${size} bytes, header ${header}, sector 100:\n${sector}")
  endif()
  # A file of another size is left alone; without a saves root the card isn't kept.
  string(REPEAT "A" 1000 odd)
  file(WRITE ${WORK}/odd/memcard1.mcd "${odd}")
  set(extra --saves ${WORK}/odd)
  check(card 0 "ps1: memcard1.mcd is 1000 bytes, not 131072: left alone, slot 1 is empty")
  file(SIZE ${WORK}/odd/memcard1.mcd size)
  if(NOT size EQUAL 1000)
    message(FATAL_ERROR "odd: the card file was changed to ${size} bytes")
  endif()
  set(extra)
  check(card 0 "ps1: can't open memcard1.mcd in the saves root \\(error -?[0-9]+\\): the memory card won't be kept")
  return()
endif()

if(DEFINED ROM)
  # The ROM draws in its first few hundred cycles, so both frames show it; the second one is
  # hashed. anqa_run compares it on lavapipe only (exit 6 if it differs).
  set(extra --golden ${GOLDEN})
  check(rom 0 "ps1: BIOS loaded from ps1-bios.bin" "GPU got 15 GP0 words and 4 GP1 commands")
  if(DEFINED MODULE)
    # #91: a game module loads beside it (a test program's, so the ROM never runs its code) and
    # the frame is the same; a file that isn't a module fails the load.
    set(extra --golden ${GOLDEN} --module ${MODULE})
    check(rom 0 "ps1: game module [^ ]*: [1-9][0-9]* functions"
      "ps1: recompiled code ran 0 of them" "GPU got 15 GP0 words and 4 GP1 commands")
    set(extra --module ${ROM})
    check(rom 5 "ps1: game module [^ ]*gpu_rom.bin: ")
  endif()
  return()
endif()

# The stand-in's words (41414141h) are all reserved instructions: each one an exception to the
# BIOS ROM's vector, where there are more of them. The first host frame runs half a PS1
# frame's cycles and the second those due by the host clock (2 frames' worth at most), so 0
# to 2 VBlanks; ps1_system_test checks exact counts.
check(good 0 "ps1: BIOS loaded from ps1-bios.bin" "ps1: no disc \\(a dump's CUE sheet goes in imports as ps1-disc.cue\\)"
  "ps1: [0-2] frames, CPU ran ([0-9]+) instructions and ([0-9]+) exceptions, ending at pc 0xbfc00180, GPU got 0 GP0 words and 0 GP1 commands")
if(DEFINED match1 AND (NOT match1 STREQUAL match2 OR match1 LESS 283101))  # unset when skipped
  message(FATAL_ERROR "good: want as many exceptions as instructions, half a frame's worth at least: ${match1}, ${match2}")
endif()
# #90: the SPU's samples reach phal audio (SDL's dummy driver, headless): one frame per 768
# cycles, so half a PS1 frame's worth (283101 cycles) at least.
check(good 0 "ps1: ([0-9]+) audio frames queued")
if(DEFINED match1 AND match1 LESS 368)
  message(FATAL_ERROR "good: ${match1} audio frames queued, want 368 at least")
endif()
check(short 5"ps1: ps1-bios.bin: BIOS is 1000 bytes, not 524288")
check(none 5 "ps1: no BIOS: import your console's BIOS dump as ps1-bios.bin")
check(disc 0 "ps1: disc ps1-disc.cue: 1 tracks, no boot EXE \\(ISO9660: LBA 16: no data sector sync pattern\\)")
check(nobin 5 "ps1: ps1-disc.cue: missing.bin: can't open \\(error -2\\)")
check(link 5 "ps1: ps1-disc.cue: can't open \\(error -[0-9]+\\)")
