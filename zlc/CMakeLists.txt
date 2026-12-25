cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ZLC_VERSION)
string(STRIP "${ZLC_VERSION}" ZLC_VERSION)
project(zlc VERSION ${ZLC_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(ZLC_BUILD_APP "Build the LVGL application" ON)
option(ZLC_BUILD_TESTS "Build the unit tests" ON)
option(ZLC_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
# A device build without libmpv plays nothing, so it is an error there.
if(USE_DESKTOP)
  set(_zlc_require_mpv OFF)
else()
  set(_zlc_require_mpv ON)
endif()
option(ZLC_REQUIRE_MPV "Fail the build when libmpv is missing" ${_zlc_require_mpv})

if(ZLC_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(CURL REQUIRED)

# JSON: the system package when present (Debian: nlohmann-json3-dev), else a pinned download.
find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
  include(FetchContent)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

pkg_check_modules(MPV IMPORTED_TARGET mpv)

# Playback, shared with the other video apps.
set(ZLC_VIDEO "${CMAKE_CURRENT_SOURCE_DIR}/../shared/video")

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(zlc_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/core/picture.cpp
  src/net/http.cpp
  src/media/files.cpp
  src/media/playlist.cpp
  src/media/drives.cpp
  src/media/probe.cpp
  src/store/config.cpp
  ${ZLC_VIDEO}/hls.cpp
  ${ZLC_VIDEO}/player.cpp
  ${ZLC_VIDEO}/remote.cpp
  src/platform/keys.cpp)
target_include_directories(zlc_core PUBLIC src "${ZLC_VIDEO}/..")
target_include_directories(zlc_core SYSTEM PRIVATE third_party)
target_compile_definitions(zlc_core PUBLIC ZLC_VERSION="${PROJECT_VERSION}" APP_NAMESPACE=zlc APP_NAME="ZLC" APP_ENV="ZLC_")
target_link_libraries(zlc_core PUBLIC nlohmann_json::nlohmann_json CURL::libcurl Threads::Threads)
target_compile_options(zlc_core PRIVATE -Wall -Wextra)
if(MPV_FOUND)
  target_sources(zlc_core PRIVATE ${ZLC_VIDEO}/curtain.cpp ${ZLC_VIDEO}/wayland.cpp)
  # All that needs libmpv. The Zero takes seconds to load that, so the app itself does without.
  add_executable(zlc-player src/player_main.cpp ${ZLC_VIDEO}/alsa_monitor.cpp ${ZLC_VIDEO}/decoder_memory.cpp ${ZLC_VIDEO}/engine.cpp ${ZLC_VIDEO}/subtitles.cpp)
  target_link_libraries(zlc-player PRIVATE zlc_core PkgConfig::MPV ${CMAKE_DL_LIBS})
  set_target_properties(zlc-player PROPERTIES ENABLE_EXPORTS ON)  # for subtitles.cpp and decoder_memory.cpp
  target_compile_options(zlc-player PRIVATE -Wall -Wextra)
  target_compile_definitions(zlc-player PRIVATE APP_WITH_MPV=1)
  target_compile_definitions(zlc_core PRIVATE APP_WITH_MPV=1)
  message(STATUS "ZLC: playback with libmpv")
elseif(ZLC_REQUIRE_MPV)
  message(FATAL_ERROR "ZLC: libmpv (mpv.pc) not found. Install libmpv-dev in the sysroot (tools/make-sysroot.sh).")
else()
  target_compile_definitions(zlc_core PRIVATE APP_WITH_MPV=0)
  message(WARNING "ZLC: libmpv not found, nothing can be played")
endif()

if(ZLC_BUILD_APP)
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

  set(ZLC_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/images.cpp
    src/ui/script.cpp
    src/ui/equalizer.cpp
    src/ui/screens/home.cpp
    src/ui/screens/list.cpp
    src/ui/screens/menus.cpp
    src/ui/screens/player.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND ZLC_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND ZLC_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(zlc ${ZLC_APP_SOURCES})
  target_link_libraries(zlc PRIVATE zlc_core lvgl)
  target_compile_options(zlc PRIVATE -Wall -Wextra)
  target_compile_definitions(zlc PRIVATE ZLC_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(zlc PRIVATE SDL2::SDL2)
    else()
      target_include_directories(zlc PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(zlc PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    # Readable backtraces in crash reports.
    target_link_options(zlc PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(ZLC_BUILD_TESTS)
  enable_testing()
  add_executable(zlc_tests tests/tests.cpp ${ZLC_VIDEO}/subtitles.cpp)
  target_link_libraries(zlc_tests PRIVATE zlc_core ${CMAKE_DL_LIBS})
  add_test(NAME zlc_tests COMMAND zlc_tests)
endif()
