#!/usr/bin/env bash
# Reproducible Linux build script for GameHub & GameHub Test (Xbox 360 .xex via xenosworks/xsdk).
# Builds gamehub_test.xex (preserved baseline) and gamehub.xex as SEPARATE targets.
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
XSDK_DIR="${XSDK_DIR:-$HOME/xsdk}"
GLSLANG_DIR="${GLSLANG_DIR:-$HOME/glslang-xenon}"
PREFIX="${PREFIX:-$HOME/xsdk-gcc}"
WORK="${WORK:-$HOME/xsdk-gcc-work}"
JOBS="${JOBS:-$(nproc)}"
XSDK_COMMIT="${XSDK_COMMIT:-}"

export PATH="$PREFIX/bin:$PATH"

echo "=== GameHub Build Configuration ==="
echo "PROJECT_DIR : $PROJECT_DIR"
echo "XSDK_DIR    : $XSDK_DIR"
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
echo "xsdk HEAD: $(git -C "$XSDK_DIR" rev-parse HEAD)"

# 2. Build powerpc-xsdk-elf toolchain (GCC 15.3, binutils 2.47, newlib 4.6)
if [ ! -x "$PREFIX/bin/powerpc-xsdk-elf-gcc" ]; then
    echo "=== Building powerpc-xsdk-elf toolchain (this takes several minutes on first run) ==="
    (
        cd "$XSDK_DIR"
        PREFIX="$PREFIX" WORK="$WORK" JOBS="$JOBS" bash tools/toolchain/build.sh
    )
    rm -rf "$WORK"
else
    echo "=== Using existing toolchain at $PREFIX ==="
fi
"$PREFIX/bin/powerpc-xsdk-elf-gcc" --version | head -n 1

# 3. Build glslang-xenon (needed by xsdk's build)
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

# 4. Build xsdk library (libxsdk.a)
echo "=== Building xsdk ==="
make -C "$XSDK_DIR" -j "$JOBS" TOOLCHAIN="$PREFIX/bin/powerpc-xsdk-elf-"

# 5. Configure CMake once, then build BOTH targets separately
echo "=== Configuring CMake (RelWithDebInfo) ==="
cmake -S "$PROJECT_DIR" -B "$PROJECT_DIR/build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$XSDK_DIR/cmake/xsdk.cmake" \
    -DXSDK_TOOLCHAIN="$PREFIX" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo

echo "=== Target 1/2: Building preserved gamehub_test.xex ==="
cmake --build "$PROJECT_DIR/build" --target gamehub_test
ls -lh "$PROJECT_DIR/build/gamehub_test.xex"
sha256sum "$PROJECT_DIR/build/gamehub_test.xex"

echo "=== Target 2/2: Building new gamehub.xex ==="
cmake --build "$PROJECT_DIR/build" --target gamehub
ls -lh "$PROJECT_DIR/build/gamehub.xex"
sha256sum "$PROJECT_DIR/build/gamehub.xex"

echo "=== Both Targets Built Successfully ==="
