# The host library: the phal_api table (src/api.cpp) and the headers runtimes compile
# against. Vulkan headers come from the platform: the NDK sysroot on Android,
# libvulkan-dev on Linux (ADR 0008).
set(ANQA_WARNINGS -Wall -Wextra -Werror)

add_library(anqa_host STATIC src/api.cpp)
target_include_directories(anqa_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(anqa_host PRIVATE ${ANQA_WARNINGS})

# C++ host tests, using tests/check.h (ADR 0009).
add_executable(host_check_test tests/check_test.cpp)
add_executable(host_api_test tests/api_test.cpp)
foreach(test host_check_test host_api_test)
  target_link_libraries(${test} PRIVATE anqa_host)
  target_compile_options(${test} PRIVATE ${ANQA_WARNINGS})
  add_test(NAME ${test} COMMAND ${test})
endforeach()
# Proves a failing check makes the test exit non-zero.
add_test(NAME host_check_test_fails COMMAND host_check_test --fail)
set_tests_properties(host_check_test_fails PROPERTIES WILL_FAIL TRUE)

# ABI v1 test: one source built as C11 and as C++20. Keeps its own small CHECK, since
# check.h is C++ only.
add_executable(host_abi_test_c tests/abi_test.c)
set_target_properties(host_abi_test_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
add_executable(host_abi_test_cpp tests/abi_test.cpp)
foreach(test host_abi_test_c host_abi_test_cpp)
  target_link_libraries(${test} PRIVATE anqa_host)
  target_compile_options(${test} PRIVATE ${ANQA_WARNINGS} -pedantic)
  add_test(NAME ${test} COMMAND ${test})
endforeach()
