# Headers only until the host sources land (#25). Vulkan headers come from the platform:
# the NDK sysroot on Android, libvulkan-dev on Linux (ADR 0008).
add_library(anqa_host INTERFACE)
target_include_directories(anqa_host INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(host_smoke_test tests/smoke_test.cpp)
target_link_libraries(host_smoke_test PRIVATE anqa_host)
add_test(NAME host_smoke_test COMMAND host_smoke_test)

# ABI v1 test: one source built as C11 and as C++20.
add_executable(host_abi_test_c tests/abi_test.c)
set_target_properties(host_abi_test_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
add_executable(host_abi_test_cpp tests/abi_test.cpp)
foreach(test host_abi_test_c host_abi_test_cpp)
  target_link_libraries(${test} PRIVATE anqa_host)
  target_compile_options(${test} PRIVATE -Wall -Wextra -pedantic -Werror)
  add_test(NAME ${test} COMMAND ${test})
endforeach()
