# BURHAN ENGINE

An AI-native, Android-first 3D game engine. It is a real native Android application: Kotlin
editor shell, C++ engine core, OpenGL ES 3.0 renderer, and an AI agent that changes the scene
through the engine's own documented tools — never through screenshots or mocked UI.

> **Status: M3 in progress.** The native engine builds and passes **168 host tests** (clean under
> TSan and ASan/UBSan); the latest APK is built by CI and published on the releases page. The M3
> runtime foundation has landed — see [`docs/M3_PROGRESS.md`](docs/M3_PROGRESS.md). This sandbox
> still has no JDK/Android SDK/NDK, so the APK evidence comes from CI, not from here:
> [`docs/STATUS.md`](docs/STATUS.md) lists what is and is not verified.

## What exists

| Area | Implementation |
| --- | --- |
| Renderer | GL ES 3.0 forward PBR, shadow map with PCF, up to 8 point lights, frustum culling, sky gradient, gizmos, post pass |
| Scene | Entity/component model, hierarchy, JSON persistence (`scene/main.bsn`), undo/redo with composites |
| Assets | glTF/GLB importer (meshes, materials, textures, TRS/matrix), PNG/JPEG/BMP/TGA decoding, asset database with missing-file detection, SAF import |
| Physics | Deterministic AABB solver: gravity, restitution, friction, raycasts, impulses, swept character controller |
| Scripting | Lua 5.4 per entity: `on_start`/`on_update(dt)`/`on_destroy`, `burhan` API, captured errors |
| AI | 23-tool registry with JSON schemas for OpenAI and Gemini, capability-based permission modes, provider-independent agent loop, Keystore-backed keys |
| Editor | Landscape dark UI: live viewport, hierarchy, inspector, asset browser, console, AI dock, play/pause/stop, undo/redo, save |

## Layout

```
app/src/main/cpp/            native engine (CMake, also builds on the host)
  core/ math/ rendering/     logging, arenas, job pool, profiler, GL abstraction, PBR renderer
  scene/ assets/             entities, undo, serializer, glTF, asset database
  physics/ scripting/ ai/    solver, Lua runtime, tool registry & built-in tools
  runtime/ editor_bridge/    engine orchestration, JSON command surface, JNI
  tests/                     168 host test cases + recording GL mock
app/src/main/java/...        Kotlin editor (Compose UI, GL surface, AI agent, Keystore)
app/src/main/assets/shaders  GLSL ES 3.0 shaders (validated with glslang)
docs/                        architecture, roadmap, status, command protocol
third_party/                 GLM, nlohmann/json, stb, Lua 5.4.7 (see LICENSES.md)
```

## Install the current build

A debug APK is built on every push and every pull request by GitHub Actions, and each build has
its own download link:

- per commit (immutable): `https://github.com/madarauchihaisop53-beep/Burhan-engine/releases/download/debug-<short-sha>/app-debug.apk`
- per pull request (rolling): `https://github.com/madarauchihaisop53-beep/Burhan-engine/releases/download/debug-pr-<number>-latest/app-debug.apk`
- latest on `main` (rolling): `https://github.com/madarauchihaisop53-beep/Burhan-engine/releases/download/debug-latest/app-debug.apk`

Substitute the short commit SHA (or the PR number) for the placeholders — GitHub's
[releases page](https://github.com/madarauchihaisop53-beep/Burhan-engine/releases) lists all of
them. See [docs/CI.md](docs/CI.md) for the tag scheme.

```bash
adb install -r app-debug.apk
```

Requires Android 8.0+ on an arm64 device. Build facts (size, SHA-256, badging, packaged
libraries) are posted on the pull request by the workflow. This APK has been built and
packaged, but it has **not** been installed or launched on a device from this environment —
see [`docs/STATUS.md`](docs/STATUS.md).

## Build

Requirements: **JDK 17**, Android SDK 35 (`platforms;android-35`, `build-tools;35.0.0`),
**NDK `27.0.12077973`**, CMake `3.22.1`. Android Studio handles all of this on first sync.

```bash
./gradlew assembleDebug                 # → app/build/outputs/apk/debug/app-debug.apk
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

- **Minimum Android version: 8.0 (API 26)**; `targetSdk 35`, `compileSdk 35`.
- **ABI:** `arm64-v8a` by default (Samsung Galaxy A17 5G and every 64-bit Android device).
  Add the emulator ABI with `-Pburhan.abis=arm64-v8a,x86_64`.
- `gradlew` bootstraps the pinned Gradle 8.11.1 distribution if the wrapper JAR is absent
  (the JAR is a binary that could not be generated in the authoring environment).
- Application id: `com.burhan.engine` for both debug and release.

### CI

`.github/workflows/android-build.yml` builds the APK, runs the native suite and the Kotlin unit
tests, verifies the package contents and publishes the result to a rolling release. Details:
[`docs/CI.md`](docs/CI.md).

Native engine tests on any Linux/macOS machine (no Android tooling needed) — the whole
verification is one script:

```bash
cmake -S app/src/main/cpp -B build-host -DBURHAN_BUILD_TESTS=ON \
      -DBURHAN_ANDROID_COMPILE_CHECK=ON
cmake --build build-host -j
./build-host/tests/burhan_tests          # add a name fragment to filter, e.g. `bridge`
```

```bash
./scripts/verify-native.sh
```

`BURHAN_ANDROID_COMPILE_CHECK` type-checks the two Android-only translation units on the host
against a small NDK/JNI shim (`app/src/main/cpp/tests/android_shim`). It is a compile check,
not a device test — see `docs/STATUS.md`.

## Tests

```bash
./scripts/verify-native.sh      # host build + native test suite + Android source type-check
./scripts/verify-arm64-abi.sh   # ARM64 (device ABI) compile + link + JNI export check
./gradlew testDebugUnitTest     # Kotlin unit tests (project store, provider config)
```

Status and the exact list of what is and is not verified: [`docs/STATUS.md`](docs/STATUS.md). The
current engine milestone (M3) has its own plan, decisions and evidence:
[`docs/M3_ROADMAP.md`](docs/M3_ROADMAP.md) and [`docs/M3_PROGRESS.md`](docs/M3_PROGRESS.md).

How work is planned, reviewed and integrated — one coordinator, no sub-agents, with an ownership and
approval gate — is written down in [`docs/agents/COORDINATOR.md`](docs/agents/COORDINATOR.md) and
enforced by `python3 scripts/agent-task.py` (`validate`, `plan`, `check`, `status`).

## Design principles

1. **One command surface.** Buttons, gestures and AI tools all call the same native functions,
   so behaviour, permissions and undo cannot drift apart.
2. **Nothing is faked.** The viewport is a GL surface rendering the scene you are editing; the
   inspector reads engine state; the AI's edits are undoable engine commands.
3. **Honest reporting.** Every milestone lists real build results and real limitations.
4. **Secrets stay local.** Provider keys live in the Android Keystore, are never logged, never
   written into projects and can be deleted from the editor.

## Licences

Third-party code is listed in [`LICENSES.md`](LICENSES.md). All vendored dependencies are MIT or
public-domain compatible; the shipped-game notice requirements are documented there too.
