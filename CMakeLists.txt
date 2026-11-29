# GameHub for Xbox 360 (RGH / Kernel 17559 / Aurora) — xsdk CMake Project
# Preserves the verified hardware test (gamehub_test.xex) alongside
# GameHub v0.3-dev (Stage A: XEX2 Meta, GPU Covers, Log Viewer + Stage B: HTTPS Catalog).

cmake_minimum_required(VERSION 3.25)
project(gamehub_project C)

option(GAMEHUB_ENABLE_NETWORK "Link curl-xenon + mbedtls-xenon for Stage B HTTPS catalog" ON)

# 1. Preserved Hardware Test Prototype (DO NOT REMOVE — verified on Xbox 360 RGH)
add_executable(gamehub_test src/main.c)
set_target_properties(gamehub_test PROPERTIES
    C_STANDARD 17
    C_EXTENSIONS ON
)
target_compile_options(gamehub_test PRIVATE -Wall -Wextra -Werror)
xsdk_add_xex(gamehub_test)

# 2. Optional Stage B Networking (mbedtls-xenon + curl-xenon)
if(GAMEHUB_ENABLE_NETWORK)
    set(MBEDTLS_XENON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../mbedtls-xenon" CACHE PATH "Path to mbedtls-xenon checkout")
    set(CURL_XENON_DIR    "${CMAKE_CURRENT_SOURCE_DIR}/../curl-xenon"    CACHE PATH "Path to curl-xenon checkout")

    if(NOT EXISTS "${MBEDTLS_XENON_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "MBEDTLS_XENON_DIR missing CMakeLists.txt: ${MBEDTLS_XENON_DIR}")
    endif()
    if(NOT EXISTS "${CURL_XENON_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "CURL_XENON_DIR missing CMakeLists.txt: ${CURL_XENON_DIR}")
    endif()

    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(ENABLE_TESTING  OFF CACHE BOOL "" FORCE)
    add_subdirectory("${MBEDTLS_XENON_DIR}" mbedtls)

    set(MBEDTLS_INCLUDE_DIR "${MBEDTLS_XENON_DIR}/include" CACHE PATH "")
    set(MBEDTLS_LIBRARY     mbedtls    CACHE STRING "")
    set(MBEDX509_LIBRARY    mbedx509   CACHE STRING "")
    set(MBEDCRYPTO_LIBRARY  mbedcrypto CACHE STRING "")
    set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    add_subdirectory("${CURL_XENON_DIR}" curl)

    if(NOT TARGET CURL::libcurl)
        message(FATAL_ERROR "curl-xenon did not define expected target CURL::libcurl")
    endif()
    foreach(_tls_target IN ITEMS mbedtls mbedx509 mbedcrypto)
        if(NOT TARGET ${_tls_target})
            message(FATAL_ERROR "mbedtls-xenon did not define expected target ${_tls_target}")
        endif()
    endforeach()
endif()

# 3. GameHub v0.3-dev (Stage A + Stage B)
add_executable(gamehub
    src/gamehub/main_gamehub.c
    src/gamehub/input.c
    src/gamehub/storage.c
    src/gamehub/xex_meta.c
    src/gamehub/log_view.c
    src/gamehub/covers.c
    src/gamehub/library.c
    src/gamehub/catalog.c
    src/gamehub/net_catalog.c
    src/gamehub/ui.c
)
target_include_directories(gamehub PRIVATE src/gamehub)
set_target_properties(gamehub PROPERTIES
    C_STANDARD 17
    C_EXTENSIONS ON
)
target_compile_options(gamehub PRIVATE -Wall -Wextra -Werror)

# Compiles shaders/cover.vert and shaders/cover.frag into gamehub_shaders.h
xsdk_add_shaders(gamehub shaders/cover.vert shaders/cover.frag)

if(GAMEHUB_ENABLE_NETWORK)
    target_compile_definitions(gamehub PRIVATE GAMEHUB_ENABLE_NETWORK=1)
    target_link_libraries(gamehub PRIVATE CURL::libcurl mbedtls mbedx509 mbedcrypto)
endif()

xsdk_add_xex(gamehub)
