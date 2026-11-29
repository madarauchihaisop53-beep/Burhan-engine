# Status

_Last updated: milestone 1._

## What is verified in this environment

| Area | Evidence |
| --- | --- |
| Native engine core | `cmake -S app/src/main/cpp -B build-host -DBURHAN_BUILD_TESTS=ON && ninja` builds clean; 72/72 tests pass |
| Renderer | Mock-GL tests assert program count, shadow FBO ordering, culling, draw submission, stats; all 8 shaders compile with glslang 14.3.0 for `#version 300 es` |
| Scene / undo / serializer | Round-trip, dangling-parent recovery, version rejection, undo capacity, composites |
| glTF | Hand-built GLB imported (mesh, indices, material, entities), garbage rejected, missing files detected |
| Lua | Hooks run, entity movement, spawn/find, errors captured without crashing |
| Physics | Free fall and rest, static bodies, raycasts, swept character controller, impulses |
| AI tools | 23 tools registered, provider schemas generated, permission matrix, undoability, sandboxed paths |
| JNI contract | `NativeBridge` (host) exercises create → surface created → command → render → logs with the mock GL loader |
| GL constants | `BURHAN_VERIFY_GL_CONSTANTS` static_asserts now run on the host against the real Khronos `GLES3/gl3.h` (vendored in `third_party/khronos`). This caught two constants that do not exist in ES 3.0 (`GL_MULTISAMPLE`, `GL_FRAMEBUFFER_SRGB`) — removed before any device build |
| Android sources | `burhan_android_compile_check` type-checks `jni_bridge.cpp` and `android_platform.cpp` with `-D__ANDROID__` against a documented API shim (catches missing includes/JNI arity; **not** a device test). It found two real build breakers, both fixed: `<egl/egl.h>` → `<EGL/egl.h>` and a missing `android/asset_manager_jni.h` include |
| C++ warnings | Clean under `-Wall -Wextra` (one linker note about Lua's `tmpnam`, third-party) |

## What is **not** verified here

- **APK build.** This sandbox has no JDK, Gradle, Android SDK or NDK, and cannot reach
  `dl.google.com`/Maven. The Android project is complete and conventional, but no Gradle
  invocation has been run. Treat the first local `./gradlew assembleDebug` as the real test.
- **On-device rendering and input.** No emulator, so GL ES behaviour, touch gestures and the
  Compose layout have not been exercised.
- **Kotlin compilation.** No Kotlin compiler in the sandbox; the Kotlin sources were written
  carefully against the native contract but are uncompiled.
- **Live AI provider calls.** No network credentials, and provider endpoints are unreachable
  from this sandbox. The agent loop is implemented; its transport needs a device test.

## Known gaps / next work

1. Inspector transform editing (numeric fields and gizmo-free typing) — native commands exist.
2. Animation and audio import (glTF skins, WAV/OGG playback) — not implemented, importer
   reports warnings for skins.
3. Project export and APK packaging.
4. Multi-select, copy/paste, prefab instancing.
5. Performance pass: frustum culling exists, but no batching or LOD yet.

## How to build locally

```bash
git clone <repo> && cd Burhan-engine
./gradlew assembleDebug      # requires JDK 17 + Android SDK 35 + NDK 27.0.12077973
# host tests (no Android needed):
export BURHAN_TESTS_ONLY=1
cmake -S app/src/main/cpp -B build-host -DBURHAN_BUILD_TESTS=ON
cmake --build build-host -j
./build-host/tests/burhan_tests
```
