# SPDX-License-Identifier: MIT
# KeeZero: KeePass password manager for the M5Stack Cardputer Zero.
# Based on the CardputerZero/Template build (MIT, M5Stack Technology CO LTD).
cmake_minimum_required(VERSION 3.25)

project(keezero VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "" FORCE)

option(USE_DESKTOP "Build the desktop simulator (SDL) instead of the device binary" ON)
option(KEEZERO_BUILD_TESTS "Build the database reader tests" ON)
set(APP_NAME "keezero" CACHE STRING "Installed asset folder name under /usr/share")

include(FetchContent)

# ---- LVGL -------------------------------------------------------------------------------
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(LV_BUILD_CONF_PATH "${PROJECT_SOURCE_DIR}/src/config/lv_conf.h" CACHE PATH "" FORCE)
FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v9.5.0 GIT_SHALLOW TRUE)
FetchContent_GetProperties(lvgl)
if(NOT lvgl_POPULATED)
    if(POLICY CMP0169)
        cmake_policy(PUSH)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_Populate(lvgl)
    if(POLICY CMP0169)
        cmake_policy(POP)
    endif()
endif()
add_subdirectory("${lvgl_SOURCE_DIR}" "${lvgl_BINARY_DIR}" EXCLUDE_FROM_ALL)
get_filename_component(LVGL_INCLUDE_PARENT "${lvgl_SOURCE_DIR}" DIRECTORY)

if(USE_DESKTOP)
    message(STATUS "Configuring desktop simulator build")
    find_package(PNG REQUIRED)
    find_package(Freetype REQUIRED)
    find_package(ZLIB REQUIRED)
    find_package(SDL2 CONFIG REQUIRED)
    target_link_libraries(lvgl PUBLIC PNG::PNG Freetype::Freetype ZLIB::ZLIB)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=1)
    set(PLATFORM_LIBS SDL2::SDL2)
else()
    message(STATUS "Configuring Cardputer Zero (aarch64) build")
    if(NOT CMAKE_SYSROOT)
        message(FATAL_ERROR "Device builds need the cp0 toolchain: cmake --preset cp0-cross")
    endif()
    set(CM0_MULTIARCH aarch64-linux-gnu)
    set(SR "${CMAKE_SYSROOT}")
    function(cm0_lib target lib header_hint)
        find_library(${target}_LIB NAMES ${lib} HINTS "${SR}/usr/lib/${CM0_MULTIARCH}" "${SR}/usr/lib" NO_DEFAULT_PATH)
        if(NOT ${target}_LIB)
            message(FATAL_ERROR "missing lib${lib} in the BSP sysroot")
        endif()
        add_library(CM0::${target} UNKNOWN IMPORTED)
        set_target_properties(CM0::${target} PROPERTIES IMPORTED_LOCATION "${${target}_LIB}"
                              INTERFACE_INCLUDE_DIRECTORIES "${header_hint}")
    endfunction()
    cm0_lib(Freetype freetype "${SR}/usr/include/freetype2")
    cm0_lib(PNG png16 "${SR}/usr/include/libpng16")
    cm0_lib(Z z "${SR}/usr/include")
    cm0_lib(Crypto crypto "${SR}/usr/include;${SR}/usr/include/${CM0_MULTIARCH}")
    cm0_lib(SSL ssl "${SR}/usr/include;${SR}/usr/include/${CM0_MULTIARCH}")
    add_library(ZLIB::ZLIB ALIAS CM0::Z)
    add_library(OpenSSL::Crypto ALIAS CM0::Crypto)
    add_library(OpenSSL::SSL ALIAS CM0::SSL)
    target_link_libraries(lvgl PUBLIC CM0::Freetype CM0::PNG CM0::Z)
    target_compile_definitions(lvgl PUBLIC USE_DESKTOP=0)
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 15.0)
        target_compile_options(lvgl PRIVATE -Wno-stringop-overflow)
    endif()
    set(PLATFORM_LIBS)
endif()

find_package(Threads REQUIRED)

# ---- database reader ------------------------------------------------------------------------
include(cmake/kdbx.cmake)

# ---- application ----------------------------------------------------------------------------
add_executable(keezero
    src/main.cpp
    src/app/app.cpp
    src/app/config.cpp
    src/app/files.cpp
    src/app/screens.cpp
    src/app/screens_edit.cpp
    src/app/storage.cpp
    src/app/vault.cpp
    src/app/web.cpp
    src/app/web_api.cpp
    src/app/web_assets.cpp
    src/platform/keys.cpp
    src/platform/platform.cpp
    src/platform/platform_desktop.cpp
    src/platform/platform_device.cpp
    src/ui/list_view.cpp
    src/ui/theme.cpp
)
target_include_directories(keezero PRIVATE src/app src/platform src/ui ${LVGL_INCLUDE_PARENT} ${lvgl_SOURCE_DIR})
target_compile_definitions(keezero PRIVATE APP_SOURCE_ASSETS_ROOT="$<$<BOOL:${USE_DESKTOP}>:${CMAKE_CURRENT_SOURCE_DIR}/assets>")
target_link_libraries(keezero PRIVATE lvgl kdbx OpenSSL::SSL OpenSSL::Crypto Threads::Threads ${PLATFORM_LIBS})
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(keezero PRIVATE -Wall -Wextra)
endif()

if(KEEZERO_BUILD_TESTS AND USE_DESKTOP)
    enable_testing()
    add_executable(kdbx_tests tests/kdbx_tests.cpp)
    target_link_libraries(kdbx_tests PRIVATE kdbx)
    target_compile_definitions(kdbx_tests PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    add_test(NAME kdbx_tests COMMAND kdbx_tests)
endif()

include(cmake/package.cmake)
