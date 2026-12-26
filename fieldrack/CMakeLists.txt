cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" FIELDRACK_VERSION)
string(STRIP "${FIELDRACK_VERSION}" FIELDRACK_VERSION)
project(fieldrack VERSION ${FIELDRACK_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(FIELDRACK_BUILD_APP "Build the LVGL application" ON)
option(FIELDRACK_BUILD_TESTS "Build the unit tests" ON)
option(FIELDRACK_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(FIELDRACK_SANITIZE)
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

include(FetchContent)
set(PUGIXML_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(pugixml
  URL https://github.com/zeux/pugixml/releases/download/v1.15/pugixml-1.15.tar.gz
  URL_HASH SHA256=655ade57fa703fb421c2eb9a0113b5064bddb145d415dd1f88c79353d90d511a)
FetchContent_MakeAvailable(pugixml)

# OPC UA (MPL-2.0), with OpenSSL for encrypted connections.
find_package(OpenSSL REQUIRED)
set(UA_ENABLE_ENCRYPTION OPENSSL CACHE STRING "" FORCE)
set(UA_LOGLEVEL 400 CACHE STRING "" FORCE)
set(UA_ENABLE_PUBSUB OFF CACHE BOOL "" FORCE)
set(UA_ENABLE_HISTORIZING OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(open62541
  GIT_REPOSITORY https://github.com/open62541/open62541.git
  GIT_TAG v1.5.11
  GIT_SHALLOW TRUE
  GIT_SUBMODULES ""
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(open62541)

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(fieldrack_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/core/files.cpp
  src/core/store.cpp
  src/net/net.cpp
  src/sim/signal.cpp
  src/sim/profile.cpp
  src/sim/engine.cpp
  src/modbus/pdu.cpp
  src/modbus/serial.cpp
  src/modbus/slave.cpp
  src/modbus/master.cpp
  src/opcua/common.cpp
  src/opcua/server.cpp
  src/opcua/client.cpp
  src/dcom/ndr.cpp
  src/dcom/ntlm.cpp
  src/dcom/rpc.cpp
  src/dcom/orpc.cpp
  src/opcda/common.cpp
  src/opcda/da_server.cpp
  src/opcda/da_client.cpp
  src/opcda/ae_client.cpp
  src/profinet/wire.cpp
  src/profinet/gsdml.cpp
  src/profinet/runtime.cpp
  src/profinet/service.cpp
  src/profinet/device.cpp
  src/profinet/controller.cpp
  src/profinet/discover.cpp
  src/platform/keys.cpp)
target_include_directories(fieldrack_core PUBLIC src)
target_compile_definitions(fieldrack_core PUBLIC FIELDRACK_VERSION="${PROJECT_VERSION}")
target_link_libraries(fieldrack_core PUBLIC nlohmann_json::nlohmann_json pugixml::pugixml open62541 OpenSSL::Crypto Threads::Threads)
target_compile_options(fieldrack_core PRIVATE -Wall -Wextra)

if(FIELDRACK_BUILD_APP)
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

  set(FIELDRACK_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/screens/home.cpp
    src/ui/screens/config.cpp
    src/ui/screens/signals.cpp
    src/ui/signal_table.cpp
    src/ui/screens/network.cpp src/ui/screens/device.cpp src/ui/screens/browse.cpp src/ui/screens/events.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND FIELDRACK_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND FIELDRACK_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(fieldrack ${FIELDRACK_APP_SOURCES})
  target_link_libraries(fieldrack PRIVATE fieldrack_core lvgl)
  target_compile_options(fieldrack PRIVATE -Wall -Wextra)
  target_compile_definitions(fieldrack PRIVATE FIELDRACK_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(fieldrack PRIVATE SDL2::SDL2)
    else()
      target_include_directories(fieldrack PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(fieldrack PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(fieldrack PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(FIELDRACK_BUILD_TESTS)
  enable_testing()
  add_executable(fieldrack_tests tests/tests.cpp)
  target_link_libraries(fieldrack_tests PRIVATE fieldrack_core)
  target_compile_definitions(fieldrack_tests PRIVATE FIELDRACK_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
  # Runs one configuration without the screen: for tests against other Modbus and PROFINET software.
  add_executable(fieldrack_run tests/run.cpp)
  target_link_libraries(fieldrack_run PRIVATE fieldrack_core)
  # The other end for OPC DA's calls back and for OPC AE.
  add_executable(fieldrack_opc_partner tests/opc_partner.cpp)
  target_link_libraries(fieldrack_opc_partner PRIVATE fieldrack_core)
  add_test(NAME fieldrack_tests COMMAND fieldrack_tests)
endif()
