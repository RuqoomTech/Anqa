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
