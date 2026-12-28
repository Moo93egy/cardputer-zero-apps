cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" LABDASH_VERSION)
string(STRIP "${LABDASH_VERSION}" LABDASH_VERSION)

project(labdash VERSION ${LABDASH_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# USE_DESKTOP=ON: SDL simulator. OFF: the device (Linux framebuffer + evdev).
option(USE_DESKTOP "Build the SDL desktop simulator" ON)
option(LABDASH_BUILD_APP "Build the LVGL application" ON)
option(LABDASH_BUILD_TESTS "Build the unit tests" ON)

include(FetchContent)
find_package(Threads REQUIRED)
find_package(CURL REQUIRED)

find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# Core: config, HTTP, widgets, poller. No LVGL, so it is unit tested on any host.
add_library(labdash_core STATIC
  src/core/config.cpp
  src/core/format.cpp
  src/core/http.cpp
  src/core/http_curl.cpp
  src/core/poller.cpp
  src/core/services.cpp
  src/core/truenas_api.cpp
  src/core/websocket.cpp
  src/core/widget.cpp
  src/core/widgets/adguard.cpp
  src/core/widgets/arr.cpp
  src/core/widgets/checks.cpp
  src/core/widgets/docker.cpp
  src/core/widgets/hermes.cpp
  src/core/widgets/homeassistant.cpp
  src/core/widgets/jellyfin.cpp
  src/core/widgets/jellyseerr.cpp
  src/core/widgets/pihole.cpp
  src/core/widgets/proxmox.cpp
  src/core/widgets/qbittorrent.cpp
  src/core/widgets/truenas.cpp
  src/core/widgets/uptime_kuma.cpp
  src/core/widgets/wazuh.cpp)
target_compile_definitions(labdash_core PRIVATE LABDASH_UA_VERSION="${PROJECT_VERSION}")
target_include_directories(labdash_core PUBLIC src)
target_link_libraries(labdash_core PUBLIC nlohmann_json::nlohmann_json CURL::libcurl Threads::Threads)
target_compile_options(labdash_core PRIVATE -Wall -Wextra)

if(LABDASH_BUILD_APP)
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
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  set(LABDASH_APP_SOURCES src/app/main.cpp src/app/keys.cpp src/app/ui.cpp src/app/theme.cpp src/app/wizard.cpp
    src/app/platform_common.cpp)
  if(USE_DESKTOP)
    list(APPEND LABDASH_APP_SOURCES src/app/platform_sdl.cpp)
  else()
    list(APPEND LABDASH_APP_SOURCES src/app/platform_fb.cpp)
  endif()
  add_executable(labdash ${LABDASH_APP_SOURCES})
  target_link_libraries(labdash PRIVATE labdash_core lvgl)
  target_compile_definitions(labdash PRIVATE LABDASH_VERSION="${PROJECT_VERSION}")
  target_compile_options(labdash PRIVATE -Wall -Wextra)
  if(USE_DESKTOP)
    # The simulator reads fonts and demo data from the source tree.
    target_compile_definitions(labdash PRIVATE LABDASH_SOURCE_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets")
    if(TARGET SDL2::SDL2)
      target_link_libraries(labdash PRIVATE SDL2::SDL2)
    else()
      target_include_directories(labdash PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(labdash PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    include(cmake/package.cmake)
  endif()
endif()

if(LABDASH_BUILD_TESTS)
  enable_testing()
  add_executable(labdash_tests tests/test_main.cpp)
  target_link_libraries(labdash_tests PRIVATE labdash_core)
  target_compile_definitions(labdash_tests PRIVATE LABDASH_DEMO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/demo")
  add_test(NAME labdash_tests COMMAND labdash_tests)
endif()
