# Cross build for the Cardputer Zero (arm64) from an Ubuntu 24.04 host with crossbuild-essential-arm64.
# The game links only the C and C++ libraries, so the cross compiler's own ones do; their glibc (2.39)
# is older than the device's (Debian 13, 2.41), so the binary runs there.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
