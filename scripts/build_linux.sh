#!/usr/bin/env bash
# Reproducible Linux build script for GameHub v0.3-dev (Stage A + Stage B) & GameHub Test.
# Builds xsdk, mbedtls-xenon, curl-xenon, runs host unit tests, and builds BOTH .xex targets separately.
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
XSDK_DIR="${XSDK_DIR:-$HOME/xsdk}"
GLSLANG_DIR="${GLSLANG_DIR:-$HOME/glslang-xenon}"
MBEDTLS_DIR="${MBEDTLS_DIR:-$HOME/mbedtls-xenon}"
CURL_DIR="${CURL_DIR:-$HOME/curl-xenon}"
PREFIX="${PREFIX:-$HOME/xsdk-gcc}"
WORK="${WORK:-$HOME/xsdk-gcc-work}"
JOBS="${JOBS:-$(nproc)}"
XSDK_COMMIT="${XSDK_COMMIT:-}"

export PATH="$PREFIX/bin:$PATH"

echo "=== GameHub v0.3-dev Build Configuration ==="
echo "PROJECT_DIR : $PROJECT_DIR"
echo "XSDK_DIR    : $XSDK_DIR"
echo "GLSLANG_DIR : $GLSLANG_DIR"
echo "MBEDTLS_DIR : $MBEDTLS_DIR"
echo "CURL_DIR    : $CURL_DIR"
echo "PREFIX      : $PREFIX"
echo "JOBS        : $JOBS"

# 1. Clone xsdk if not present
if [ ! -d "$XSDK_DIR/.git" ]; then
    echo "=== Cloning xenosworks/xsdk ==="
    git clone https://github.com/xenosworks/xsdk.git "$XSDK_DIR"
fi

if [ -n "$XSDK_COMMIT" ]; then
    echo "=== Checking out pinned xsdk commit: $XSDK_COMMIT ==="
    git -C "$XSDK_DIR" fetch --all --tags
    git -C "$XSDK_DIR" checkout "$XSDK_COMMIT"
fi

# 2. Clone Stage B dependencies (mbedtls-xenon with framework submodule + curl-xenon)
if [ ! -d "$MBEDTLS_DIR/.git" ]; then
    echo "=== Cloning xenosworks/mbedtls-xenon (branch xenon, recursive) ==="
    git clone --recursive --depth 1 --branch xenon https://github.com/xenosworks/mbedtls-xenon.git "$MBEDTLS_DIR"
fi
if [ ! -d "$CURL_DIR/.git" ]; then
    echo "=== Cloning xenosworks/curl-xenon (branch xenon) ==="
    git clone --depth 1 --branch xenon https://github.com/xenosworks/curl-xenon.git "$CURL_DIR"
fi

# 3. Build powerpc-xsdk-elf toolchain (GCC 15.3, binutils 2.47, newlib 4.6)
if [ ! -x "$PREFIX/bin/powerpc-xsdk-elf-gcc" ]; then
    echo "=== Building powerpc-xsdk-elf toolchain ==="
    (
        cd "$XSDK_DIR"
        PREFIX="$PREFIX" WORK="$WORK" JOBS="$JOBS" bash tools/toolchain/build.sh
    )
    rm -rf "$WORK"
else
    echo "=== Using existing toolchain at $PREFIX ==="
fi
"$PREFIX/bin/powerpc-xsdk-elf-gcc" --version | head -n 1

# 4. Build glslang-xenon (needed by xsdk and cover shaders)
if [ ! -x "$PREFIX/bin/glslang" ]; then
    echo "=== Building glslang-xenon ==="
    if [ ! -d "$GLSLANG_DIR/.git" ]; then
        git clone --depth 1 --branch xenon https://github.com/xenosworks/glslang-xenon.git "$GLSLANG_DIR"
    fi
    (
        cd "$GLSLANG_DIR"
        python3 update_glslang_sources.py
        cmake -S "$GLSLANG_DIR" -B "$GLSLANG_DIR/build" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DENABLE_OPT=ON \
            -DSPIRV_SKIP_EXECUTABLES=ON \
            -DGLSLANG_TESTS=OFF
        cmake --build "$GLSLANG_DIR/build" -j "$JOBS"
    )
    cp "$GLSLANG_DIR/build/StandAlone/glslang" "$PREFIX/bin/glslang"
else
    echo "=== Using existing glslang at $PREFIX/bin/glslang ==="
fi

echo "=== Dependency Repository Commits ==="
echo "xsdk HEAD          : $(git -C "$XSDK_DIR" rev-parse HEAD)"
echo "mbedtls-xenon HEAD : $(git -C "$MBEDTLS_DIR" rev-parse HEAD)"
echo "curl-xenon HEAD    : $(git -C "$CURL_DIR" rev-parse HEAD)"
if [ -d "$GLSLANG_DIR/.git" ]; then
    echo "glslang-xenon HEAD : $(git -C "$GLSLANG_DIR" rev-parse HEAD)"
else
    echo "glslang-xenon HEAD : (cached binary at $PREFIX/bin/glslang)"
fi

# 5. Build xsdk library (libxsdk.a)
echo "=== Building xsdk ==="
make -C "$XSDK_DIR" -j "$JOBS" TOOLCHAIN="$PREFIX/bin/powerpc-xsdk-elf-"

# 6. Run Host Unit Tests (XEX2 parser, Cover BMP/TGA + LRU, JSON Catalog, Log Viewer)
echo "=== Running Host Unit Tests (tests/test_v03_host.c) ==="
gcc -std=gnu17 -O2 -Wall -Wextra -Werror -DGAMEHUB_HOST_TEST=1 \
    -I"$PROJECT_DIR/src/gamehub" \
    "$PROJECT_DIR/tests/test_v03_host.c" \
    "$PROJECT_DIR/src/gamehub/xex_meta.c" \
    "$PROJECT_DIR/src/gamehub/log_view.c" \
    "$PROJECT_DIR/src/gamehub/covers.c" \
    "$PROJECT_DIR/src/gamehub/net_catalog.c" \
    -o "$PROJECT_DIR/test_v03_host"
"$PROJECT_DIR/test_v03_host" | tee "$PROJECT_DIR/host_tests.log"
rm -f "$PROJECT_DIR/test_v03_host"

# 7. Configure CMake once, then build BOTH Xbox 360 targets separately with verbose diagnostics
echo "=== Configuring CMake (RelWithDebInfo, Stage A+B) ==="
cmake -S "$PROJECT_DIR" -B "$PROJECT_DIR/build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$XSDK_DIR/cmake/xsdk.cmake" \
    -DXSDK_TOOLCHAIN="$PREFIX" \
    -DMBEDTLS_XENON_DIR="$MBEDTLS_DIR" \
    -DCURL_XENON_DIR="$CURL_DIR" \
    -DGAMEHUB_ENABLE_NETWORK=ON \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo

echo "=== Target 1/2: Building preserved gamehub_test.xex ==="
cmake --build "$PROJECT_DIR/build" --target gamehub_test -v
ls -lh "$PROJECT_DIR/build/gamehub_test.xex"
sha256sum "$PROJECT_DIR/build/gamehub_test.xex"

echo "=== Target 2/2: Building GameHub v0.3-dev (gamehub.xex) ==="
cmake --build "$PROJECT_DIR/build" --target gamehub -v
ls -lh "$PROJECT_DIR/build/gamehub.xex"
sha256sum "$PROJECT_DIR/build/gamehub.xex"

echo "=== Both Targets Built Successfully ==="
