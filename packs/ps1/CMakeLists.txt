# PS1 game packs' modules (#92, ADR 0021): each game's recompiled code, made from the owner's
# dump by tools/ps1_pack/make.py and committed (ADR 0018), built as libanqa_pack_<id>.so. A
# pack holds code and its manifest (manifests/<id>.toml) only, never game data.
function(anqa_ps1_pack id)
  anqa_ps1_module(anqa_pack_${id} ${CMAKE_CURRENT_SOURCE_DIR}/${id}/module.c)

  # The pack against the interpreter on the owner's dump, read in place: the same frame after
  # FRAMES. Local only: CI has no dump, and the test says it's skipped.
  if(NOT CMAKE_CROSSCOMPILING AND NOT ANDROID)
    string(TOUPPER ${id} var)
    string(REPLACE "-" "_" var ${var})
    set(ANQA_${var}_CUE "" CACHE FILEPATH "The ${id} dump's CUE sheet, for the ps1_pack_${id} test")
    set(cue "${ANQA_${var}_CUE}")
    add_test(NAME ps1_pack_${id}
      COMMAND ${CMAKE_COMMAND} -DSHOT=$<TARGET_FILE:ps1_shot> -DMODULE=$<TARGET_FILE:anqa_pack_${id}>
        "-DCUE=${cue}" "-DBIOS=${ANQA_PS1_BIOS}" -DFRAMES=${ARGN} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${id}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_pack.cmake)
    set_tests_properties(ps1_pack_${id} PROPERTIES TIMEOUT 1200 SKIP_REGULAR_EXPRESSION "ps1 pack test: skipped")
  endif()
endfunction()

set(ANQA_PS1_BIOS "" CACHE FILEPATH "A PS1 BIOS dump (the user's own), for the ps1_pack_* tests")

anqa_ps1_pack(ridge-racer-ntsc-u 900)  # boots at frame 582
