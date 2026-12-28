cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" PORTALPASS_VERSION)
string(STRIP "${PORTALPASS_VERSION}" PORTALPASS_VERSION)
project(portalpass VERSION ${PORTALPASS_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(PORTALPASS_BUILD_APP "Build the LVGL application" ON)
option(PORTALPASS_BUILD_TESTS "Build the unit tests" ON)
option(PORTALPASS_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(PORTALPASS_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)
find_package(CURL REQUIRED)
find_package(PNG REQUIRED)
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
add_library(portalpass_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/core/redact.cpp
  src/net/url.cpp
  src/net/dns.cpp
  src/net/tls.cpp
  src/net/fetch.cpp
  src/net/netinfo.cpp
  src/net/localproxy.cpp
  src/portal/html.cpp
  src/portal/script.cpp
  src/portal/engine.cpp
  src/portal/browser.cpp
  src/demo/demo.cpp
  src/store/config.cpp
  src/platform/keys.cpp)
target_include_directories(portalpass_core PUBLIC src)
target_compile_definitions(portalpass_core PUBLIC PORTALPASS_VERSION="${PROJECT_VERSION}")
target_link_libraries(portalpass_core PUBLIC nlohmann_json::nlohmann_json CURL::libcurl PNG::PNG OpenSSL::Crypto Threads::Threads)
target_compile_options(portalpass_core PRIVATE -Wall -Wextra)

if(PORTALPASS_BUILD_APP)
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

  set(PORTALPASS_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/screens/main.cpp
    src/ui/screens/signin.cpp
    src/ui/screens/browser.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND PORTALPASS_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND PORTALPASS_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(portalpass ${PORTALPASS_APP_SOURCES})
  target_link_libraries(portalpass PRIVATE portalpass_core lvgl)
  target_compile_options(portalpass PRIVATE -Wall -Wextra)
  target_compile_definitions(portalpass PRIVATE PORTALPASS_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(portalpass PRIVATE SDL2::SDL2)
    else()
      target_include_directories(portalpass PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(portalpass PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(portalpass PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(PORTALPASS_BUILD_TESTS)
  enable_testing()
  add_executable(portalpass_tests tests/tests.cpp)
  target_link_libraries(portalpass_tests PRIVATE portalpass_core)
  add_test(NAME portalpass_tests COMMAND portalpass_tests)
endif()
