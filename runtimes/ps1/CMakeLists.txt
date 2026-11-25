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
