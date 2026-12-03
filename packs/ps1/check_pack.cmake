# A game pack's module against the interpreter (#92):
#   cmake -DSHOT=<ps1_shot> -DMODULE=<libanqa_pack_<id>.so> -DCUE=<dump.cue> -DBIOS=<bios.bin>
#         -DFRAMES=<n> -DWORK=<dir> -P check_pack.cmake
# Runs the dump FRAMES frames both ways, Start held for 10 frames at frame 700 (after boot, so
# the pad and its IRQs are in both runs); the frames must hash the same, and the module must
# have run. Without a dump or BIOS (CI), says it's skipped. Reads the dump in place; the frames
# it writes to WORK stay local.
cmake_minimum_required(VERSION 3.16)

if(FRAMES LESS 710)
  message(FATAL_ERROR "ps1 pack test: FRAMES ${FRAMES} ends before the Start press (frames 700-710)")
endif()

if(NOT CUE OR NOT BIOS OR NOT EXISTS "${CUE}" OR NOT EXISTS "${BIOS}")
  message("ps1 pack test: skipped (set ANQA_<ID>_CUE and ANQA_PS1_BIOS to a dump and a BIOS)")
  return()
endif()
file(MAKE_DIRECTORY ${WORK})

function(shot out_hash out_cycles)
  execute_process(COMMAND ${SHOT} --disc ${CUE} --press 700:0008 --press 710:0 ${ARGN} ${BIOS} ${FRAMES} ${WORK}/frame.ppm
    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(NOT code EQUAL 0 OR NOT out MATCHES "hash ([0-9a-f]+)")
    message(FATAL_ERROR "ps1_shot ${ARGN} failed (${code}):\n${out}")
  endif()
  set(${out_hash} ${CMAKE_MATCH_1} PARENT_SCOPE)
  string(REGEX MATCH "recompiled code ran ([0-9]+) of" _ "${out}")
  set(${out_cycles} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

shot(interpreted unused)
shot(recompiled cycles --module ${MODULE})
message("interpreted ${interpreted}, recompiled ${recompiled}, ${cycles} cycles recompiled")
if(NOT interpreted STREQUAL recompiled)
  message(FATAL_ERROR "the pack's frame ${recompiled} differs from the interpreter's ${interpreted}")
endif()
if(NOT cycles OR cycles EQUAL 0)
  message(FATAL_ERROR "the pack's module ran no code")
endif()
