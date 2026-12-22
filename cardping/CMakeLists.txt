cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" CARDPING_VERSION)
string(STRIP "${CARDPING_VERSION}" CARDPING_VERSION)
project(cardping VERSION ${CARDPING_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(CARDPING_BUILD_TESTS "Build the unit tests" ON)
option(CARDPING_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

add_compile_options(-Wall -Wextra)
if(CARDPING_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

add_library(cardping_core STATIC src/canvas.cpp src/fonts.cpp src/game.cpp src/keys.cpp src/view.cpp)
target_include_directories(cardping_core PUBLIC src)

add_executable(cardping src/main.cpp src/device.cpp src/net.cpp)
target_link_libraries(cardping PRIVATE cardping_core)
include(cmake/package.cmake)

if(CARDPING_BUILD_TESTS)
  enable_testing()
  add_executable(cardping_tests tests/tests.cpp)
  target_link_libraries(cardping_tests PRIVATE cardping_core)
  add_test(NAME cardping_tests COMMAND cardping_tests)
endif()
