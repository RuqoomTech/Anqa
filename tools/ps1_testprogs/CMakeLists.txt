# Our own PS1 test programs (#80, ADR 0011): clang for mipsel, linked with lld, checked for
# the R3000A by lint.py, then turned into a PS-X EXE by llvm-objcopy. Host builds only.

set(_hint "install them with: sudo apt-get install lld llvm, or configure with -DANQA_PS1_TESTPROGS=OFF")
find_program(ANQA_LD_LLD NAMES ld.lld ld.lld-18)
find_program(ANQA_LLVM_OBJCOPY NAMES llvm-objcopy llvm-objcopy-18)
find_program(ANQA_LLVM_OBJDUMP NAMES llvm-objdump llvm-objdump-18)
foreach(tool ANQA_LD_LLD ANQA_LLVM_OBJCOPY ANQA_LLVM_OBJDUMP)
  if(NOT ${tool})
    message(FATAL_ERROR "PS1 test programs need ld.lld, llvm-objcopy and llvm-objdump; ${_hint}")
  endif()
endforeach()

# MIPS I for the R3000A. -mno-check-zero-division: clang's divide check is `teq`, a MIPS II
# trap the R3000A doesn't have. Every build prints clang's "MIPS-I support is experimental",
# which has no flag to silence it; lint.py is the check that matters.
set(ANQA_PS1_CFLAGS
  --target=mipsel-none-elf -march=mips1 -mabi=32 -msoft-float -mno-abicalls -fno-pic -G0
  -mno-check-zero-division -ffreestanding -fno-builtin -nostdlib -O2 -g -Wall -Werror)

set(_dir ${CMAKE_CURRENT_SOURCE_DIR})
set(ANQA_PS1_EXES "")

# anqa_ps1_program(<name> SOURCES <.c or .S files>): builds <name>.elf and <name>.exe.
function(anqa_ps1_program name)
  cmake_parse_arguments(P "" "" "SOURCES" ${ARGN})
  set(objs "")
  foreach(src ${_dir}/crt0.S ${P_SOURCES})
    # Named after the path under this directory, so programs/a/x.c and programs/b/x.c differ.
    file(RELATIVE_PATH base ${_dir} ${src})
    string(REPLACE "/" "_" base ${base})
    set(obj ${CMAKE_CURRENT_BINARY_DIR}/${name}/${base}.o)
    add_custom_command(OUTPUT ${obj}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/${name}
      COMMAND ${CMAKE_C_COMPILER} ${ANQA_PS1_CFLAGS} -MD -MF ${obj}.d -c ${src} -o ${obj}
      DEPENDS ${src}
      DEPFILE ${obj}.d
      COMMENT "PS1 ${name}: ${base}" VERBATIM)
    list(APPEND objs ${obj})
  endforeach()
  set(elf ${CMAKE_CURRENT_BINARY_DIR}/${name}.elf)
  set(exe ${CMAKE_CURRENT_BINARY_DIR}/${name}.exe)
  # The EXE only appears once lint.py passes, so a hazard fails the build and leaves no old
  # EXE behind for the tests.
  add_custom_command(OUTPUT ${exe}
    BYPRODUCTS ${elf}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${exe}
    COMMAND ${ANQA_LD_LLD} -T ${_dir}/ps1.ld -o ${elf} ${objs}
    COMMAND ${Python3_EXECUTABLE} ${_dir}/lint.py --objdump ${ANQA_LLVM_OBJDUMP} ${elf}
    COMMAND ${ANQA_LLVM_OBJCOPY} -O binary ${elf} ${exe}
    DEPENDS ${objs} ${_dir}/ps1.ld ${_dir}/lint.py
    COMMENT "PS1 ${name}: link, check, ${name}.exe" VERBATIM)
  add_custom_target(ps1_${name} ALL DEPENDS ${exe})
  set(ANQA_PS1_EXES ${ANQA_PS1_EXES} ${exe} PARENT_SCOPE)
  list(GET P_SOURCES 0 src)  # the one with the "expect" lines
  set(ANQA_PS1_RUNS ${ANQA_PS1_RUNS} ${exe} ${src} PARENT_SCOPE)
  # Its recompiled module (#91): ps1_recomp's C, built like a game pack's.
  set(c ${CMAKE_CURRENT_BINARY_DIR}/${name}_recomp.c)
  add_custom_command(OUTPUT ${c}
    COMMAND ps1_recomp ${exe} -o ${c}
    DEPENDS ${exe} ps1_recomp
    COMMENT "PS1 ${name}: recompile" VERBATIM)
  anqa_ps1_module(ps1_module_${name} ${c})
  set(ANQA_PS1_RECOMPILED ${ANQA_PS1_RECOMPILED} ${exe} ${src} $<TARGET_FILE:ps1_module_${name}> PARENT_SCOPE)
endfunction()

# A module from ps1_recomp's C, as a game pack would build it: against the guest headers only.
function(anqa_ps1_module target c)
  add_library(${target} MODULE ${c})
  target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/runtimes/ps1/recomp)
  # Generated code: every function has a jump-in switch and the same locals, used or not.
  target_compile_options(${target} PRIVATE -O2 -Wall -Wextra -Werror -Wno-unused-label -Wno-unused-variable
    -Wno-unused-but-set-variable)
  set_target_properties(${target} PROPERTIES C_VISIBILITY_PRESET hidden PREFIX "")
endfunction()

anqa_ps1_program(minimal SOURCES ${_dir}/programs/minimal.S)
anqa_ps1_program(c_smoke SOURCES ${_dir}/programs/c_smoke.c)
anqa_ps1_program(cpu_alu SOURCES ${_dir}/programs/cpu_alu.S)
anqa_ps1_program(cpu_muldiv SOURCES ${_dir}/programs/cpu_muldiv.S)
anqa_ps1_program(cpu_branch SOURCES ${_dir}/programs/cpu_branch.S)
anqa_ps1_program(cpu_memory SOURCES ${_dir}/programs/cpu_memory.S)
anqa_ps1_program(cpu_exceptions SOURCES ${_dir}/programs/cpu_exceptions.S)
anqa_ps1_program(hw_timers SOURCES ${_dir}/programs/hw_timers.S)
anqa_ps1_program(hw_irq SOURCES ${_dir}/programs/hw_irq.S)
anqa_ps1_program(hw_dma SOURCES ${_dir}/programs/hw_dma.S)
anqa_ps1_program(gpu_shapes SOURCES ${_dir}/programs/gpu_shapes.c)
anqa_ps1_program(gpu_textures SOURCES ${_dir}/programs/gpu_textures.c)
anqa_ps1_program(gpu_blend SOURCES ${_dir}/programs/gpu_blend.c)
anqa_ps1_program(gpu_transfer SOURCES ${_dir}/programs/gpu_transfer.c)
anqa_ps1_program(recomp_calls SOURCES ${_dir}/programs/recomp_calls.c)
anqa_ps1_program(recomp_smc SOURCES ${_dir}/programs/recomp_smc.c)

add_test(NAME ps1_exe_header COMMAND ${Python3_EXECUTABLE} ${_dir}/check_exe.py ${ANQA_PS1_EXES})
# Every program run on the whole system, its results checked (#84, #85), and the GPU
# programs' displays against their golden hashes (#86).
add_test(NAME ps1_programs COMMAND ps1_system_test ${ANQA_PS1_RUNS})
set_tests_properties(ps1_programs PROPERTIES ENVIRONMENT ANQA_GOLDEN_DIR=${CMAKE_SOURCE_DIR}/tools/golden)
# Every program interpreted and recompiled (#91): the same results, CPU state, cycles and memory.
add_test(NAME ps1_programs_recompiled COMMAND ps1_system_test --recompiled ${ANQA_PS1_RECOMPILED})
set_tests_properties(ps1_programs_recompiled PROPERTIES ENVIRONMENT ANQA_GOLDEN_DIR=${CMAKE_SOURCE_DIR}/tools/golden)
# Seeded random programs (ps1_fuzz_exe), interpreted and recompiled, must end alike (#91).
set(_fuzz "")
foreach(seed RANGE 1 32)
  set(exe ${CMAKE_CURRENT_BINARY_DIR}/fuzz_${seed}.exe)
  set(c ${CMAKE_CURRENT_BINARY_DIR}/fuzz_${seed}_recomp.c)
  add_custom_command(OUTPUT ${exe} COMMAND ps1_fuzz_exe ${seed} ${exe} DEPENDS ps1_fuzz_exe
    COMMENT "PS1 random program ${seed}" VERBATIM)
  add_custom_command(OUTPUT ${c} COMMAND ps1_recomp ${exe} -o ${c} DEPENDS ${exe} ps1_recomp
    COMMENT "PS1 random program ${seed}: recompile" VERBATIM)
  anqa_ps1_module(ps1_module_fuzz_${seed} ${c})
  list(APPEND _fuzz ${exe} - $<TARGET_FILE:ps1_module_fuzz_${seed}>)
endforeach()
add_test(NAME ps1_recomp_fuzz COMMAND ps1_system_test --recompiled ${_fuzz})
add_test(NAME ps1_testprogs_tests
  COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${_dir} -p "test_*.py")

# The decoder cases (#82): assembled and linked as raw words, then checked by ps1_mips_test.
set(_cases_src ${CMAKE_SOURCE_DIR}/runtimes/ps1/tests/mips_cases.S)
set(_cases ${CMAKE_CURRENT_BINARY_DIR}/mips_cases)
add_custom_command(OUTPUT ${_cases}.bin
  BYPRODUCTS ${_cases}.o ${_cases}.elf
  COMMAND ${CMAKE_C_COMPILER} ${ANQA_PS1_CFLAGS} -c ${_cases_src} -o ${_cases}.o
  COMMAND ${ANQA_LD_LLD} -Ttext=0x80010000 -e 0x80010000 -o ${_cases}.elf ${_cases}.o
  COMMAND ${ANQA_LLVM_OBJCOPY} -O binary -j .text ${_cases}.elf ${_cases}.bin
  DEPENDS ${_cases_src} ${CMAKE_CURRENT_LIST_FILE}  # the flags live here
  COMMENT "PS1 decoder cases" VERBATIM)
add_custom_target(ps1_mips_cases ALL DEPENDS ${_cases}.bin)
add_test(NAME ps1_mips_cases COMMAND ps1_mips_test ${_cases}.bin ${_cases_src})

# Boot ROMs for the plugin tests: our own code at BFC00000h, padded to 512 KiB, run as the
# BIOS by anqa_run. gpu_rom (#86): its last frame must match tools/golden/ps1_gpu_rom.txt (on
# lavapipe). sio_rom (#88): a memory card sector written through SIO0, kept across two runs.
function(anqa_ps1_rom name comment)
  set(rom ${CMAKE_CURRENT_BINARY_DIR}/${name})
  add_custom_command(OUTPUT ${rom}.bin
    BYPRODUCTS ${rom}.o ${rom}.elf
    COMMAND ${CMAKE_COMMAND} -E rm -f ${rom}.bin
    COMMAND ${CMAKE_C_COMPILER} ${ANQA_PS1_CFLAGS} -c ${_dir}/rom/${name}.S -o ${rom}.o
    COMMAND ${ANQA_LD_LLD} -T ${_dir}/rom/rom.ld -o ${rom}.elf ${rom}.o
    COMMAND ${Python3_EXECUTABLE} ${_dir}/lint.py --objdump ${ANQA_LLVM_OBJDUMP} ${rom}.elf
    COMMAND ${ANQA_LLVM_OBJCOPY} -O binary ${rom}.elf ${rom}.bin
    DEPENDS ${_dir}/rom/${name}.S ${_dir}/rom/rom.ld ${_dir}/lint.py ${CMAKE_CURRENT_LIST_FILE}
    COMMENT "${comment}" VERBATIM)
  add_custom_target(ps1_${name} ALL DEPENDS ${rom}.bin)
endfunction()
anqa_ps1_rom(gpu_rom "PS1 GPU test ROM")
anqa_ps1_rom(sio_rom "PS1 memory card test ROM")
set(_rom ${CMAKE_CURRENT_BINARY_DIR}/gpu_rom)
string(REPLACE ";" "|" _emulator "${CMAKE_CROSSCOMPILING_EMULATOR}")
add_test(NAME ps1_runtime_rom
  COMMAND ${CMAKE_COMMAND} -DANQA_RUN=$<TARGET_FILE:anqa_run> -DPLUGIN=$<TARGET_FILE:anqa_runtime_ps1>
    -DEMULATOR=${_emulator} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/rom_test -DROM=${_rom}.bin
    -DGOLDEN=${CMAKE_SOURCE_DIR}/tools/golden/ps1_gpu_rom.txt
    -DMODULE=$<TARGET_FILE:ps1_module_minimal>
    -P ${CMAKE_SOURCE_DIR}/runtimes/ps1/tests/run_plugin.cmake)
set_tests_properties(ps1_runtime_rom PROPERTIES TIMEOUT 120
  SKIP_REGULAR_EXPRESSION "ps1 plugin test: skipped" ENVIRONMENT "VK_LOADER_DRIVERS_SELECT=*lvp*")
# ps1_shot on the same ROM must print the same hash: the GPU's software display is what the
# plugin's Vulkan upload shows.
add_test(NAME ps1_shot_rom COMMAND ps1_shot ${_rom}.bin 1 ${CMAKE_CURRENT_BINARY_DIR}/gpu_rom.ppm)
file(STRINGS ${CMAKE_SOURCE_DIR}/tools/golden/ps1_gpu_rom.txt _rom_hash REGEX "^[0-9a-f]+$")
set_tests_properties(ps1_shot_rom PROPERTIES PASS_REGULAR_EXPRESSION "ps1_shot: 320x240 hash ${_rom_hash}")
add_test(NAME ps1_runtime_card
  COMMAND ${CMAKE_COMMAND} -DANQA_RUN=$<TARGET_FILE:anqa_run> -DPLUGIN=$<TARGET_FILE:anqa_runtime_ps1>
    -DEMULATOR=${_emulator} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/card_test
    -DCARD_ROM=${CMAKE_CURRENT_BINARY_DIR}/sio_rom.bin
    -P ${CMAKE_SOURCE_DIR}/runtimes/ps1/tests/run_plugin.cmake)
set_tests_properties(ps1_runtime_card PROPERTIES TIMEOUT 120
  SKIP_REGULAR_EXPRESSION "ps1 plugin test: skipped" ENVIRONMENT "VK_LOADER_DRIVERS_SELECT=*lvp*")
