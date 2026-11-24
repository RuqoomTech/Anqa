# Linux arm64 cross build with the host's Clang, against the Ubuntu cross packages
# (g++-aarch64-linux-gnu for glibc and libstdc++, qemu-user to run tests; build-only tools,
# ADR 0008). Tests run through qemu-aarch64 with the cross sysroot.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

# Not CMAKE_SYSROOT: Ubuntu's /usr/aarch64-linux-gnu isn't a full sysroot (its libc.so script
# names absolute paths, so --sysroot breaks the link). Clang finds these cross packages on its
# own for --target=aarch64-linux-gnu; a target mismatch fails CMake's compiler check.
set(ANQA_AARCH64_SYSROOT /usr/aarch64-linux-gnu)
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_ASM_COMPILER clang)
set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_ASM_COMPILER_TARGET aarch64-linux-gnu)

set(CMAKE_FIND_ROOT_PATH ${ANQA_AARCH64_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# pkg-config ignores the find root path: without this, SDL finds the build machine's x86-64
# Wayland and PipeWire packages and links them into arm64 binaries.
set(ENV{PKG_CONFIG_LIBDIR} /usr/lib/aarch64-linux-gnu/pkgconfig:${ANQA_AARCH64_SYSROOT}/lib/pkgconfig)
set(ENV{PKG_CONFIG_PATH} "")  # searched before LIBDIR, so a user's x86-64 paths would leak back in

set(CMAKE_CROSSCOMPILING_EMULATOR qemu-aarch64 -L ${ANQA_AARCH64_SYSROOT})
