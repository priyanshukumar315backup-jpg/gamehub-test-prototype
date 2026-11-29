# GameHub for Xbox 360 (RGH / Kernel 17559 / Aurora) — xsdk CMake Project
# Preserves the verified hardware test (gamehub_test.xex) alongside the new
# modular GameHub application (gamehub.xex).

cmake_minimum_required(VERSION 3.25)
project(gamehub_project C)

# 1. Preserved Hardware Test Prototype (DO NOT REMOVE — verified on Xbox 360 RGH)
add_executable(gamehub_test src/main.c)
set_target_properties(gamehub_test PROPERTIES
    C_STANDARD 17
    C_EXTENSIONS ON
)
target_compile_options(gamehub_test PRIVATE -Wall -Wextra -Werror)
xsdk_add_xex(gamehub_test)

# 2. GameHub v0.1 — Main Dashboard & Read-Only Library Discovery
add_executable(gamehub
    src/gamehub/main_gamehub.c
    src/gamehub/input.c
    src/gamehub/storage.c
    src/gamehub/library.c
    src/gamehub/catalog.c
    src/gamehub/ui.c
)
target_include_directories(gamehub PRIVATE src/gamehub)
set_target_properties(gamehub PROPERTIES
    C_STANDARD 17
    C_EXTENSIONS ON
)
target_compile_options(gamehub PRIVATE -Wall -Wextra -Werror)
xsdk_add_xex(gamehub)
