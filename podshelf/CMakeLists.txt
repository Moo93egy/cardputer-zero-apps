cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" PODSHELF_VERSION)
string(STRIP "${PODSHELF_VERSION}" PODSHELF_VERSION)

project(PodShelf VERSION ${PODSHELF_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(PODSHELF_BUILD_TESTS "Build the unit tests" ON)
option(PODSHELF_BUILD_APP "Build the LVGL application" ON)
# USE_DESKTOP=ON builds the SDL simulator. OFF builds for the device (Linux fbdev + evdev).
option(USE_DESKTOP "Build the SDL desktop simulator" ON)

include(FetchContent)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
FetchContent_MakeAvailable(nlohmann_json)

FetchContent_Declare(pugixml
  GIT_REPOSITORY https://github.com/zeux/pugixml.git
  GIT_TAG v1.14
  GIT_SHALLOW TRUE)
set(PUGIXML_NO_EXCEPTIONS ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(pugixml)

find_package(CURL REQUIRED)
find_package(Threads REQUIRED)

# Core: feeds, search, Audiobookshelf API, saved state. No LVGL, so it is unit tested on any host.
add_library(podshelf_core STATIC
  src/core/abs.cpp
  src/core/demo.cpp
  src/core/downloads.cpp
  src/core/http_curl.cpp
  src/core/rss.cpp
  src/core/search.cpp
  src/core/state.cpp
  src/core/text.cpp)
target_include_directories(podshelf_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(podshelf_core PUBLIC nlohmann_json::nlohmann_json pugixml::pugixml CURL::libcurl Threads::Threads)
target_compile_definitions(podshelf_core PUBLIC PODSHELF_VERSION_STRING="${PROJECT_VERSION}")
target_compile_options(podshelf_core PRIVATE -Wall -Wextra)

# Player: mpv over its JSON IPC socket, plus a fake player for the simulator.
add_library(podshelf_player STATIC
  src/player/demo_player.cpp
  src/player/mpv_player.cpp
  src/player/player.cpp)
target_include_directories(podshelf_player PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(podshelf_player PUBLIC podshelf_core)
target_compile_options(podshelf_player PRIVATE -Wall -Wextra)

if(PODSHELF_BUILD_APP)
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
    target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS})
    target_link_libraries(lvgl PUBLIC ${SDL2_LIBRARIES})
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
    set(PODSHELF_PLATFORM_SRC src/platform/platform_sdl.cpp)
  else()
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
    set(PODSHELF_PLATFORM_SRC src/platform/platform_fb.cpp)
  endif()

  add_executable(podshelf
    src/main.cpp
    src/platform/keys.cpp
    src/platform/platform_common.cpp
    ${PODSHELF_PLATFORM_SRC}
    src/ui/app.cpp
    src/ui/screens_abs.cpp
    src/ui/screens_downloads.cpp
    src/ui/screens_home.cpp
    src/ui/screens_player.cpp
    src/ui/screens_podcasts.cpp
    src/ui/widgets.cpp)
  target_include_directories(podshelf PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(podshelf PRIVATE lvgl podshelf_core podshelf_player)
  target_compile_definitions(podshelf PRIVATE PODSHELF_ASSETS_SOURCE_DIR="${PROJECT_SOURCE_DIR}/assets")
  target_compile_options(podshelf PRIVATE -Wall -Wextra -Wno-missing-field-initializers)

  if(NOT USE_DESKTOP)
    include(cmake/package.cmake)
  endif()
endif()

if(PODSHELF_BUILD_TESTS)
  enable_testing()
  add_executable(podshelf_tests tests/test_core.cpp)
  target_link_libraries(podshelf_tests PRIVATE podshelf_core podshelf_player)
  target_compile_definitions(podshelf_tests PRIVATE PODSHELF_TEST_DATA="${PROJECT_SOURCE_DIR}/tests/data")
  add_test(NAME podshelf_tests COMMAND podshelf_tests)
endif()

# Manual mpv check (needs mpv): build/mpv_check a.wav b.wav
add_executable(mpv_check EXCLUDE_FROM_ALL tests/mpv_check.cpp)
target_link_libraries(mpv_check PRIVATE podshelf_player)
add_executable(abs_check EXCLUDE_FROM_ALL tests/abs_check.cpp)
target_link_libraries(abs_check PRIVATE podshelf_player)
