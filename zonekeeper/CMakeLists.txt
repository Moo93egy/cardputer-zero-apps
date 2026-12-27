cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ZONEKEEPER_VERSION)
string(STRIP "${ZONEKEEPER_VERSION}" ZONEKEEPER_VERSION)
project(zonekeeper VERSION ${ZONEKEEPER_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(ZONEKEEPER_BUILD_APP "Build the LVGL application" ON)
option(ZONEKEEPER_BUILD_TESTS "Build the unit tests" ON)
option(ZONEKEEPER_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(ZONEKEEPER_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
  include(FetchContent)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(zonekeeper_core STATIC
  src/core/log.cpp
  src/dns/wire.cpp
  src/dns/zones.cpp
  src/dns/loop.cpp
  src/dns/env.cpp
  src/dns/server.cpp
  src/daemon/store.cpp
  src/daemon/control.cpp
  src/daemon/wired.cpp)
target_include_directories(zonekeeper_core PUBLIC src)
target_compile_definitions(zonekeeper_core PUBLIC ZONEKEEPER_VERSION="${PROJECT_VERSION}")
target_link_libraries(zonekeeper_core PUBLIC nlohmann_json::nlohmann_json Threads::Threads)
target_compile_options(zonekeeper_core PRIVATE -Wall -Wextra)

# The background name server. It loads no graphics libraries, so it stays small.
add_executable(zonekeeperd src/daemon/main.cpp)
target_link_libraries(zonekeeperd PRIVATE zonekeeper_core)
target_compile_options(zonekeeperd PRIVATE -Wall -Wextra)

if(ZONEKEEPER_BUILD_APP)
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

  set(ZONEKEEPER_APP_SOURCES
    src/main.cpp
    src/core/crash.cpp
    src/core/worker.cpp
    src/platform/keys.cpp
    src/ui/link.cpp
    src/ui/demo.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/screens/home.cpp
    src/ui/screens/machines.cpp
    src/ui/screens/zones.cpp
    src/ui/screens/questions.cpp
    src/ui/screens/network.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND ZONEKEEPER_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND ZONEKEEPER_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(zonekeeper ${ZONEKEEPER_APP_SOURCES})
  target_link_libraries(zonekeeper PRIVATE zonekeeper_core lvgl)
  target_compile_options(zonekeeper PRIVATE -Wall -Wextra)
  target_compile_definitions(zonekeeper PRIVATE ZONEKEEPER_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(zonekeeper PRIVATE SDL2::SDL2)
    else()
      target_include_directories(zonekeeper PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(zonekeeper PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(zonekeeper PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(ZONEKEEPER_BUILD_TESTS)
  enable_testing()
  add_executable(zonekeeper_tests tests/tests.cpp)
  target_link_libraries(zonekeeper_tests PRIVATE zonekeeper_core)
  add_test(NAME zonekeeper_tests COMMAND zonekeeper_tests)
endif()
