# Roadmap

> **Planning superseded for M3 and beyond.**
> This document is the historical M1/M2 plan (12 phases, now mostly delivered). The forward plan
> for the "general-purpose engine" goal is [M3_ROADMAP.md](M3_ROADMAP.md), with the current-state
> audit in [M3_ASSESSMENT.md](M3_ASSESSMENT.md) and the target design in
> [M3_TARGET_ARCHITECTURE.md](M3_TARGET_ARCHITECTURE.md). Nothing here is retracted: the phases
> below are what has been built and tested.

Twelve phases. Each phase ends with a verified milestone: builds what can be built here, tests
what can be tested here, and records honestly what could not be verified.

| # | Phase | State |
| --- | --- | --- |
| 1 | Audit, architecture, Android project skeleton, JNI bridge | **done** (native verified, APK not buildable in this environment) |
| 2 | GL ES 3.0 renderer: meshes, PBR materials, lights, shadow map, post pass | **done** (72 host tests, shaders validated with glslang) |
| 3 | Scene graph, undo/redo, scene persistence | **done** |
| 4 | Asset pipeline: glTF/GLB, PNG/JPEG, asset database, SAF import | **done** |
| 5 | Physics: gravity, contacts, raycast, character controller | **done** |
| 6 | Lua scripting integration | **done** |
| 7 | AI agent: tool registry, permission modes, provider-independent loop | **done** (native + Kotlin agent loop; live provider calls need a device) |
| 8 | Editor UI: viewport, hierarchy, inspector, console, asset browser, AI dock | **implemented**, not yet compiled (no Kotlin toolchain here) |
| 9 | Transform + material editing from the inspector (done), gizmo polish, multi-select | in progress |
| 10 | Animation (glTF skins/clips), audio (WAV/OGG), navigation | planned |
| 11 | Project export: cooked asset bundle, APK packaging, signing | planned |
| 12 | Performance, ES 3.1/3.2 features, Vulkan backend behind `GlApi` | planned |

## Milestone 1 acceptance

- Native engine builds and passes 72 unit tests on the host.
- JNI surface implemented once, with a host-tested `NativeBridge` mirroring it.
- Android project complete enough for Android Studio to build: Gradle files, manifest,
  resources, Kotlin editor, CMake target for `arm64-v8a` and `x86_64`.
- Every shader compiles under glslang for ES 3.0.
- APK: **not produced here** — this sandbox has no JDK, Android SDK, NDK or Gradle, and Google's
  Maven/SDK hosts are unreachable. `docs/STATUS.md` documents the exact gap.
