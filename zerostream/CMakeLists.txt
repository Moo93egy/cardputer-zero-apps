cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ZEROSTREAM_VERSION)
string(STRIP "${ZEROSTREAM_VERSION}" ZEROSTREAM_VERSION)
project(zerostream VERSION ${ZEROSTREAM_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(ZEROSTREAM_BUILD_APP "Build the LVGL application" ON)
option(ZEROSTREAM_BUILD_TESTS "Build the unit tests" ON)
option(ZEROSTREAM_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
# A device build without libmpv plays nothing (only the demo engine), so it is an error there.
if(USE_DESKTOP)
  set(_zerostream_require_mpv OFF)
else()
  set(_zerostream_require_mpv ON)
endif()
option(ZEROSTREAM_REQUIRE_MPV "Fail the build when libmpv is missing" ${_zerostream_require_mpv})

if(ZEROSTREAM_SANITIZE)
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
set(ZEROSTREAM_VIDEO "${CMAKE_CURRENT_SOURCE_DIR}/../shared/video")

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(zerostream_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/core/picture.cpp
  src/net/http.cpp
  src/net/url.cpp
  src/net/phone_page.cpp
  src/media/models.cpp
  src/media/entry_json.cpp
  src/ext/sha256.cpp
  src/ext/repository.cpp
  src/ext/host.cpp
  src/source/archive.cpp
  src/source/extension.cpp
  src/source/catalog.cpp
  src/store/config.cpp
  src/player/fake.cpp
  ${ZEROSTREAM_VIDEO}/hls.cpp
  ${ZEROSTREAM_VIDEO}/player.cpp
  ${ZEROSTREAM_VIDEO}/remote.cpp
  src/platform/keys.cpp)
target_include_directories(zerostream_core PUBLIC src "${ZEROSTREAM_VIDEO}/..")
target_include_directories(zerostream_core SYSTEM PRIVATE third_party)
target_compile_definitions(zerostream_core PUBLIC ZEROSTREAM_VERSION="${PROJECT_VERSION}" APP_NAMESPACE=zerostream APP_NAME="ZeroStream" APP_ENV="ZEROSTREAM_")
target_link_libraries(zerostream_core PUBLIC nlohmann_json::nlohmann_json CURL::libcurl Threads::Threads)
target_compile_options(zerostream_core PRIVATE -Wall -Wextra)
if(MPV_FOUND)
  target_sources(zerostream_core PRIVATE ${ZEROSTREAM_VIDEO}/curtain.cpp ${ZEROSTREAM_VIDEO}/wayland.cpp)
  # All that needs libmpv. The Zero takes seconds to load that, so the app itself does without.
  add_executable(zerostream-player src/player_main.cpp ${ZEROSTREAM_VIDEO}/alsa_monitor.cpp ${ZEROSTREAM_VIDEO}/decoder_memory.cpp ${ZEROSTREAM_VIDEO}/engine.cpp ${ZEROSTREAM_VIDEO}/subtitles.cpp)
  target_link_libraries(zerostream-player PRIVATE zerostream_core PkgConfig::MPV ${CMAKE_DL_LIBS})
  set_target_properties(zerostream-player PROPERTIES ENABLE_EXPORTS ON)  # for subtitles.cpp and decoder_memory.cpp
  target_compile_options(zerostream-player PRIVATE -Wall -Wextra)
  target_compile_definitions(zerostream-player PRIVATE APP_WITH_MPV=1)
  target_compile_definitions(zerostream_core PRIVATE APP_WITH_MPV=1)
  message(STATUS "ZeroStream: playback with libmpv")
elseif(ZEROSTREAM_REQUIRE_MPV)
  message(FATAL_ERROR "ZeroStream: libmpv (mpv.pc) not found. Install libmpv-dev in the sysroot (tools/make-sysroot.sh).")
else()
  target_compile_definitions(zerostream_core PRIVATE APP_WITH_MPV=0)
  message(WARNING "ZeroStream: libmpv not found, only the demo player is built")
endif()

if(ZEROSTREAM_BUILD_APP)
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

  set(ZEROSTREAM_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/images.cpp
    src/ui/script.cpp
    src/ui/demo_server.cpp
    src/ui/tabs.cpp
    src/ui/screens/browse.cpp
    src/ui/screens/details.cpp
    src/ui/screens/extensions.cpp
    src/ui/screens/settings.cpp
    src/ui/screens/player.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND ZEROSTREAM_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND ZEROSTREAM_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(zerostream ${ZEROSTREAM_APP_SOURCES})
  target_link_libraries(zerostream PRIVATE zerostream_core lvgl)
  target_compile_options(zerostream PRIVATE -Wall -Wextra)
  target_compile_definitions(zerostream PRIVATE ZEROSTREAM_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(zerostream PRIVATE SDL2::SDL2)
    else()
      target_include_directories(zerostream PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(zerostream PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    # Readable backtraces in crash reports.
    target_link_options(zerostream PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(ZEROSTREAM_BUILD_TESTS)
  enable_testing()
  add_executable(zerostream_tests tests/tests.cpp)
  target_link_libraries(zerostream_tests PRIVATE zerostream_core)
  add_test(NAME zerostream_tests COMMAND zerostream_tests)
endif()
