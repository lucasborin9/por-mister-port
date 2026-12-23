# CMake toolchain: MiSTer DE10-Nano (Cortex-A9, armhf) from the bullseye build container.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR armv7l)

set(DOS_LLVM_VERSION 20 CACHE STRING "clang major version in the build container")
set(CMAKE_C_COMPILER clang-${DOS_LLVM_VERSION})
set(CMAKE_CXX_COMPILER clang++-${DOS_LLVM_VERSION})
set(CMAKE_C_COMPILER_TARGET arm-linux-gnueabihf)
set(CMAKE_CXX_COMPILER_TARGET arm-linux-gnueabihf)

set(DOS_ARM_FLAGS "--gcc-toolchain=/usr -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard")
set(CMAKE_C_FLAGS_INIT "${DOS_ARM_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${DOS_ARM_FLAGS} -include ${CMAKE_CURRENT_LIST_DIR}/../compat/bit_cast_compat.h")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld-${DOS_LLVM_VERSION}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld-${DOS_LLVM_VERSION}")

# Target libraries: Debian multiarch armhf packages (headers in /usr/include, libraries
# in /usr/lib/arm-linux-gnueabihf), the cross libc, and our own staged prefix (SDL3).
set(CMAKE_LIBRARY_ARCHITECTURE arm-linux-gnueabihf)
set(DOS_ARM_PREFIX /src/armhf-prefix CACHE PATH "staged armhf dependencies")
set(CMAKE_FIND_ROOT_PATH ${DOS_ARM_PREFIX} /usr/arm-linux-gnueabihf /)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/arm-linux-gnueabihf/pkgconfig:${DOS_ARM_PREFIX}/lib/pkgconfig")
