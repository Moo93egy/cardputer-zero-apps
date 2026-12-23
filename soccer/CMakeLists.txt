cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ZEROKICK_VERSION)
string(STRIP "${ZEROKICK_VERSION}" ZEROKICK_VERSION)
project(zerokick VERSION ${ZEROKICK_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(ZEROKICK_BUILD_TESTS "Build the unit tests" ON)
option(ZEROKICK_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

add_compile_options(-Wall -Wextra -ffp-contract=off)  # the same numbers from every compiler
if(ZEROKICK_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

# The rules and the computer players: no graphics, no devices.
add_library(zerokick_sim STATIC src/ai.cpp src/sim.cpp src/teams.cpp)
target_include_directories(zerokick_sim PUBLIC src)

add_library(zerokick_core STATIC src/audio.cpp src/body.cpp src/buttons.cpp src/cup.cpp src/font_data.cpp src/font_sharp.cpp src/game.cpp src/gl.cpp src/link.cpp src/pad.cpp src/render.cpp src/rollback.cpp)
target_link_libraries(zerokick_core PUBLIC zerokick_sim Threads::Threads ${CMAKE_DL_LIBS})

add_executable(zerokick src/main.cpp src/device.cpp src/net.cpp src/tv.cpp src/tv_kms.cpp src/tv_wayland.cpp)
target_compile_definitions(zerokick PRIVATE ZEROKICK_VERSION="${PROJECT_VERSION}")
target_link_libraries(zerokick PRIVATE zerokick_core)
include(cmake/package.cmake)

if(ZEROKICK_BUILD_TESTS)
  enable_testing()
  add_executable(zerokick_tests tests/tests.cpp)
  target_link_libraries(zerokick_tests PRIVATE zerokick_core)
  add_test(NAME zerokick_tests COMMAND zerokick_tests)
  add_executable(zerokick_net_tests tests/net_tests.cpp)
  target_link_libraries(zerokick_net_tests PRIVATE zerokick_core)
  add_test(NAME zerokick_net_tests COMMAND zerokick_net_tests)
  # By hand: how even the levels are, and pictures of every screen.
  add_executable(zerokick_balance tests/balance.cpp)
  target_link_libraries(zerokick_balance PRIVATE zerokick_sim)
  add_executable(zerokick_pictures tests/pictures.cpp)
  target_link_libraries(zerokick_pictures PRIVATE zerokick_core)
endif()
