cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" SMARTZEROS_VERSION)
string(STRIP "${SMARTZEROS_VERSION}" SMARTZEROS_VERSION)
project(smartzeros VERSION ${SMARTZEROS_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(SMARTZEROS_BUILD_APP "Build the LVGL application" ON)
option(SMARTZEROS_BUILD_TESTS "Build the unit tests" ON)
option(SMARTZEROS_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
# A device build without libmpv plays nothing (only the demo engine), so it is an error there.
if(USE_DESKTOP)
  set(_smartzeros_require_mpv OFF)
else()
  set(_smartzeros_require_mpv ON)
endif()
option(SMARTZEROS_REQUIRE_MPV "Fail the build when libmpv is missing" ${_smartzeros_require_mpv})

if(SMARTZEROS_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)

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
set(SMARTZEROS_VIDEO "${CMAKE_CURRENT_SOURCE_DIR}/../shared/video")

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(smartzeros_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/core/picture.cpp
  src/net/http.cpp
  src/net/url.cpp
  src/iptv/models.cpp
  src/iptv/source.cpp
  src/store/config.cpp
  src/player/fake.cpp
  ${SMARTZEROS_VIDEO}/hls.cpp
  ${SMARTZEROS_VIDEO}/player.cpp
  ${SMARTZEROS_VIDEO}/remote.cpp
  src/platform/keys.cpp)
target_include_directories(smartzeros_core PUBLIC src "${SMARTZEROS_VIDEO}/..")
target_include_directories(smartzeros_core SYSTEM PRIVATE third_party)
target_compile_definitions(smartzeros_core PUBLIC SMARTZEROS_VERSION="${PROJECT_VERSION}" APP_NAMESPACE=smartzeros APP_NAME="SmartZeros" APP_ENV="SMARTZEROS_")
target_link_libraries(smartzeros_core PUBLIC nlohmann_json::nlohmann_json CURL::libcurl ZLIB::ZLIB Threads::Threads)
target_compile_options(smartzeros_core PRIVATE -Wall -Wextra)
if(MPV_FOUND)
  target_sources(smartzeros_core PRIVATE ${SMARTZEROS_VIDEO}/curtain.cpp ${SMARTZEROS_VIDEO}/wayland.cpp)
  target_compile_definitions(smartzeros_core PRIVATE APP_WITH_MPV=1)
  # All that needs libmpv. The Zero takes seconds to load that, so the app itself does without.
  add_executable(smartzeros-player src/player_main.cpp ${SMARTZEROS_VIDEO}/alsa_monitor.cpp ${SMARTZEROS_VIDEO}/decoder_memory.cpp
                 ${SMARTZEROS_VIDEO}/engine.cpp ${SMARTZEROS_VIDEO}/subtitles.cpp)
  target_link_libraries(smartzeros-player PRIVATE smartzeros_core PkgConfig::MPV ${CMAKE_DL_LIBS})
  set_target_properties(smartzeros-player PROPERTIES ENABLE_EXPORTS ON)  # for subtitles.cpp and decoder_memory.cpp
  target_compile_options(smartzeros-player PRIVATE -Wall -Wextra)
  target_compile_definitions(smartzeros-player PRIVATE APP_WITH_MPV=1)
  message(STATUS "SmartZeros: playback with libmpv")
elseif(SMARTZEROS_REQUIRE_MPV)
  message(FATAL_ERROR "SmartZeros: libmpv (mpv.pc) not found. Install libmpv-dev in the sysroot (tools/make-sysroot.sh).")
else()
  target_compile_definitions(smartzeros_core PRIVATE APP_WITH_MPV=0)
  message(WARNING "SmartZeros: libmpv not found, only the demo player is built")
endif()

if(SMARTZEROS_BUILD_APP)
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

  set(SMARTZEROS_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/images.cpp
    src/ui/script.cpp
    src/ui/demo_server.cpp
    src/ui/screens/profiles.cpp
    src/ui/screens/dashboard.cpp
    src/ui/screens/live.cpp
    src/ui/screens/vod.cpp
    src/ui/screens/lists.cpp
    src/ui/screens/player.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND SMARTZEROS_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND SMARTZEROS_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(smartzeros ${SMARTZEROS_APP_SOURCES})
  target_link_libraries(smartzeros PRIVATE smartzeros_core lvgl)
  target_compile_options(smartzeros PRIVATE -Wall -Wextra)
  target_compile_definitions(smartzeros PRIVATE SMARTZEROS_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(smartzeros PRIVATE SDL2::SDL2)
    else()
      target_include_directories(smartzeros PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(smartzeros PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    # Readable backtraces in crash reports.
    target_link_options(smartzeros PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(SMARTZEROS_BUILD_TESTS)
  enable_testing()
  add_executable(smartzeros_tests tests/tests.cpp)
  target_link_libraries(smartzeros_tests PRIVATE smartzeros_core)
  add_test(NAME smartzeros_tests COMMAND smartzeros_tests)
endif()
