# Cross build for the Cardputer Zero (arm64). Needs only g++-aarch64-linux-gnu; Ubuntu 24.04's
# glibc is older than the device's (Debian 13), so the binary runs there.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_STRIP aarch64-linux-gnu-strip)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libstdc++ -static-libgcc")
