cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ZEROSHARK_VERSION)
string(STRIP "${ZEROSHARK_VERSION}" ZEROSHARK_VERSION)
project(zeroshark VERSION ${ZEROSHARK_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(ZEROSHARK_BUILD_APP "Build the LVGL application" ON)
option(ZEROSHARK_BUILD_TESTS "Build the unit tests" ON)
option(ZEROSHARK_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(ZEROSHARK_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)
find_path(PCAP_INCLUDE_DIR pcap/pcap.h REQUIRED)
find_library(PCAP_LIBRARY NAMES pcap REQUIRED)

find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
  include(FetchContent)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(zeroshark_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/cap/dissect.cpp
  src/cap/packets.cpp
  src/cap/filter.cpp
  src/cap/fieldfilter.cpp
  src/cap/follow.cpp
  src/cli/remote.cpp
  src/cap/capture.cpp
  src/cap/demo.cpp
  src/cap/system.cpp
  src/cap/tap.cpp
  src/store/config.cpp
  src/platform/keys.cpp)
target_include_directories(zeroshark_core PUBLIC src ${PCAP_INCLUDE_DIR})
target_compile_definitions(zeroshark_core PUBLIC ZEROSHARK_VERSION="${PROJECT_VERSION}")
target_link_libraries(zeroshark_core PUBLIC nlohmann_json::nlohmann_json ${PCAP_LIBRARY} Threads::Threads)
target_compile_options(zeroshark_core PRIVATE -Wall -Wextra)

if(ZEROSHARK_BUILD_APP)
  include(FetchContent)
  set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
  set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/src/config/lv_conf.h" CACHE PATH "" FORCE)
  FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG v9.5.0
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(lvgl)
  find_package(Freetype REQUIRED)
  target_link_libraries(lvgl PUBLIC Freetype::Freetype)

  set(ZEROSHARK_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/screens/start.cpp
    src/ui/screens/capture.cpp
    src/ui/screens/detail.cpp
    src/ui/screens/stats.cpp
    src/ui/screens/tap.cpp
    src/ui/screens/follow.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND ZEROSHARK_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND ZEROSHARK_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(zeroshark ${ZEROSHARK_APP_SOURCES})
  target_link_libraries(zeroshark PRIVATE zeroshark_core lvgl)
  target_compile_options(zeroshark PRIVATE -Wall -Wextra)
  target_compile_definitions(zeroshark PRIVATE ZEROSHARK_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(zeroshark PRIVATE SDL2::SDL2)
    else()
      target_include_directories(zeroshark PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(zeroshark PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(zeroshark PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(ZEROSHARK_BUILD_TESTS)
  enable_testing()
  add_executable(zeroshark_tests tests/tests.cpp)
  target_link_libraries(zeroshark_tests PRIVATE zeroshark_core)
  add_test(NAME zeroshark_tests COMMAND zeroshark_tests)
  add_executable(zeroshark_taptool tests/taptool.cpp)
  target_link_libraries(zeroshark_taptool PRIVATE zeroshark_core)
  add_executable(zeroshark_dump tests/dumptool.cpp)
  target_link_libraries(zeroshark_dump PRIVATE zeroshark_core)
endif()
