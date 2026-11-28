# PS1 runtime pieces (ADR 0011). The disc library (#81) is pure code shared by the runtime
# (through phal files) and the recompiler's host tools. Linux and Android.
add_library(anqa_ps1_disc STATIC disc/cue.cpp disc/disc.cpp disc/iso9660.cpp disc/boot.cpp)
target_include_directories(anqa_ps1_disc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(anqa_ps1_disc PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_ps1_disc PROPERTIES POSITION_INDEPENDENT_CODE ON)  # for the runtime .so

add_executable(ps1_disc_test tests/disc_test.cpp)
target_include_directories(ps1_disc_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_disc_test PRIVATE anqa_ps1_disc)
target_compile_options(ps1_disc_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_disc_test COMMAND ps1_disc_test)

# The CPU decoder and disassembler (#82): shared by the interpreter, the recompiler and tools.
add_library(anqa_ps1_cpu STATIC cpu/disasm.cpp)
target_include_directories(anqa_ps1_cpu PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(anqa_ps1_cpu PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_ps1_cpu PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Alone it checks the decoder; tools/ps1_testprogs adds a run with the assembled cases.
add_executable(ps1_mips_test tests/mips_test.cpp)
target_include_directories(ps1_mips_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_mips_test PRIVATE anqa_ps1_cpu)
target_compile_options(ps1_mips_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_mips_test COMMAND ps1_mips_test)

# The memory bus (#83).
add_library(anqa_ps1_mem STATIC mem/bus.cpp)
target_include_directories(anqa_ps1_mem PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(anqa_ps1_mem PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_ps1_mem PROPERTIES POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)  # nothing exported from the runtime .so

add_executable(ps1_bus_test tests/bus_test.cpp)
target_include_directories(ps1_bus_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_bus_test PRIVATE anqa_ps1_mem)
target_compile_options(ps1_bus_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_bus_test COMMAND ps1_bus_test)

# The GTE (#89), coprocessor 2: shared by the interpreter and recompiled code.
add_library(anqa_ps1_gte STATIC gte/gte.cpp)
target_link_libraries(anqa_ps1_gte PUBLIC anqa_ps1_cpu)
target_compile_options(anqa_ps1_gte PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_ps1_gte PROPERTIES POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# The CPU interpreter (#84) over the bus.
add_library(anqa_ps1_interp STATIC cpu/interp.cpp)
target_link_libraries(anqa_ps1_interp PUBLIC anqa_ps1_cpu anqa_ps1_mem anqa_ps1_gte)
target_compile_options(anqa_ps1_interp PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_ps1_interp PROPERTIES POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# The delay slots, exceptions and COP0, from raw instruction words.
add_executable(ps1_cpu_test tests/cpu_test.cpp)
target_include_directories(ps1_cpu_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_cpu_test PRIVATE anqa_ps1_interp)
target_compile_options(ps1_cpu_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_cpu_test COMMAND ps1_cpu_test)

# Every GTE command and register quirk, with values worked out from psx-spx.
add_executable(ps1_gte_test tests/gte_test.cpp)
target_include_directories(ps1_gte_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_gte_test PRIVATE anqa_ps1_interp)
target_compile_options(ps1_gte_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_gte_test COMMAND ps1_gte_test)

# The devices and the system that runs them with the CPU (#85).
add_library(anqa_ps1_system STATIC system.cpp recomp/dispatch.cpp hw/timers.cpp hw/dma.cpp hw/cdrom.cpp hw/sio.cpp hw/memcard.cpp
  hw/spu.cpp hw/xa.cpp gpu/gpu.cpp gpu/raster.cpp)
target_link_libraries(anqa_ps1_system PUBLIC anqa_ps1_interp anqa_ps1_disc)
target_compile_options(anqa_ps1_system PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_ps1_system PROPERTIES POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# Alone it checks the devices; tools/ps1_testprogs adds a run of the test programs.
add_executable(ps1_system_test tests/system_test.cpp)
target_include_directories(ps1_system_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests  # check.h
  ${CMAKE_SOURCE_DIR}/host/runner)  # golden.h
target_link_libraries(ps1_system_test PRIVATE anqa_ps1_system ${CMAKE_DL_LIBS})
target_compile_options(ps1_system_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_system_test COMMAND ps1_system_test)

# The GPU (#86): commands, rasterizer and display, checked pixel by pixel.
add_executable(ps1_gpu_test tests/gpu_test.cpp)
target_include_directories(ps1_gpu_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_gpu_test PRIVATE anqa_ps1_system)
target_compile_options(ps1_gpu_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_gpu_test COMMAND ps1_gpu_test)

# The CD-ROM controller (#87) on synthetic discs.
add_executable(ps1_cdrom_test tests/cdrom_test.cpp)
target_include_directories(ps1_cdrom_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_cdrom_test PRIVATE anqa_ps1_system)
target_compile_options(ps1_cdrom_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_cdrom_test COMMAND ps1_cdrom_test)

# The SPU and CD audio (#90): voices, envelopes, reverb, transfers, XA-ADPCM and CD-DA mixing.
add_executable(ps1_spu_test tests/spu_test.cpp)
target_include_directories(ps1_spu_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_spu_test PRIVATE anqa_ps1_system)
target_compile_options(ps1_spu_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_spu_test COMMAND ps1_spu_test)

# The pads and memory cards (#88): SIO0's ports, the protocols, IRQ 7 and the input mapping.
add_executable(ps1_pad_test tests/pad_test.cpp)
target_include_directories(ps1_pad_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests  # check.h
  ${CMAKE_SOURCE_DIR}/host/include)  # phal.h, for input.h
target_link_libraries(ps1_pad_test PRIVATE anqa_ps1_system)
target_compile_options(ps1_pad_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_pad_test COMMAND ps1_pad_test)

# The runtime itself (#83): libanqa_runtime_ps1.so, platform "ps1". Like every runtime it
# builds against host/include only and never links anqa_host.
add_library(anqa_runtime_ps1 MODULE plugin.cpp)
target_include_directories(anqa_runtime_ps1 PRIVATE ${CMAKE_SOURCE_DIR}/host/include)
target_link_libraries(anqa_runtime_ps1 PRIVATE anqa_ps1_system ${CMAKE_DL_LIBS})
target_compile_options(anqa_runtime_ps1 PRIVATE -Wall -Wextra -Werror)
set_target_properties(anqa_runtime_ps1 PROPERTIES CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)  # only rt_get_plugin (RT_EXPORT)

# A module from ps1_recomp's C (#91), as game packs (packs/ps1) and the test programs build it:
# against the guest headers only, always optimized (a debug build's -O0 would make it slower
# than the interpreter). Generated code: every function has a jump-in switch and the same
# locals, used or not.
function(anqa_ps1_module target c)
  add_library(${target} SHARED ${c})
  target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/runtimes/ps1/recomp)
  target_compile_options(${target} PRIVATE -O2 -Wall -Wextra -Werror -Wno-unused-label -Wno-unused-variable
    -Wno-unused-but-set-variable)
  set_target_properties(${target} PROPERTIES C_VISIBILITY_PRESET hidden)
endfunction()

if(NOT ANDROID)  # anqa_run is Linux only
  # ps1_shot (#86): a BIOS image's screen after N frames, as a PPM and its golden hash.
  add_executable(ps1_shot tools/ps1_shot.cpp)
  target_include_directories(ps1_shot PRIVATE ${CMAKE_SOURCE_DIR}/host/runner)  # golden.h
  target_link_libraries(ps1_shot PRIVATE anqa_ps1_system ${CMAKE_DL_LIBS})
  target_compile_options(ps1_shot PRIVATE -Wall -Wextra -Werror)

  # ctest adds the cross build's emulator (qemu) only to a target command, so the script gets
  # it too, joined with "|" so the list stays one argument.
  string(REPLACE ";" "|" _emulator "${CMAKE_CROSSCOMPILING_EMULATOR}")
  add_test(NAME ps1_runtime_plugin
    COMMAND ${CMAKE_COMMAND} -DANQA_RUN=$<TARGET_FILE:anqa_run> -DPLUGIN=$<TARGET_FILE:anqa_runtime_ps1>
      -DEMULATOR=${_emulator} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/plugin_test
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_plugin.cmake)
  set_tests_properties(ps1_runtime_plugin PROPERTIES TIMEOUT 120
    SKIP_REGULAR_EXPRESSION "ps1 plugin test: skipped" ENVIRONMENT "VK_LOADER_DRIVERS_SELECT=*lvp*")
endif()
