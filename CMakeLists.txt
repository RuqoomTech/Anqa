cmake_minimum_required(VERSION 3.25)
project(anqa LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

add_subdirectory(host)

# Host-side tool checks (ADR 0001). Not run for cross builds.
if(NOT ANDROID)
  find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
  add_test(NAME license_audit_tests
    COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_SOURCE_DIR}/tools/license_audit -p "test_*.py")
  add_test(NAME license_audit
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/license_audit/run.py --root ${CMAKE_SOURCE_DIR})
endif()
