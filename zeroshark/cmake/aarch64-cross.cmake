# Cross build for the Cardputer Zero (arm64) from an x86_64 host.
#   cmake -S . -B build-arm64 -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-cross.cmake -DZEROSHARK_SYSROOT=/path/to/sysroot -DUSE_DESKTOP=OFF
# The sysroot holds the arm64 libraries to link against (see tools/make-sysroot.sh). Linking against
# an older glibc than the device's (Debian 13) keeps the binary compatible.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
if(NOT ZEROSHARK_SYSROOT)
  set(ZEROSHARK_SYSROOT "$ENV{ZEROSHARK_SYSROOT}")
endif()
# CMake reads this file again for every try_compile, without our -D variables, and the ENV changes
# below are process-wide. Without these two lines a try_compile resets PKG_CONFIG_LIBDIR to an empty
# sysroot and pkg-config misses the sysroot's .pc files (a bug Finch 0.1.0 shipped with).
set(ENV{ZEROSHARK_SYSROOT} "${ZEROSHARK_SYSROOT}")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ZEROSHARK_SYSROOT)
set(CMAKE_SYSROOT "${ZEROSHARK_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH "${ZEROSHARK_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${ZEROSHARK_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR} "${ZEROSHARK_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig:${ZEROSHARK_SYSROOT}/usr/share/pkgconfig")
# Only the libraries we call directly are in the sysroot; their own dependencies are on the device.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-Wl,--allow-shlib-undefined -Wl,-rpath-link,${ZEROSHARK_SYSROOT}/usr/lib/aarch64-linux-gnu")
