cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" PACKETZERO_VERSION)
string(STRIP "${PACKETZERO_VERSION}" PACKETZERO_VERSION)
project(packetzero VERSION ${PACKETZERO_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(PACKETZERO_BUILD_APP "Build the LVGL application" ON)
option(PACKETZERO_BUILD_TESTS "Build the unit tests" ON)
option(PACKETZERO_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(PACKETZERO_SANITIZE)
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
add_library(packetzero_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/cap/dissect.cpp
  src/cap/packets.cpp
  src/cap/filter.cpp
  src/cap/capture.cpp
  src/cap/demo.cpp
  src/cap/system.cpp
  src/store/config.cpp
  src/platform/keys.cpp)
target_include_directories(packetzero_core PUBLIC src ${PCAP_INCLUDE_DIR})
target_compile_definitions(packetzero_core PUBLIC PACKETZERO_VERSION="${PROJECT_VERSION}")
target_link_libraries(packetzero_core PUBLIC nlohmann_json::nlohmann_json ${PCAP_LIBRARY} Threads::Threads)
target_compile_options(packetzero_core PRIVATE -Wall -Wextra)

if(PACKETZERO_BUILD_APP)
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

  set(PACKETZERO_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/screens/start.cpp
    src/ui/screens/capture.cpp
    src/ui/screens/detail.cpp
    src/ui/screens/stats.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND PACKETZERO_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND PACKETZERO_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(packetzero ${PACKETZERO_APP_SOURCES})
  target_link_libraries(packetzero PRIVATE packetzero_core lvgl)
  target_compile_options(packetzero PRIVATE -Wall -Wextra)
  target_compile_definitions(packetzero PRIVATE PACKETZERO_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(packetzero PRIVATE SDL2::SDL2)
    else()
      target_include_directories(packetzero PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(packetzero PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(packetzero PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(PACKETZERO_BUILD_TESTS)
  enable_testing()
  add_executable(packetzero_tests tests/tests.cpp)
  target_link_libraries(packetzero_tests PRIVATE packetzero_core)
  add_test(NAME packetzero_tests COMMAND packetzero_tests)
endif()
