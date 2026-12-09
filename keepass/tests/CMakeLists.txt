# Standalone build of the database reader and its tests (no UI, no LVGL):
#   cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
cmake_minimum_required(VERSION 3.20)
project(kdbx_tests LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(${CMAKE_CURRENT_LIST_DIR}/../cmake/kdbx.cmake)
add_executable(kdbx_tests kdbx_tests.cpp)
target_link_libraries(kdbx_tests PRIVATE kdbx)
target_compile_definitions(kdbx_tests PRIVATE TEST_DATA_DIR="${CMAKE_CURRENT_LIST_DIR}/data")
add_executable(kdbx_dump kdbx_dump.cpp)
target_link_libraries(kdbx_dump PRIVATE kdbx)
enable_testing()
add_test(NAME kdbx_tests COMMAND kdbx_tests)
