# SPDX-License-Identifier: MIT
# Builds the `kdbx` static library: the KeePass database reader and TOTP.
# Dependencies: OpenSSL libcrypto and zlib (system), pugixml and the reference
# Argon2 implementation (fetched and compiled in).

include(FetchContent)

FetchContent_Declare(
    argon2
    GIT_REPOSITORY https://github.com/P-H-C/phc-winner-argon2.git
    GIT_TAG        20190702
    GIT_SHALLOW    TRUE
)
FetchContent_Declare(
    pugixml
    GIT_REPOSITORY https://github.com/zeux/pugixml.git
    GIT_TAG        v1.15
    GIT_SHALLOW    TRUE
)
foreach(dep argon2 pugixml)
    FetchContent_GetProperties(${dep})
    if(NOT ${dep}_POPULATED)
        if(POLICY CMP0169)
            cmake_policy(PUSH)
            cmake_policy(SET CMP0169 OLD)
        endif()
        FetchContent_Populate(${dep})
        if(POLICY CMP0169)
            cmake_policy(POP)
        endif()
    endif()
endforeach()

add_library(kdbx_argon2 STATIC
    ${argon2_SOURCE_DIR}/src/argon2.c
    ${argon2_SOURCE_DIR}/src/core.c
    ${argon2_SOURCE_DIR}/src/encoding.c
    ${argon2_SOURCE_DIR}/src/thread.c
    ${argon2_SOURCE_DIR}/src/ref.c
    ${argon2_SOURCE_DIR}/src/blake2/blake2b.c
)
target_include_directories(kdbx_argon2 PUBLIC ${argon2_SOURCE_DIR}/include PRIVATE ${argon2_SOURCE_DIR}/src)
set_target_properties(kdbx_argon2 PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 99)
find_package(Threads REQUIRED)
target_link_libraries(kdbx_argon2 PUBLIC Threads::Threads)

add_library(kdbx_pugixml STATIC ${pugixml_SOURCE_DIR}/src/pugixml.cpp)
target_include_directories(kdbx_pugixml PUBLIC ${pugixml_SOURCE_DIR}/src)

if(NOT TARGET OpenSSL::Crypto)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto SSL)
endif()
if(NOT TARGET ZLIB::ZLIB)
    find_package(ZLIB REQUIRED)
endif()

add_library(kdbx STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../src/kdbx/crypto.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/kdbx/kdbx.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/kdbx/edit.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/kdbx/generator.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../src/kdbx/totp.cpp
)
target_include_directories(kdbx PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../src/kdbx)
target_compile_features(kdbx PUBLIC cxx_std_17)
target_link_libraries(kdbx PUBLIC OpenSSL::Crypto ZLIB::ZLIB PRIVATE kdbx_argon2 kdbx_pugixml)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(kdbx PRIVATE -Wall -Wextra)
endif()
