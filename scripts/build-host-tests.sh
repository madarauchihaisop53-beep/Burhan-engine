#!/usr/bin/env bash
# Builds (and optionally runs) the host test suite without CMake, Gradle or the Android SDK.
#
# Why this exists: the sanitizer CI job needs a host build, and the Android CMake project is driven by
# Gradle/NDK and is not host-buildable as-is. Rather than invent a second build path inside YAML, the
# exact command line lives here — one place, runnable by a human and by CI, verified on the host.
#
#   scripts/build-host-tests.sh                      # optimised build
#   scripts/build-host-tests.sh --sanitize=thread    # ThreadSanitizer
#   scripts/build-host-tests.sh --sanitize=address,undefined --run
#
# Exit code is the test suite's exit code when --run is given, 1 if any translation unit failed.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CPP="$ROOT/app/src/main/cpp"
OUT="${BURHAN_BUILD_DIR:-$ROOT/build-host}"
SANITIZE=""
RUN=0
for arg in "$@"; do
    case "$arg" in
        --sanitize=*) SANITIZE="${arg#--sanitize=}" ;;
        --run) RUN=1 ;;
        --out=*) OUT="${arg#--out=}" ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "unknown argument: $arg" >&2; exit 2 ;;
    esac
done

if [ -n "$SANITIZE" ]; then
    FLAGS="-fsanitize=$SANITIZE -g -fno-omit-frame-pointer -O1"
else
    FLAGS="-O2"
fi
COMMON=(-std=c++20 $FLAGS -Wall -Wextra -Wpedantic -DGLM_ENABLE_EXPERIMENTAL -DSTBI_NO_STDIO
        "-DBURHAN_SHADER_DIR=\"$ROOT/app/src/main/assets/shaders\""
        "-DBURHAN_ASSET_DIR=\"$ROOT/app/src/main/assets\""
        -I"$CPP" -I"$CPP/tests" -I"$ROOT/third_party" -I"$ROOT/third_party/glm"
        -I"$ROOT/third_party/lua" -I"$ROOT/third_party/stb")

rm -rf "$OUT"; mkdir -p "$OUT/lua"
export ROOT CPP OUT
export -f 2>/dev/null || true

compile_cpp() {
    g++ -std=c++20 $FLAGS -Wall -Wextra -Wpedantic -DGLM_ENABLE_EXPERIMENTAL -DSTBI_NO_STDIO \
        "-DBURHAN_SHADER_DIR=\"$ROOT/app/src/main/assets/shaders\"" \
        "-DBURHAN_ASSET_DIR=\"$ROOT/app/src/main/assets\"" \
        -I"$CPP" -I"$CPP/tests" -I"$ROOT/third_party" -I"$ROOT/third_party/glm" \
        -I"$ROOT/third_party/lua" -I"$ROOT/third_party/stb" -c "$1" -o "$2" || { echo "FAIL $1"; return 1; }
}
export -f compile_cpp

failures=0
find "$CPP" -maxdepth 2 -name '*.cpp' -not -path '*/tests/*' | sort | \
    xargs -P "${JOBS:-4}" -I{} bash -c 's="$1"; r="${s#$CPP/}"; r="${r//\//_}"; compile_cpp "$s" "$OUT/e_${r%.cpp}.o"' _ {} || failures=$((failures+1))
find "$CPP/tests" -maxdepth 1 -name '*.cpp' | sort | \
    xargs -P "${JOBS:-4}" -I{} bash -c 'compile_cpp "$1" "$OUT/t_$(basename "$1" .cpp).o"' _ {} || failures=$((failures+1))
for f in "$ROOT"/third_party/lua/*.c; do
    gcc ${SANITIZE:+-fsanitize=$SANITIZE} -O1 -std=c11 -c "$f" -o "$OUT/lua/$(basename "$f" .c).o" || failures=$((failures+1))
done

g++ ${SANITIZE:+-fsanitize=$SANITIZE} -o "$OUT/burhan_tests" "$OUT"/e_*.o "$OUT"/t_*.o "$OUT"/lua/*.o \
    -lpthread -ldl -lm || { echo "link failed" >&2; exit 1; }
echo "built $OUT/burhan_tests${SANITIZE:+ (sanitize=$SANITIZE)}"
[ "$failures" -eq 0 ] || { echo "$failures compile batch(es) failed" >&2; exit 1; }
if [ "$RUN" -eq 1 ]; then
    "$OUT/burhan_tests"
fi
