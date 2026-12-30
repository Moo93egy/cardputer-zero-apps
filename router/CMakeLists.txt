cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ZEROROUTER_VERSION)
string(STRIP "${ZEROROUTER_VERSION}" ZEROROUTER_VERSION)
project(zerorouter VERSION ${ZEROROUTER_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(ZEROROUTER_BUILD_APP "Build the LVGL application" ON)
option(ZEROROUTER_BUILD_TESTS "Build the unit tests" ON)
option(ZEROROUTER_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(ZEROROUTER_SANITIZE)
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
add_library(zerorouter_core STATIC
  src/core/log.cpp
  src/net/ip.cpp
  src/net/loop.cpp
  src/net/env.cpp
  src/router/config.cpp
  src/router/plan.cpp
  src/router/remote.cpp
  src/router/router.cpp
  src/web/auth.cpp
  src/web/http.cpp
  src/ui/link.cpp
  src/daemon/store.cpp
  src/daemon/control.cpp)
target_include_directories(zerorouter_core PUBLIC src)
target_compile_definitions(zerorouter_core PUBLIC ZEROROUTER_VERSION="${PROJECT_VERSION}")
target_link_libraries(zerorouter_core PUBLIC nlohmann_json::nlohmann_json Threads::Threads)
target_compile_options(zerorouter_core PRIVATE -Wall -Wextra)

# The background programs. They load no graphics libraries, so they stay small.
add_executable(zerorouterd src/daemon/main.cpp)
add_executable(zerorouter-agent src/agent/main.cpp)
set(ZEROROUTER_PAGE "${CMAKE_CURRENT_BINARY_DIR}/page/web/files.h")
add_custom_command(OUTPUT "${ZEROROUTER_PAGE}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${ZEROROUTER_PAGE}" "-DDIR=${CMAKE_CURRENT_SOURCE_DIR}/src/web/page" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake"
  DEPENDS cmake/embed.cmake src/web/page/index.html src/web/page/style.css src/web/page/app.js VERBATIM)
add_executable(zerorouter-web src/web/main.cpp "${ZEROROUTER_PAGE}")
target_include_directories(zerorouter-web PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/page")
foreach(program zerorouterd zerorouter-agent zerorouter-web)
  target_link_libraries(${program} PRIVATE zerorouter_core)
  target_compile_options(${program} PRIVATE -Wall -Wextra)
endforeach()

if(ZEROROUTER_BUILD_APP)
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

  set(ZEROROUTER_APP_SOURCES
    src/main.cpp
    src/core/crash.cpp
    src/core/worker.cpp
    src/platform/keys.cpp
    src/ui/demo.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/common.cpp
    src/ui/screens/home.cpp
    src/ui/screens/setup.cpp
    src/ui/screens/connect.cpp
    src/ui/screens/traffic.cpp
    src/ui/screens/ports.cpp
    src/ui/screens/remote.cpp
    src/ui/screens/networks.cpp
    src/ui/screens/machines.cpp
    src/ui/screens/rules.cpp
    src/ui/screens/routes.cpp
    src/ui/screens/settings.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND ZEROROUTER_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND ZEROROUTER_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(zerorouter ${ZEROROUTER_APP_SOURCES})
  target_link_libraries(zerorouter PRIVATE zerorouter_core lvgl)
  target_compile_options(zerorouter PRIVATE -Wall -Wextra)
  target_compile_definitions(zerorouter PRIVATE ZEROROUTER_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(zerorouter PRIVATE SDL2::SDL2)
    else()
      target_include_directories(zerorouter PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(zerorouter PRIVATE ${SDL2_LIBRARIES})
    endif()
    add_executable(zerorouter-demo tools/demo_service.cpp src/ui/demo.cpp)
    target_link_libraries(zerorouter-demo PRIVATE zerorouter_core lvgl)
  else()
    target_link_options(zerorouter PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(ZEROROUTER_BUILD_TESTS)
  enable_testing()
  add_executable(zerorouter_tests tests/tests.cpp)
  target_link_libraries(zerorouter_tests PRIVATE zerorouter_core)
  add_test(NAME zerorouter_tests COMMAND zerorouter_tests)
endif()
