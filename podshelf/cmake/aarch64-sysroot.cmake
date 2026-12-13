# Cross build for the Cardputer Zero against an extracted arm64 sysroot (no Docker needed), e.g. the one
# from ../jellyfin/tools/make-sysroot.sh:
#   cmake -S . -B build-arm64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-sysroot.cmake -DPODSHELF_SYSROOT=$HOME/sysroot-arm64 \
#     -DUSE_DESKTOP=OFF -DPODSHELF_BUILD_TESTS=OFF && cmake --build build-arm64 && (cd build-arm64 && cpack -G DEB -B ../dist)
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
if(NOT PODSHELF_SYSROOT)
  set(PODSHELF_SYSROOT "$ENV{PODSHELF_SYSROOT}")
endif()
set(ENV{PODSHELF_SYSROOT} "${PODSHELF_SYSROOT}")  # try_compile reads this file again without -D values
set(CMAKE_SYSROOT ${PODSHELF_SYSROOT})
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(CMAKE_FIND_ROOT_PATH ${PODSHELF_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-Wl,--allow-shlib-undefined -Wl,-rpath-link,${PODSHELF_SYSROOT}/usr/lib/aarch64-linux-gnu")
