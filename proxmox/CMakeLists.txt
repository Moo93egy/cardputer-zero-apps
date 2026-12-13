cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" PROXZERO_VERSION)
string(STRIP "${PROXZERO_VERSION}" PROXZERO_VERSION)
project(proxzero VERSION ${PROXZERO_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(PROXZERO_BUILD_APP "Build the LVGL application" ON)
option(PROXZERO_BUILD_TESTS "Build the unit tests" ON)
option(PROXZERO_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(PROXZERO_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)
find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(OpenSSL REQUIRED)

find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
  include(FetchContent)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(proxzero_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/net/http.cpp
  src/net/url.cpp
  src/net/tls.cpp
  src/net/websocket.cpp
  src/pve/client.cpp
  src/pve/format.cpp
  src/pve/term.cpp
  src/pve/rfb.cpp
  src/pve/console.cpp
  src/demo/demo_server.cpp
  src/demo/demo_console.cpp
  src/store/config.cpp
  src/platform/keys.cpp)
target_include_directories(proxzero_core PUBLIC src)
target_compile_definitions(proxzero_core PUBLIC PROXZERO_VERSION="${PROJECT_VERSION}")
target_link_libraries(proxzero_core PUBLIC nlohmann_json::nlohmann_json CURL::libcurl ZLIB::ZLIB OpenSSL::Crypto Threads::Threads)
target_compile_options(proxzero_core PRIVATE -Wall -Wextra)

if(PROXZERO_BUILD_APP)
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

  set(PROXZERO_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/screens/servers.cpp
    src/ui/screens/home.cpp
    src/ui/screens/guest.cpp
    src/ui/screens/node.cpp
    src/ui/screens/lists.cpp
    src/ui/screens/graph.cpp
    src/ui/screens/console.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND PROXZERO_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND PROXZERO_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(proxzero ${PROXZERO_APP_SOURCES})
  target_link_libraries(proxzero PRIVATE proxzero_core lvgl)
  target_compile_options(proxzero PRIVATE -Wall -Wextra)
  target_compile_definitions(proxzero PRIVATE PROXZERO_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(proxzero PRIVATE SDL2::SDL2)
    else()
      target_include_directories(proxzero PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(proxzero PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(proxzero PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(PROXZERO_BUILD_TESTS)
  enable_testing()
  add_executable(proxzero_tests tests/tests.cpp)
  target_link_libraries(proxzero_tests PRIVATE proxzero_core)
  add_test(NAME proxzero_tests COMMAND proxzero_tests)
endif()
