# Architecture

BURHAN Engine is a native Android application. The Kotlin layer is the editor shell; every
rendering, physics, scripting and AI-tool decision happens in C++ behind the JNI bridge.

```
┌───────────────────────────── Kotlin / Android ─────────────────────────────┐
│ MainActivity (project manager)                                             │
│ EditorActivity ── Compose panels ── EditorViewModel ── EngineSurfaceView    │
│                                         │                     │            │
│                                    SecretStore           GLSurfaceView      │
└─────────────────────────────────────────┼─────────────────────┼────────────┘
                                          │ JSON strings        │ JNI
┌─────────────────────────────────────────┼─────────────────────┼────────────┐
│ NativeBridge ── EditorSession ── Engine │                     │            │
│                                   ├── Renderer (GL ES 3.0, shadow pass)    │
│                                   ├── Scene + UndoStack + Serializer       │
│                                   ├── AssetDatabase (glTF/PNG/JPEG)        │
│                                   ├── PhysicsWorld (character controller)  │
│                                   ├── ScriptSystem (Lua 5.4)               │
│                                   └── ToolRegistry (23 tools, tasks.ts)    │
└────────────────────────────────────────────────────────────────────────────┘
```

## Why the JSON command bridge exists

The editor UI, the AI agent and future headless tooling all drive the engine through one
documented command surface (`docs/EDITOR_COMMANDS.md`). Benefits that decided the design:

- **One code path.** A button and an AI tool call end up in the same native function, so they
  cannot diverge in behaviour, permission checks or undo semantics.
- **Testability.** The bridge is plain C++; `tests/test_native_bridge.cpp` drives the exact
  entry points JNI exposes, with a mock GL table. 168 host tests run without a device.
- **Thread discipline.** GL state is thread-affine. Kotlin pushes commands onto the
  GLSurfaceView thread and receives replies on the main thread, so no engine call can race
  the renderer.

## Core runtime (M3 P0-a)

Three small systems under `core/` carry the runtime load, all covered by `tests/test_core.cpp`
(see [ADR 0005](adr/0005-core-runtime-foundation.md)):

- `core/memory.hpp` — `Arena`, a frame-scoped bump allocator. Storage is retained across `reset()`,
  alignment is a power of two ≤ 256, and a failed request returns `nullptr` and increments
  `overflows()` instead of silently truncating. Not thread-safe by construction: one owner per frame.
- `core/jobs.hpp` — `JobSystem::parallelFor(count, grain, fn)` splits the range into fixed chunks, runs
  them on `max(1, hw−1)` workers (capped at 16) plus the calling thread, and returns only when every
  chunk is done *and* every worker has left the dispatch. Nested dispatches run inline on the worker
  that issued them, so a job may spawn jobs without deadlocking.
- `core/profile.hpp` — `BURHAN_PROFILE("name")` records into a per-thread slot array without
  allocating; `Profiler::endFrame()` merges all threads (including pools that were destroyed mid-frame)
  and publishes sorted samples. `Engine::statsJson()` exposes them as `cpu.frameMs` and `cpu.zones[]`
  plus `jobs{workers,dispatches,chunks,inlineRuns}` and `lights{point,max,arenaOverflows}`.

The engine's own frame arena stages the point-light array every frame; the renderer takes that as a
`std::span`, so lights no longer cost a heap allocation per frame.

Current zones: `sim`, `collect`, `render` (engine), `cull`, `shadow`, `ssao.prepass`, `ssao`,
`ssao.blur`, `opaque`, `overlay` (renderer), `update`, `command` (editor bridge).

## Rendering

`rendering/gl_api.hpp` holds a `GlApi` struct of function pointers plus a single X-macro list
of every entry point. `loadGlApi()` resolves them through EGL on device; tests install a
recording mock. The renderer is a forward PBR pipeline:

1. sky gradient (full-screen triangle, depth-off) into the HDR scene target,
2. shadow pass into a depth map (back-face rendering, polygon offset, honours `castShadow`),
3. SSAO (P1.10, when enabled and the HDR target exists): a depth-only prepass into a
   depth-only framebuffer over the scene depth texture, view-space AO generation at half
   resolution (cosine hemisphere kernel, depth-derived normals, per-texel hash rotation), then a
   full-resolution bilateral upsample weighted by view-space depth. The opaque pass scales its
   ambient term (diffuse + specular IBL approximation) by the filtered AO texture on sampler
   unit 8; direct light and emissive are never occluded. AO is resolved at Low/Medium/High tap
   counts (8/16/32), reduced by one tier under BART thermal pressure; unavailable on devices
   without depth textures or nine sampler units,
4. visibility pass (frustum test, on the job pool above 256 draws), opaque pass with PCF shadow
   sampling, up to 8 point lights,
5. grid/axes + gizmo overlay,
6. bloom (half-res bright pass + separable Gaussian), BART reconstruction when enabled, then the
   post pass (exposure, ACES, sRGB) rendered to a full-screen quad.

Every draw is submitted through `Renderer::submit`; statistics (`drawCalls`, `triangles`,
`culled`) drive both the editor HUD and the tests.

### GPU frame timing and device lifecycle (P2-BART-2.1)

GPU time is a separate, optional signal. `rhi/gpu_timing.hpp` is header-only and holds no GL: a
`GpuFrameTimer` ring over an abstract `GpuQueryBackend`, with the validity states
`unsupported / pending / valid / disjoint / invalid` and a staleness rule applied by the renderer.
`GlDevice` implements the port over `GL_EXT_disjoint_timer_query`, through the optional
`GlTimerQueryApi` table. That table is resolved separately from the required `GlApi` list, so
startup never depends on it. Timing is enabled only when the extension token, every optional entry
point, a non-zero `TIME_ELAPSED` counter width and the query objects are all present. Otherwise the
device reports the specific reason and runs without GPU time. No value is ever fabricated, and
BART falls back to CPU submission time.

Lifecycle contract:

- A `GlDevice` is initialised once. A second `initialize()` returns an error before touching GL or
  the timer. The renderer creates a new device on each surface creation, so the contract never
  blocks a real path.
- The timer is shut down before its backend is replaced or released. Teardown ends any open query
  and deletes every ring object exactly once. Destroying a device after a failed initialisation
  touches no timer objects.
- `Renderer::initialize` and `Engine::initializeGraphics` release the previous GPU state before
  creating new state, so a repeated surface creation does not leave resources on the old device.

### Thermal source (P2-BART-2.2)

`platform/android_thermal.hpp` is a header-only adapter that implements `bart::ThermalProvider` over the
NDK thermal API. The `AThermal_*` symbols are resolved at runtime from `libandroid.so`, so minSdk 26 is
unchanged, and a missing symbol means the OS does not support that call. The engine owns the adapter
and attaches it to BART at construction. It polls once per frame, at documented rates. Status is
polled every 0.5 s, and headroom every 1.5 s. No listeners are used. Host builds load an empty table,
which reports `Unknown`. Thermal status is platform throttling state, not temperature. Headroom is a
dimensionless advisory channel. Both are described in `docs/BART.md` §3a.

### Engine lifecycle & ModuleHost

The engine's lifecycle is an explicit state machine, not a set of flags. It is defined in
`runtime/engine_lifecycle.hpp`, which is header-only and platform-free. The states are
`Uninitialized`, `Initializing`, `Initialized`, `Running`, `Paused`, `Stopping`, `Stopped` and
`Failed`. Every transition goes through one table, and an invalid transition is rejected with
the state unchanged and counted. Full rules are in the table below.

| From | Allowed to |
| --- | --- |
| Uninitialized | Initializing |
| Initializing | Initialized, Failed |
| Initialized | Running, Stopping, Failed |
| Running | Paused, Stopping, Failed |
| Paused | Running, Stopping, Failed |
| Stopping | Initialized (play session ended), Stopped (engine shut down) |
| Stopped | Initializing (re-initialise) |
| Failed | Stopping (only teardown is accepted) |

- **Unified module initialization (`module/module_host.hpp`)**: `Engine` uses a single
  dependency-ordered `ModuleHost` (replacing the earlier `InitGraph` prototype) with
  lexicographic Kahn topological resolution, cycle-witness diagnostics, per-module `warnings`
  telemetry, and `ErrorReporter` integration. Unknown dependencies, self-dependencies, and cycles
  are rejected before any state changes. The built-in module graph resolves deterministically to:
  `config -> assets -> jobs -> physics -> reflection -> config_reflect -> scripting -> scene -> scene_reflect`.
  Subsystems can register additional modules via `Engine::registerModule()` while the engine is
  `Uninitialized` or `Stopped`.
- **Failure & rollback**: if any module fails during `initialize()`, `ModuleHost` skips
  dependents of the failing module, rolls back all modules that completed `Ready` in exact reverse
  dependency order, records errors via `ErrorReporter`, and leaves the engine in `Failed`.
  Recovery is `shutdown()` followed by `initialize()`.
- **Duplicate initialise** is rejected while the engine is live. A silent re-init would reload the
  scene from disk and discard unsaved edits.
- **Shutdown** is idempotent. It publishes `EngineShutdownEvent` and clears queued events, ends
  any play session (restoring the editor scene), releases GPU resources, then tears down all
  `Ready` modules in exact reverse dependency order (`scene_reflect` through `config`, persisting
  `config/user.cfg.json` when `User`-scope settings were modified and unlocking startup config).
  `ShutdownReport` reads back what was released, and `ownershipClean()` is false if anything was
  still held. Shutdown from `Failed` is the recovery path.
- **Operations after shutdown** are refused and counted. This covers `play`, `saveScene`,
  `loadScene`, `initializeGraphics` and `update` (a no-op). `renderFrame` returns empty stats.
- **Runtime failure**: `Engine::failRuntime(reason)` records a `Critical` error via `ErrorReporter`,
  moves a live engine to `Failed`, and discards any play-session changes.
- **Graphics** is orthogonal to the state machine. `initializeGraphics` can fail without the
  engine failing: the engine stays usable headless and `graphicsReady()` stays false.
- **Application lifecycle** is a separate `AppLifecycle` (Foreground, Background). It is an input,
  not an engine state. Backgrounding a running session pauses it, and foregrounding resumes only a
  pause that the app caused. A pause the user requested survives backgrounding. The editor reaches
  this through the `appLifecycle` command (`docs/EDITOR_COMMANDS.md`).
- **Cross-thread work** is covered by `OperationGate` (enter/leave, closeAndDrain). The JNI layer
  stores engines in `editor_bridge/engine_handle_registry.hpp`, a `HandleRegistry` that gives each
  engine a never-reused id. A call on a stale or destroyed handle gets an empty lease, and a destroy
  waits for in-flight calls (such as a GL-thread render) before freeing the engine. Previously the
  handle was a raw pointer, so a render racing a destroy could use freed memory.
- **Android**: the editor's `ViewModel` owns the native engine. It survives configuration changes
  and activity recreation, and it is released in `onCleared()`. The activity no longer destroys
  the engine in `onDestroy()`. Activity recreation (for example a locale or font-scale change, which
  the manifest does not handle) therefore keeps the engine and its unsaved state. This is host
  tested through the engine, and it is not yet device-tested.

Known limitations: parallel work is synchronous, so the `JobSystem` has no outstanding async jobs
to track. Any future async job must enter the `OperationGate` of the object it uses. Failure
injection is exercised through `ModuleHost` and `registerModule()`, not through real GL or
filesystem faults. `docs/BART.md` and this section do not claim device validation.

## Scene, undo, persistence

Entities are `EntityId → Entity` records with optional components (mesh, material, light,
camera, rigid body, script). Edits are commands; `UndoStack` stores JSON snapshots, composites
group multi-entity operations (asset import, AI multi-step builds) into one undoable step.
`scene/main.bsn` is a versioned JSON document, loaded parents-first so hierarchies survive
round-trips even with dangling parent links.

## Physics

A deterministic AABB solver: gravity integration, restitution, friction, ground contact,
raycasts, impulses, and a swept character controller that sub-steps movement so fast bodies
cannot tunnel through thin geometry. The interface is deliberately small so a Jolt backend can
replace it without touching game code.

## Scripting

Lua 5.4 per entity. Hooks are `on_start()`, `on_update(dt)`, `on_destroy()`; the entity is
exposed through the global `self` and a `burhan` table (transform, spawn/destroy, input,
velocity). Script errors are captured, logged and surfaced in the editor console instead of
crashing the process.

## AI agent

`ToolRegistry` is the only way the model can affect the engine. Each tool declares a JSON
schema, a capability requirement and whether it is destructive. Permission modes are capability
masks: `assisted` (read-only) → `autonomous_project` (files/scripts) → `autonomous_scene`
(scene) → `autonomous_full` (both). The Kotlin `AiAgent` performs the provider loop (OpenAI-
compatible or Gemini), executes each tool call through the bridge and feeds results back.
Cancelling the loop is always possible, and every mutation lands on the undo stack.

## Known architectural constraints

- GL ES 3.0 only today; the `GlApi` indirection is the place a Vulkan/ES 3.1 backend will plug in.
- No skeletal animation in the glTF importer yet (warnings are reported per import).
- Projects are local to the app sandbox; export/APK packaging is a later milestone.
