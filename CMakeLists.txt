# GameHub Test - Minimal Safe Xbox 360 Homebrew Prototype (xsdk)
# Target name determines both the output binary (gamehub_test.xex) and its
# automatic runtime log file (game:\gamehub_test.log).

cmake_minimum_required(VERSION 3.25)
project(gamehub_test C)

add_executable(gamehub_test src/main.c)
set_target_properties(gamehub_test PROPERTIES
    C_STANDARD 17
    C_EXTENSIONS ON
)
target_compile_options(gamehub_test PRIVATE -Wall -Wextra -Werror)

# Links against xsdk's libxsdk.a and packs the ELF into gamehub_test.xex
xsdk_add_xex(gamehub_test)
