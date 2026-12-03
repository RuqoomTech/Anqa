cmake_minimum_required(VERSION 3.25)
project(anqa LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

# x18 is the platform register on Android, so nothing there touches it; fibers keep it for the
# whole thread (fiber_aarch64.S). Linux arm64 builds reserve it too, so tests there match.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$" AND NOT ANDROID)
  add_compile_options(-ffixed-x18)
endif()

# SDL3 (ADR 0007), only for host/. Linux: a static library (never distributed). Android:
# libSDL3.so, which the launcher's Gradle build packages into the APK from #40 on
# (externalNativeBuild). As a subproject SDL builds no tests or examples and installs nothing.
if(ANDROID)
  set(SDL_SHARED ON CACHE BOOL "")
  set(SDL_STATIC OFF CACHE BOOL "")
else()
  set(SDL_SHARED OFF CACHE BOOL "")
  set(SDL_STATIC ON CACHE BOOL "")
endif()
set(SDL_TEST_LIBRARY OFF CACHE BOOL "")
add_subdirectory(third_party/SDL)

add_subdirectory(host)
add_subdirectory(runtimes/test)
add_subdirectory(runtimes/ps1)
add_subdirectory(packs/ps1)  # game packs' modules (#92)
if(NOT ANDROID)
  add_subdirectory(recompilers/ps1)  # host tools
endif()

# Host-side tool checks (ADR 0001). Not run for cross builds.
if(NOT CMAKE_CROSSCOMPILING)
  find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)  # 3.11: tomllib (tools/games_db)
  add_test(NAME license_audit_tests
    COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_SOURCE_DIR}/tools/license_audit -p "test_*.py")
  add_test(NAME license_audit
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/license_audit/run.py --root ${CMAKE_SOURCE_DIR})
  # PS1 game database (ADR 0012).
  add_test(NAME games_db_tests
    COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_SOURCE_DIR}/tools/games_db -p "test_*.py")
  add_test(NAME games_db
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/games_db/check.py --root ${CMAKE_SOURCE_DIR})
  # PS1 game packs (#92): making a module from a dump.
  add_test(NAME ps1_pack_tests
    COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_SOURCE_DIR}/tools/ps1_pack -p "test_*.py")

  # Our own PS1 test programs (#80): need clang (for its mipsel target), lld and llvm.
  option(ANQA_PS1_TESTPROGS "Build our own PS1 test programs (Linux Clang; needs lld and llvm)" ON)
  if(ANQA_PS1_TESTPROGS AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
    add_subdirectory(tools/ps1_testprogs)
  endif()
endif()
