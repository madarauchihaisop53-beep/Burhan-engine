# BURHAN ENGINE

An AI-native, Android-first 3D game engine. It is a real native Android application: Kotlin
editor shell, C++ engine core, OpenGL ES 3.0 renderer, and an AI agent that changes the scene
through the engine's own documented tools — never through screenshots or mocked UI.

> **Status: milestone 1.** The native engine builds and passes 72 host tests. The Android
> project is complete but **has not been built into an APK here**: this development sandbox has
> no JDK, Android SDK, NDK or Gradle. See [`docs/STATUS.md`](docs/STATUS.md) for exactly what was
> and was not verified.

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
  core/ math/ rendering/     logging, math, GL abstraction, PBR renderer
  scene/ assets/             entities, undo, serializer, glTF, asset database
  physics/ scripting/ ai/    solver, Lua runtime, tool registry & built-in tools
  runtime/ editor_bridge/    engine orchestration, JSON command surface, JNI
  tests/                     72 host test cases + recording GL mock
app/src/main/java/...        Kotlin editor (Compose UI, GL surface, AI agent, Keystore)
app/src/main/assets/shaders  GLSL ES 3.0 shaders (validated with glslang)
docs/                        architecture, roadmap, status, command protocol
third_party/                 GLM, nlohmann/json, stb, Lua 5.4.7 (see LICENSES.md)
```

## Build

Requirements: JDK 17, Android SDK 35, NDK `27.0.12077973`, CMake 3.22.1.

```bash
./gradlew assembleDebug
```

The Gradle wrapper JAR is not committed (no Gradle was available when the project was
written). Android Studio generates it on first sync; from a terminal run
`gradle wrapper --gradle-version 8.11.1` once, or use your installed `gradle assembleDebug`.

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

`scripts/verify-native.sh` builds everything and runs the 74-case native suite. CI is not
configured yet: the GitHub App used to push this branch cannot create workflow files, so the
workflow has to be added by a maintainer who has `workflows` permission (a ready-to-use
`native-tests.yml` is described in `docs/STATUS.md`).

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
