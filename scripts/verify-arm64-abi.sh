#!/usr/bin/env sh
# ARM64 (aarch64) ABI check for BURHAN Engine.
#
# Cross-compiles every engine translation unit for arm64-v8a with clang, links a shared library
# and asserts that exactly the JNI entry points the Kotlin layer declares are exported. This is
# how the native side is validated for the target device without an NDK install.
#
# Requirements: `zig` (pip install ziglang) — set ZIG=/path/to/zig if it is not on PATH.
# It does NOT produce an installable .so: without the NDK the library links against the host C
# library, not Android's bionic. The APK build (Gradle + NDK) produces the real one.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
CPP="$ROOT/app/src/main/cpp"
OUT="${1:-$ROOT/build-arm64}"
ZIG="${ZIG:-$(command -v zig || true)}"

if [ -z "$ZIG" ] || [ ! -x "$ZIG" ]; then
  echo "skip: zig not found (pip install ziglang, or set ZIG=...)"
  exit 0
fi

rm -rf "$OUT"
mkdir -p "$OUT"
export TMPDIR="$OUT/tmp" ZIG_LOCAL_CACHE_DIR="$OUT/zig-local" ZIG_GLOBAL_CACHE_DIR="$OUT/zig-global"
mkdir -p "$TMPDIR"

INC="-I$CPP -I$ROOT/third_party -I$ROOT/third_party/glm -I$ROOT/third_party/lua"
ANDROID_INC="$INC -I$CPP/tests/android_shim -I$ROOT/third_party/khronos"

echo "== compiling engine for aarch64"
count=0
for src in $(cd "$CPP" && ls core/*.cpp math/*.cpp rendering/*.cpp scene/*.cpp assets/*.cpp \
    physics/*.cpp scripting/*.cpp platform/*.cpp ai/*.cpp runtime/*.cpp editor_bridge/*.cpp |
    grep -v jni_bridge | grep -v android_platform); do
  "$ZIG" c++ -target aarch64-linux-gnu -O2 -std=c++20 -c \
    -o "$OUT/$(echo "$src" | tr '/' '_').o" $INC "$CPP/$src"
  count=$((count + 1))
done
for src in "$ROOT"/third_party/lua/*.c; do
  "$ZIG" cc -target aarch64-linux-gnu -O2 -std=c11 -c -o "$OUT/lua_$(basename "$src").o" "$src"
  count=$((count + 1))
done
for src in editor_bridge/jni_bridge.cpp platform/android_platform.cpp; do
  "$ZIG" c++ -target aarch64-linux-gnu -O2 -std=c++20 -D__ANDROID__ -DBURHAN_VERIFY_GL_CONSTANTS \
    -c -o "$OUT/$(echo "$src" | tr '/' '_').o" $ANDROID_INC "$CPP/$src"
  count=$((count + 1))
done
echo "   compiled $count translation units (aarch64)"

echo "== linking libburhan_engine.so"
"$ZIG" cc -target aarch64-linux-gnu -O2 -c -o "$OUT/link_stubs.o" \
  "$ROOT/scripts/arm64-check/android_link_stubs.c"
"$ZIG" c++ -target aarch64-linux-gnu -shared -o "$OUT/libburhan_engine.so" \
  $(find "$OUT" -maxdepth 1 -name '*.o' ! -name 'link_stubs.o') "$OUT/link_stubs.o" \
  -Wl,--no-undefined

echo "== verifying exported JNI symbols"
python3 "$ROOT/scripts/arm64-check/check_jni_exports.py" \
  "$OUT/libburhan_engine.so" "$CPP/editor_bridge/jni_bridge.cpp"

echo
echo "ARM64 ABI check passed. Reminder: this library is glibc-linked and NOT installable;"
echo "the APK build (Gradle + NDK) produces the real bionic library - see docs/CI.md."
