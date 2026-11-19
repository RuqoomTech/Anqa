# Placeholder until phal.h lands in Phase 1.
add_library(anqa_host INTERFACE)
target_include_directories(anqa_host INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(host_smoke_test tests/smoke_test.cpp)
target_link_libraries(host_smoke_test PRIVATE anqa_host)
add_test(NAME host_smoke_test COMMAND host_smoke_test)
