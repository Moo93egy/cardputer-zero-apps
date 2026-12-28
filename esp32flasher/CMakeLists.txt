cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" ESP32FLASHER_VERSION)
string(STRIP "${ESP32FLASHER_VERSION}" ESP32FLASHER_VERSION)
project(esp32flasher VERSION ${ESP32FLASHER_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(ESP32FLASHER_BUILD_APP "Build the LVGL application" ON)
option(ESP32FLASHER_BUILD_TESTS "Build the unit tests" ON)
option(ESP32FLASHER_SANITIZE "Build with AddressSanitizer and UBSan" OFF)

if(ESP32FLASHER_SANITIZE)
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

find_package(ZLIB REQUIRED)

# Espressif's flasher library (Apache-2.0) with its helper programs for every chip.
include(FetchContent)
FetchContent_Declare(esf
  URL https://components-file.espressif.com/components/espressif/esp-serial-flasher/2.2.0/espressif__esp-serial-flasher-v2.2.0.zip
  URL_HASH SHA256=319d5a91d476ca204f027d0c747f56f090bb453b6009d961f7a0ba5120fb166c
  SOURCE_SUBDIR unused)  # only the sources: no eFuse writing is built in, on purpose
FetchContent_MakeAvailable(esf)
file(GLOB ESF_STUBS "${esf_SOURCE_DIR}/src/stubs/*.c")
add_library(esf STATIC
  ${esf_SOURCE_DIR}/src/esp_loader.c
  ${esf_SOURCE_DIR}/src/esp_targets.c
  ${esf_SOURCE_DIR}/src/esp_loader_security.c
  ${esf_SOURCE_DIR}/src/md5_hash.c
  ${esf_SOURCE_DIR}/src/protocol_serial.c
  ${esf_SOURCE_DIR}/src/protocol_uart.c
  ${esf_SOURCE_DIR}/src/protocol_spi.c
  ${esf_SOURCE_DIR}/src/protocol_sdio.c
  ${esf_SOURCE_DIR}/src/slip.c
  ${ESF_STUBS})
target_include_directories(esf PUBLIC ${esf_SOURCE_DIR}/include PRIVATE ${esf_SOURCE_DIR}/private_include)
target_compile_definitions(esf PUBLIC SERIAL_FLASHER_LOG_LEVEL=2 SERIAL_FLASHER_RESET_HOLD_TIME_MS=100
  SERIAL_FLASHER_BOOT_HOLD_TIME_MS=50 SERIAL_FLASHER_WRITE_BLOCK_RETRIES=3
  SERIAL_FLASHER_RESET_INVERT=false SERIAL_FLASHER_BOOT_INVERT=false)

target_compile_options(esf PRIVATE -fno-sanitize=all)  # shifts 1 << 31 on purpose

# Core library: no LVGL, so the unit tests build fast and run anywhere.
add_library(esp32flasher_core STATIC
  src/core/log.cpp
  src/core/crash.cpp
  src/core/worker.cpp
  src/core/files.cpp
  src/core/settings.cpp
  src/esp/chips.cpp
  src/esp/image.cpp
  src/esp/plan.cpp
  src/esp/usb.cpp
  src/esp/port.cpp
  src/esp/backup.cpp
  src/esp/board.cpp
  src/platform/keys.cpp)
target_include_directories(esp32flasher_core PUBLIC src)
target_include_directories(esp32flasher_core PRIVATE ${esf_SOURCE_DIR}/private_include)
target_compile_definitions(esp32flasher_core PUBLIC ESP32FLASHER_VERSION="${PROJECT_VERSION}")
target_link_libraries(esp32flasher_core PUBLIC esf nlohmann_json::nlohmann_json ZLIB::ZLIB Threads::Threads)
target_compile_options(esp32flasher_core PRIVATE -Wall -Wextra)

if(ESP32FLASHER_BUILD_APP)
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

  set(ESP32FLASHER_APP_SOURCES
    src/main.cpp
    src/ui/app.cpp
    src/ui/widgets.cpp
    src/ui/script.cpp
    src/ui/form.cpp
    src/ui/screens/home.cpp
    src/ui/screens/board.cpp
    src/ui/screens/files.cpp
    src/ui/screens/plan.cpp
  src/ui/screens/restore.cpp
    src/ui/screens/job.cpp
    src/ui/screens/partitions.cpp
    src/ui/screens/monitor.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND ESP32FLASHER_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND ESP32FLASHER_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(esp32flasher ${ESP32FLASHER_APP_SOURCES})
  target_link_libraries(esp32flasher PRIVATE esp32flasher_core lvgl)
  target_compile_options(esp32flasher PRIVATE -Wall -Wextra)
  target_compile_definitions(esp32flasher PRIVATE ESP32FLASHER_ASSETS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(esp32flasher PRIVATE SDL2::SDL2)
    else()
      target_include_directories(esp32flasher PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(esp32flasher PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(esp32flasher PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(ESP32FLASHER_BUILD_TESTS)
  enable_testing()
  add_executable(esp32flasher_tests tests/tests.cpp)
  target_link_libraries(esp32flasher_tests PRIVATE esp32flasher_core)
  # The same jobs without the screen, for tests against a real or simulated chip.
  add_executable(esp32flasher_run tests/run.cpp)
  target_link_libraries(esp32flasher_run PRIVATE esp32flasher_core)
  add_test(NAME esp32flasher_tests COMMAND esp32flasher_tests)
endif()
