# The host library: the phal_api table (src/api.cpp) and the headers runtimes compile
# against. Vulkan headers come from the platform: the NDK sysroot on Android,
# libvulkan-dev on Linux (ADR 0008).
set(ANQA_WARNINGS -Wall -Wextra -Werror)

add_library(anqa_host STATIC src/api.cpp src/audio.cpp src/fiber.cpp src/files.cpp src/input.cpp
  src/plugin_loader.cpp src/pump.cpp src/threads.cpp src/thread_pool.cpp src/time_log.cpp src/video.cpp src/video_window.cpp
  src/zip_entry.cpp)
# The fiber switch is per architecture; on any other, fibers refuse.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  target_sources(anqa_host PRIVATE src/fiber_x86_64.S)
  set(ANQA_FIBER_TEST_ASM tests/fiber_regs_x86_64.S)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
  target_sources(anqa_host PRIVATE src/fiber_aarch64.S)
  set(ANQA_FIBER_TEST_ASM tests/fiber_regs_aarch64.S)
endif()
target_include_directories(anqa_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(anqa_host PRIVATE ${ANQA_WARNINGS})
find_package(Threads REQUIRED)
target_link_libraries(anqa_host PUBLIC Threads::Threads ${CMAKE_DL_LIBS})  # root lock; dlopen
target_link_libraries(anqa_host PRIVATE SDL3::SDL3)  # the window, audio and input (ADR 0007)
# Zipped dumps (ADR 0020): the platform's zlib, the NDK's or zlib1g-dev. Only the arm64 cross
# build, which has no arm64 zlib, turns it off; deflated entries then refuse to open.
option(ANQA_ZLIB "Read deflated zip entries with the system zlib" ON)
if(ANQA_ZLIB)
  find_package(ZLIB REQUIRED)
  target_link_libraries(anqa_host PRIVATE ZLIB::ZLIB)
  target_compile_definitions(anqa_host PRIVATE ANQA_HAVE_ZLIB=1)
endif()
if(ANDROID)
  target_link_libraries(anqa_host PRIVATE log)  # liblog from the NDK sysroot, for logcat
  # The app's native library (#40), libanqa_host.so: the host plus SDL_main, which SDL's Java
  # side calls. The launcher's Gradle build builds only this target and packages it with
  # libSDL3.so.
  add_library(anqa_app SHARED android/main.cpp)
  set_target_properties(anqa_app PROPERTIES OUTPUT_NAME anqa_host)
  target_link_libraries(anqa_app PRIVATE anqa_run_lib SDL3::SDL3)  # anqa_run_lib: below
  target_compile_options(anqa_app PRIVATE ${ANQA_WARNINGS})
endif()

# C++ host tests, using tests/check.h (ADR 0009).
add_executable(host_check_test tests/check_test.cpp)
add_executable(host_api_test tests/api_test.cpp)
add_executable(host_time_log_test tests/time_log_test.cpp)
add_executable(host_files_test tests/files_test.cpp)
if(ANQA_ZLIB)
  target_link_libraries(host_files_test PRIVATE ZLIB::ZLIB)  # deflates the entries it reads
  target_compile_definitions(host_files_test PRIVATE ANQA_HAVE_ZLIB=1)
endif()
foreach(test host_check_test host_api_test host_time_log_test host_files_test)
  target_link_libraries(${test} PRIVATE anqa_host)
  target_compile_options(${test} PRIVATE ${ANQA_WARNINGS})
  add_test(NAME ${test} COMMAND ${test})
endforeach()
# A broken clock can make sleeps never end; fail instead of hanging CI.
set_tests_properties(host_time_log_test PROPERTIES TIMEOUT 30)
# Threads and the pool reach into host/src (internal sysfs parser, ThreadPool).
add_executable(host_threads_test tests/threads_test.cpp)
add_executable(host_thread_pool_test tests/thread_pool_test.cpp)
target_compile_definitions(host_threads_test PRIVATE
  ANQA_SYSFS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sysfs_cpu")
foreach(test host_threads_test host_thread_pool_test)
  target_include_directories(${test} PRIVATE src)
  target_link_libraries(${test} PRIVATE anqa_host)
  target_compile_options(${test} PRIVATE ${ANQA_WARNINGS})
  add_test(NAME ${test} COMMAND ${test})
  set_tests_properties(${test} PROPERTIES TIMEOUT 60)  # a lost wake-up would hang
endforeach()
# The swapchain's transform rules, from host/src/video_internal.h (#41).
add_executable(host_video_transform_test tests/video_transform_test.cpp)
target_include_directories(host_video_transform_test PRIVATE src)
target_link_libraries(host_video_transform_test PRIVATE anqa_host)
target_compile_options(host_video_transform_test PRIVATE ${ANQA_WARNINGS})
add_test(NAME host_video_transform_test COMMAND host_video_transform_test)
# The frame counter (#43): the runner's frame time histogram and the overlay's font and layout.
add_executable(host_frame_stats_test tests/frame_stats_test.cpp)
target_include_directories(host_frame_stats_test PRIVATE runner)
add_executable(host_overlay_test tests/overlay_test.cpp)
target_include_directories(host_overlay_test PRIVATE src)
foreach(test host_frame_stats_test host_overlay_test)
  target_compile_options(${test} PRIVATE ${ANQA_WARNINGS})
  add_test(NAME ${test} COMMAND ${test})
endforeach()
if(ANQA_FIBER_TEST_ASM)
  add_executable(host_fiber_test tests/fiber_test.cpp ${ANQA_FIBER_TEST_ASM})
  target_link_libraries(host_fiber_test PRIVATE anqa_host)
  target_compile_options(host_fiber_test PRIVATE ${ANQA_WARNINGS})
  add_test(NAME host_fiber_test COMMAND host_fiber_test)
  set_tests_properties(host_fiber_test PROPERTIES TIMEOUT 30)  # a broken switch can hang
endif()
# phal.h refuses shadow-call-stack builds on arm64 (fibers share x18): our #error must fire.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  if(CMAKE_CXX_COMPILER_TARGET)
    set(ANQA_SCS_TARGET --target=${CMAKE_CXX_COMPILER_TARGET})
  endif()
  add_test(NAME host_phal_rejects_scs
    COMMAND ${CMAKE_CXX_COMPILER} ${ANQA_SCS_TARGET} -ffixed-x18 -fsanitize=shadow-call-stack
            -fsyntax-only -x c++ ${CMAKE_CURRENT_SOURCE_DIR}/include/phal.h)
  set_tests_properties(host_phal_rejects_scs PROPERTIES
    PASS_REGULAR_EXPRESSION "don't build with -fsanitize=shadow-call-stack")
endif()
# Plugin loader: one C fixture source built as five plugins, next to the test, which finds
# them there. Like a real runtime, they use only the headers and never link anqa_host.
foreach(variant good wrong_abi no_symbol null unresolved)
  string(TOUPPER ${variant} upper)
  add_library(loader_plugin_${variant} MODULE tests/plugins/loader_plugin.c)
  target_compile_definitions(loader_plugin_${variant} PRIVATE LOADER_${upper})
  target_include_directories(loader_plugin_${variant} PRIVATE include)
  set_target_properties(loader_plugin_${variant} PROPERTIES PREFIX "" C_STANDARD 11
    C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_compile_options(loader_plugin_${variant} PRIVATE ${ANQA_WARNINGS} -pedantic)
endforeach()
# Undefined on purpose, and bound lazily, so only the loader's RTLD_NOW catches it.
target_link_options(loader_plugin_unresolved PRIVATE -Wl,-z,undefs -Wl,-z,lazy)
add_executable(host_plugin_loader_test tests/plugin_loader_test.cpp)
target_link_libraries(host_plugin_loader_test PRIVATE anqa_host)
target_compile_options(host_plugin_loader_test PRIVATE ${ANQA_WARNINGS})
add_dependencies(host_plugin_loader_test loader_plugin_good loader_plugin_wrong_abi
  loader_plugin_no_symbol loader_plugin_null loader_plugin_unresolved)
add_test(NAME host_plugin_loader_test COMMAND host_plugin_loader_test)
# SDL3 builds and links (ADR 0007); anqa_host uses it for the window.
add_executable(host_sdl_test tests/sdl_test.cpp)
target_link_libraries(host_sdl_test PRIVATE SDL3::SDL3)
target_compile_options(host_sdl_test PRIVATE ${ANQA_WARNINGS})
add_test(NAME host_sdl_test COMMAND host_sdl_test)
# Headless Vulkan and the first golden frame (ADR 0008). The loader picks lavapipe, the
# only driver golden hashes are recorded on; with no Vulkan at all the test skips (77).
# The window test runs on SDL's offscreen driver, which needs no display.
add_executable(host_video_test tests/video_test.cpp)
add_executable(host_window_test tests/window_test.cpp)
target_link_libraries(host_window_test PRIVATE SDL3::SDL3)  # moves the window as a user would
foreach(test host_video_test host_window_test)
  target_link_libraries(${test} PRIVATE anqa_host)
  target_compile_options(${test} PRIVATE ${ANQA_WARNINGS})
  target_compile_definitions(${test} PRIVATE ANQA_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tools/golden")
  target_include_directories(${test} PRIVATE runner ${CMAKE_SOURCE_DIR}/runtimes/test)  # golden.h, pattern.h
  add_test(NAME ${test} COMMAND ${test})
  set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
    ENVIRONMENT "VK_LOADER_DRIVERS_SELECT=*lvp*;SDL_VIDEO_DRIVER=offscreen")
endforeach()
# The tone generator, and phal audio on SDL's dummy driver (plays in real time, no sound card).
add_executable(host_tone_test tests/tone_test.cpp)
target_include_directories(host_tone_test PRIVATE ${CMAKE_SOURCE_DIR}/runtimes/test)  # tone.h
target_compile_options(host_tone_test PRIVATE ${ANQA_WARNINGS})
add_test(NAME host_tone_test COMMAND host_tone_test)
add_executable(host_audio_test tests/audio_test.cpp)
target_link_libraries(host_audio_test PRIVATE anqa_host)
target_include_directories(host_audio_test PRIVATE ${CMAKE_SOURCE_DIR}/runtimes/test)  # tone.h
target_compile_options(host_audio_test PRIVATE ${ANQA_WARNINGS})
add_test(NAME host_audio_test COMMAND host_audio_test)
set_tests_properties(host_audio_test PROPERTIES TIMEOUT 60 ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
# phal input with synthetic SDL events and SDL's virtual gamepads (no hardware, no display).
add_executable(host_input_test tests/input_test.cpp)
target_link_libraries(host_input_test PRIVATE anqa_host SDL3::SDL3)  # plays the user with SDL
target_compile_options(host_input_test PRIVATE ${ANQA_WARNINGS})
add_test(NAME host_input_test COMMAND host_input_test)
set_tests_properties(host_input_test PROPERTIES TIMEOUT 60)
# The runner (#38): a library, so its test drives it in-process and the Android app (#42) runs
# plugins with it, and the Linux program anqa_run. Fixture plugins as for the loader; the runs
# need Vulkan (77 = skipped).
add_library(anqa_run_lib STATIC runner/run.cpp)
target_include_directories(anqa_run_lib PUBLIC runner)
target_link_libraries(anqa_run_lib PUBLIC anqa_host)
target_compile_options(anqa_run_lib PRIVATE ${ANQA_WARNINGS})
if(NOT ANDROID)
  add_executable(anqa_run runner/main.cpp)
  target_link_libraries(anqa_run PRIVATE anqa_run_lib)
  set(ANQA_RUNNER_PLUGINS)
  foreach(variant ok exit frame_error bad_result init_error load_error)
    string(TOUPPER ${variant} upper)
    add_library(runner_plugin_${variant} MODULE tests/plugins/runner_plugin.c)
    target_compile_definitions(runner_plugin_${variant} PRIVATE RUNNER_${upper})
    target_include_directories(runner_plugin_${variant} PRIVATE include)
    set_target_properties(runner_plugin_${variant} PROPERTIES PREFIX "" C_STANDARD 11
      C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_compile_options(runner_plugin_${variant} PRIVATE ${ANQA_WARNINGS} -pedantic)
    list(APPEND ANQA_RUNNER_PLUGINS runner_plugin_${variant})
  endforeach()
  add_executable(host_runner_test tests/runner_test.cpp)
  target_link_libraries(host_runner_test PRIVATE anqa_run_lib)
  target_compile_definitions(host_runner_test PRIVATE ANQA_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tools/golden"
    ANQA_TEST_RUNTIME="$<TARGET_FILE:anqa_runtime_test>")
  add_dependencies(host_runner_test ${ANQA_RUNNER_PLUGINS} anqa_runtime_test)
  foreach(target anqa_run host_runner_test)
    target_compile_options(${target} PRIVATE ${ANQA_WARNINGS})
  endforeach()
  add_test(NAME host_runner_test COMMAND host_runner_test)
  set_tests_properties(host_runner_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
    ENVIRONMENT "VK_LOADER_DRIVERS_SELECT=*lvp*;SDL_AUDIO_DRIVER=dummy;SDL_VIDEO_DRIVER=offscreen")
  # The program itself: the test runtime's frame 60 against its golden hash (#39; 4 = video
  # can't start: no Vulkan, 6 = a different frame), and the usage message (host_runner_test
  # checks the exit codes).
  add_test(NAME test_plugin_golden COMMAND anqa_run --headless --frames 61
    --golden ${CMAKE_SOURCE_DIR}/tools/golden/test_plugin.txt $<TARGET_FILE:anqa_runtime_test>)
  set_tests_properties(test_plugin_golden PROPERTIES SKIP_RETURN_CODE 4 TIMEOUT 120
    ENVIRONMENT "VK_LOADER_DRIVERS_SELECT=*lvp*")
  # The loader names the runtime's platform and ABI (#42); passes without Vulkan too, since
  # the plugin opens before video starts (a pass regex ignores the exit code).
  add_test(NAME test_plugin_loaded COMMAND anqa_run --headless --frames 1 $<TARGET_FILE:anqa_runtime_test>)
  set_tests_properties(test_plugin_loaded PROPERTIES TIMEOUT 60 ENVIRONMENT "VK_LOADER_DRIVERS_SELECT=*lvp*"
    PASS_REGULAR_EXPRESSION "plugin [^\n]*libanqa_runtime_test\\.so: platform test, ABI v1")
  add_test(NAME anqa_run_usage COMMAND anqa_run)
  set_tests_properties(anqa_run_usage PROPERTIES PASS_REGULAR_EXPRESSION "anqa_run: no plugin given")
endif()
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
