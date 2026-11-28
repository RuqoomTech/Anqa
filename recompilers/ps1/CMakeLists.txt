# The PS1 recompiler's host tools (#81 on). Host builds only: they run on a PC or in CI.
add_library(anqa_ps1_listing STATIC exe_listing.cpp)
target_include_directories(anqa_ps1_listing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(anqa_ps1_listing PUBLIC anqa_ps1_disc anqa_ps1_cpu)
target_compile_options(anqa_ps1_listing PRIVATE -Wall -Wextra -Werror)

add_executable(ps1_info ps1_info.cpp)
target_link_libraries(ps1_info PRIVATE anqa_ps1_listing)
target_compile_options(ps1_info PRIVATE -Wall -Wextra -Werror)

add_executable(ps1_exe_listing_test tests/exe_listing_test.cpp)
target_include_directories(ps1_exe_listing_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_exe_listing_test PRIVATE anqa_ps1_listing)
target_compile_options(ps1_exe_listing_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_exe_listing_test COMMAND ps1_exe_listing_test)

# The recompiler (#91, ADR 0021): analysis and the C emitter, and ps1_recomp over them.
add_library(anqa_ps1_recomp STATIC analysis.cpp emit_c.cpp)
target_include_directories(anqa_ps1_recomp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(anqa_ps1_recomp PUBLIC anqa_ps1_disc anqa_ps1_cpu)
target_compile_options(anqa_ps1_recomp PRIVATE -Wall -Wextra -Werror)

add_executable(ps1_recomp ps1_recomp.cpp)
target_link_libraries(ps1_recomp PRIVATE anqa_ps1_recomp)
target_compile_options(ps1_recomp PRIVATE -Wall -Wextra -Werror)

# Random programs for the differential test (tools/ps1_testprogs: ps1_recomp_fuzz).
add_executable(ps1_fuzz_exe tests/fuzz_exe.cpp)
target_compile_options(ps1_fuzz_exe PRIVATE -Wall -Wextra -Werror)

add_executable(ps1_analysis_test tests/analysis_test.cpp)
target_include_directories(ps1_analysis_test PRIVATE ${CMAKE_SOURCE_DIR}/host/tests)  # check.h
target_link_libraries(ps1_analysis_test PRIVATE anqa_ps1_recomp)
target_compile_options(ps1_analysis_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME ps1_analysis_test COMMAND ps1_analysis_test)
