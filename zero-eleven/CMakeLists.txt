cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ZEROELEVEN_VERSION)
string(STRIP "${ZEROELEVEN_VERSION}" ZEROELEVEN_VERSION)
project(zeroeleven VERSION ${ZEROELEVEN_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(ZEROELEVEN_BUILD_TESTS "Build the unit tests" ON)
option(ZEROELEVEN_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

add_compile_options(-Wall -Wextra -ffp-contract=off)  # the same numbers from every compiler
if(ZEROELEVEN_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

# The rules and the computer players: no graphics, no devices.
add_library(zeroeleven_sim STATIC src/ai.cpp src/sim.cpp src/squads.cpp src/teams.cpp)
target_include_directories(zeroeleven_sim PUBLIC src)

add_library(zeroeleven_core STATIC src/audio.cpp src/body.cpp src/buttons.cpp src/cup.cpp src/font_data.cpp src/font_sharp.cpp src/game.cpp src/gl.cpp src/link.cpp src/pad.cpp src/render.cpp src/rollback.cpp src/settings.cpp src/setup.cpp)
target_link_libraries(zeroeleven_core PUBLIC zeroeleven_sim Threads::Threads ${CMAKE_DL_LIBS})

add_executable(zeroeleven src/main.cpp src/device.cpp src/net.cpp src/tv.cpp src/tv_kms.cpp src/tv_wayland.cpp)
target_compile_definitions(zeroeleven PRIVATE ZEROELEVEN_VERSION="${PROJECT_VERSION}")
target_link_libraries(zeroeleven PRIVATE zeroeleven_core)
include(cmake/package.cmake)

if(ZEROELEVEN_BUILD_TESTS)
  enable_testing()
  add_executable(zeroeleven_tests tests/tests.cpp)
  target_link_libraries(zeroeleven_tests PRIVATE zeroeleven_core)
  add_test(NAME zeroeleven_tests COMMAND zeroeleven_tests)
  add_executable(zeroeleven_net_tests tests/net_tests.cpp)
  target_link_libraries(zeroeleven_net_tests PRIVATE zeroeleven_core)
  add_test(NAME zeroeleven_net_tests COMMAND zeroeleven_net_tests)
  # By hand: how even the levels are, and pictures of every screen.
  add_executable(zeroeleven_balance tests/balance.cpp)
  target_link_libraries(zeroeleven_balance PRIVATE zeroeleven_sim)
  add_executable(zeroeleven_pictures tests/pictures.cpp)
  target_link_libraries(zeroeleven_pictures PRIVATE zeroeleven_core)
endif()
