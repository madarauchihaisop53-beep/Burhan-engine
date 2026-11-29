#!/usr/bin/env sh
# Reproducible verification of everything that can be checked without an Android device:
# host build, native test suite, and (when available) GLSL ES shader validation.
#
#   ./scripts/verify-native.sh [build-dir]
set -eu

BUILD_DIR="${1:-build-host}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "== configure ($BUILD_DIR)"
cmake -S app/src/main/cpp -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DBURHAN_BUILD_TESTS=ON \
    -DBURHAN_ANDROID_COMPILE_CHECK=ON

echo "== build"
cmake --build "$BUILD_DIR" -j "$(nproc 2>/dev/null || echo 4)"

echo "== native tests"
"$BUILD_DIR/tests/burhan_tests"

echo "== shaders"
if command -v glslangValidator >/dev/null 2>&1; then
    for shader in app/src/main/assets/shaders/*.vert app/src/main/assets/shaders/*.frag; do
        glslangValidator -S "${shader##*.}" "$shader" >/dev/null
        echo "ok  $shader"
    done
else
    echo "skip: glslangValidator not installed (apt install glslang-tools)"
fi

echo
echo "All checks passed. APK build still requires the Android SDK/NDK (see docs/STATUS.md)."
