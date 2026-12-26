cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" BEYOND_VERSION)
string(STRIP "${BEYOND_VERSION}" BEYOND_VERSION)
project(beyond-earth VERSION ${BEYOND_VERSION} LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(USE_DESKTOP "Build the SDL desktop simulator (OFF: device build, framebuffer + evdev)" ON)
option(BEYOND_BUILD_APP "Build the LVGL application" ON)
option(BEYOND_BUILD_TESTS "Build the unit tests" ON)
option(BEYOND_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
if(BEYOND_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

# The game itself: pure C without LVGL, so the tests build fast and run anywhere.
add_library(beyond_game STATIC src/game/be_sim.c src/game/be_era.c src/game/be_rival.c src/game/be_age.c src/game/be_picture.c src/game/be_view.c src/game/be_art.c
  src/game/be_paint.c src/game/be_scene.c src/game/be_world.c src/game/be_town.c src/game/be_title.c src/game/be_colony.c)
target_include_directories(beyond_game PUBLIC src src/game)
target_compile_options(beyond_game PRIVATE -Wall -Wno-format-truncation -O2)
target_link_libraries(beyond_game PUBLIC m)

add_library(beyond_core STATIC src/core/log.cpp src/core/crash.cpp src/core/storage.cpp src/platform/keys.cpp)
target_link_libraries(beyond_core PUBLIC beyond_game Threads::Threads)
target_compile_options(beyond_core PRIVATE -Wall -Wextra)

if(BEYOND_BUILD_APP)
  include(FetchContent)
  set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
  set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/src/config/lv_conf.h" CACHE PATH "" FORCE)
  FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG v9.5.0
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(lvgl)

  set(BEYOND_APP_SOURCES
    src/main.cpp
    src/script.cpp
    src/ui/be_ui.c
    src/platform/audio.cpp
    src/platform/backlight.cpp)
  if(USE_DESKTOP)
    find_package(SDL2 REQUIRED)
    list(APPEND BEYOND_APP_SOURCES src/platform/platform_sdl.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
  else()
    list(APPEND BEYOND_APP_SOURCES src/platform/platform_fb.cpp)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
  endif()

  add_executable(beyond-earth ${BEYOND_APP_SOURCES})
  target_link_libraries(beyond-earth PRIVATE beyond_core lvgl ${CMAKE_DL_LIBS})
  target_compile_options(beyond-earth PRIVATE -Wall -Wextra)
  target_compile_definitions(beyond-earth PRIVATE BEYOND_VERSION="${PROJECT_VERSION}")
  if(USE_DESKTOP)
    if(TARGET SDL2::SDL2)
      target_link_libraries(beyond-earth PRIVATE SDL2::SDL2)
    else()
      target_include_directories(beyond-earth PRIVATE ${SDL2_INCLUDE_DIRS})
      target_link_libraries(beyond-earth PRIVATE ${SDL2_LIBRARIES})
    endif()
  else()
    target_link_options(beyond-earth PRIVATE -rdynamic)
    include(cmake/package.cmake)
  endif()
endif()

if(BEYOND_BUILD_TESTS)
  enable_testing()
  foreach(t sim view art)
    add_executable(test_${t} tests/test_${t}.c)
    target_link_libraries(test_${t} PRIVATE beyond_game)
    target_compile_definitions(test_${t} PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    add_test(NAME ${t} COMMAND test_${t})
  endforeach()
  add_executable(test_storage tests/test_storage.cpp)
  target_link_libraries(test_storage PRIVATE beyond_core)
  target_compile_definitions(test_storage PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
  add_test(NAME storage COMMAND test_storage)
endif()
