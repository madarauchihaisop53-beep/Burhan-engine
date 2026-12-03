# M3 assessment — where BURHAN Engine actually is

Technical assessment written before any architecture change, for the "Unity-class engine" goal.
Everything here is measured or read from source in this repository; nothing is an estimate unless
it says so. Section 9 lists what this environment could **not** measure.

- **Date:** 2026-11-29 · **Branch:** `arena/79a9944e-burhan-engine` · **Tip:** `8833007`
- **Follow-ups:** [M3_TARGET_ARCHITECTURE.md](M3_TARGET_ARCHITECTURE.md), [M3_ROADMAP.md](M3_ROADMAP.md),
  ADRs [0002](adr/0002-render-hardware-interface.md), [0003](adr/0003-world-model-and-serialization.md),
  [0004](adr/0004-editor-frontends-and-protocol.md)

## 1. What the codebase is today

| Measure | Value |
| --- | --- |
| C++ (engine + bridge + tests) | 14,898 lines / 30 core translation units + 15 test files |
| C++ excluding tests | 11,885 lines |
| Kotlin (editor shell) | 4,151 lines / 29 files |
| Native test cases | 102 (host, mock GL + mock file system) |
| JVM test cases | 63 |
| Shipped APK | 13.4 MB, arm64-v8a only, `libburhan_engine.so` ≈ 3.5 MB |
| Third-party in tree | glm, stb_image, nlohmann/json, Lua 5.4.7 |
| Platforms | Android (EGL + GLSurfaceView), GL ES 3.0 target |
| Threads | none in engine code (only a mutex inside the logger) |

That is a **credible single-target mobile engine of about 12k lines**, not a fragment: it has a real
PBR forward renderer, a shadow pass, a scene graph with undo, glTF/GLB import, an asset database
with persistence, physics with a character controller, Lua scripting, an AI tool registry with
permission modes, and a tested JNI bridge. The M1/M2 work is real. The gap to the stated goal is
architectural, not cosmetic, and this document is about that gap.

## 2. How this was measured

A host benchmark harness (throwaway, not committed) linked the real engine objects at `-O2` and
timed: scene construction, world-matrix evaluation, scene bounds, JSON scene save/load, the editor
`hierarchy` command, render submission + culling + draw-call emission against the mock GL, and glTF
import. Machine: x86-64 container, `g++ 12.2`, warm page cache, single run per data point (trends
matter more than the last digit).

These are **desktop** numbers. An ARM Cortex-A78 / Mali-G68 phone is slower per-thread and has
~1/6 of the memory bandwidth; read a 3 s JSON load as "several seconds on device".

## 3. Baseline numbers

### 3.1 Scene scaling (`Scene`, `unordered_map<EntityId, Entity>`)

| Entities | create + parent | `worldMatrix` for all | `sceneBounds` |
| --- | --- | --- | --- |
| 1,000 | 0.41 ms | 0.08 ms | 0.12 ms |
| 5,000 | 3.11 ms | 0.51 ms | 0.49 ms |
| 20,000 | 62.33 ms | 4.80 ms | 3.29 ms |

The curve is super-linear (62 ms for 20k) because every `createEntity` + `setParent` touches the
hash map and a `std::set` in the fallback path of `reshape`. `worldMatrix` looks cheap only because
the benchmark scene had no meshes.

### 3.2 Scene persistence (JSON)

| Entities | save | load | file |
| --- | --- | --- | --- |
| 1,000 | 5.84 ms | 12.18 ms | 294 KB |
| 5,000 | 19.39 ms | **231.76 ms** | 1.47 MB |
| 20,000 | 106.26 ms | **3,387.84 ms** | 5.89 MB |

Load is 32× slower than save and 5.9 MB of text for 20k entities. This is the single clearest
scaling wall in the project.

### 3.3 Editor command latency (`hierarchy`)

| Entities | time | JSON size |
| --- | --- | --- |
| 1,000 | 4.00 ms | 149 KB |
| 5,000 | 17.81 ms | 747 KB |
| 20,000 | 83.40 ms | 2.99 MB |

Every refresh serialises the whole hierarchy into a string, crosses JNI, and is parsed by
`org.json` in Kotlin. At 5k entities a panel refresh is a 747 KB allocation and a 18 ms stall on the
GL thread that also renders.

### 3.4 Draw submission (mock GL, so: CPU cost only)

| Items submitted | all visible: time | draw calls | per call |
| --- | --- | --- | --- |
| 200 | 0.14 ms | 148 | 0.94 µs |
| 1,000 | 0.73 ms | 874 | 0.84 µs |
| 4,000 | 2.76 ms | 3,533 | 0.78 µs |

Two things fall out: (a) ~0.8 µs of CPU per draw call on a fast x86 core — a phone is 2–3× that, so
1,500–2,500 draws is the realistic mobile ceiling at 60 fps; (b) the **shadow pass submitted every
item** (`shadowDraws=4000` while only 3,529 were inside the camera frustum) because it has no
culling and does not consult `MeshRenderComponent::castShadow`, which is parsed, serialised and
never read.

### 3.5 Import

| Sample | time | result |
| --- | --- | --- |
| `unit-cube.glb` (2.6 KB) | 0.158 ms | 1 mesh, 0 textures, 2 entities |
| `mr-textured.glb` (3.2 KB, 2 embedded PNGs) | 0.154 ms | 1 mesh, 2 textures |
| `normal-mapped.glb` (2.2 KB) | 0.109 ms | 1 mesh, 1 texture |
| `restoreModelData()` for 3 models | 0.243 ms | geometry rebuilt |

Fine for samples. Import is fully synchronous on the GL thread with no size limit — a 40 MB GLB
would block the frame for seconds.

## 4. Subsystem audit

Verdicts: **keep** (foundation is right), **extend** (right shape, needs work), **replace**
(wrong shape for the target), **absent**.

### 4.1 Rendering — verdict: **replace the middle, keep the shader work**

What exists: one forward pass, four programs (`pbr`, `shadow`, `unlit`, `sky`), a single 1024²
directional shadow map with 3×3 PCF, hemisphere ambient, 8 point lights in a loop, ACES tone mapping
and manual sRGB inside the fragment shader, frustum culling, grid/axes/gizmo overlays.

Limits, each read from source:

| # | Limit | Evidence |
| --- | --- | --- |
| R1 | **No hardware abstraction.** `GlApi` is a flat table of GL entry points; every call site in `renderer.cpp` is GL-shaped (`gl.DrawElements`, `gl.Enable(gl::kDepthTest)`). The header's claim that "a Vulkan backend can hide behind the same Renderer interface" is aspirational — there is no interface. | `rendering/gl_api.hpp`, `rendering/renderer.cpp` |
| R2 | **No render graph.** Pass order is hand-coded in `Renderer::render()`; there are no transient resources, no pass declarations, no ability to insert a pass without editing the renderer. | `renderer.cpp:draw*Pass` |
| R3 | **LDR pipeline.** The main pass draws directly to the default framebuffer; tone mapping happens per-fragment. There is no HDR target, so bloom, SSAO, TAA, exposure adaptation and colour grading have nowhere to happen. | `renderer.cpp`, `pbr.frag` |
| R4 | **Per-frame allocation storm and O(n) scene walk.** `Engine::renderFrame` calls `Scene::allEntities()` (allocates a vector, plus a `std::set` in a fallback path) and `Scene::worldMatrix()` per entity, which allocates a `std::vector` per call and walks the parent chain. 4,000 entities = ~8,000 heap allocations per frame before any GL work. | `engine.cpp:306`, `scene.cpp` |
| R5 | **No batching or instancing.** One draw call and ~30 uniform uploads per mesh. `DrawElementsInstanced` exists in `GlApi` and is never called. | `renderer.cpp:drawOpaquePass` |
| R6 | **Shadow pass is unculled and ignores `castShadow`.** | `renderer.cpp:drawShadowPass` |
| R7 | **Spot lights silently render as point lights** (`LightType::Spot` and `spotAngleDegrees` are parsed, serialised, then ignored). | `engine.cpp:356` |
| R8 | **No shader variants.** Eleven `if (uHasXTex == 1)` branches per fragment; no defines, no program cache, no hot reload. | `pbr.frag` |
| R9 | **Textures are RGBA8/sRGB8 only** with runtime mip generation. No KTX2/BasisU, no ASTC/ETC2 — 4–8× the memory and bandwidth of a compressed equivalent, on the platform where that hurts most. | `texture.cpp:31` |
| R10 | **No transparency.** `opacity` is written to the fragment alpha but blending is never enabled in the opaque pass and there is no transparent queue/sort. | `renderer.cpp:249` |
| R11 | No IBL, no reflection probes, no LOD, no occlusion culling, no MSAA, no particles, no decals, no volumetrics, no GI. | absent |

Preserve: the Cook-Torrance + ACES shader maths, the shadow-map plumbing, the `GlApi`-style
indirection idea (it becomes the GLES backend's private detail), the mock-GL test harness.

### 4.2 Scene / world — verdict: **replace the storage, keep the API**

What exists: `unordered_map<EntityId, Entity>`; `Entity` holds `std::optional` components
(transform, mesh, camera, light, rigid body, script, audio); explicit parent/children; materials in
a second map; change counter; JSON (de)serialisation per component.

Limits: hash map traversal per frame (R4); no archetype/SOA storage; no transform cache or dirty
flags; entity ids are monotonic `uint64_t` with no generation (a destroyed id can be silently
reused after restart/undo — see the serializer's dangling-parent recovery); no prefab concept;
scene load is JSON (3.4 s at 20k); no streaming, no subscenes, no additive scene loading.

### 4.3 Assets — verdict: **extend into a pipeline, keep the database API**

What exists: `AssetDatabase` with records (id, type, path, name, size, metadata), index persistence,
`missing` tracking, glTF/GLB import (embedded and external buffers/images, PNG/JPEG decode, tangent
handling, node hierarchy, materials/textures), generated/builtin meshes, model re-parse at startup.

Limits: no import settings per asset; no content hash (ids are counters plus a stable hash only for
builtins); no offline cook step (decoding PNG happens every launch); no compression or LOD
generation; fully synchronous; no hot reload; no dependency tracking; no per-platform packing; no
fuzzing of the paters (GLB/PNG) that parse untrusted input.

### 4.4 Physics — verdict: **keep the seam, replace the solver**

What exists: own solver — AABB box/sphere bodies, gravity, impulses, restitution, friction, layers,
raycast, box "capsule" character with ground probe. Explicitly documented as a Jolt seam.
Limits: no rotation/inertia (boxes are axis-aligned), no meshes, no joints/ragdolls, no CCD, no
sleeping, no multithreading, no determinism guarantees beyond single-thread order.

### 4.5 Scripting — verdict: **keep Lua, add the missing halves**

What exists: Lua 5.4 per-entity instances, `update(dt)` dispatch, error capture that does not kill
the frame, spawn/find APIs, tested.
Limits: no event system, no coroutines exposed, no sandbox limits (instruction/memory caps), no hot
reload, no debugger, no typed bindings generated from one source of truth, no `start()/onDestroy()`
lifecycle beyond what stages built.

### 4.6 Editor — verdict: **keep the command bus, replace the transport and the panel model**

What exists: `EditorSession` with a JSON command dispatcher (~60 commands), undo stack with
composite commands, selection, gizmos (translate/rotate/scale with picking), hierarchy, inspector,
console, asset browser, AI dock; Compose shell with adaptive layout; 63 JVM tests.
Limits: whole-document JSON per query (3.3); no property reflection (inspector fields are
hand-written Kotlin per component — every new component means new Kotlin); no multi-select; no
prefabs; no search/filter; no asset import settings; viewport and UI share one thread; no editor
profiler; no docking/layout persistence; no undo for most commands (undo exists for entity ops).

### 4.7 AI — verdict: **extend**

What exists: a tool registry (23 tools) with permission modes, validated JSON args, execution
against the same dispatcher as the UI, provider-agnostic loop in Kotlin, secrets in a store.
Limits: no planning/verification loop (no build→test→fix), no grounding in a property system, no
diff/undo preview per tool call, no local inference, no code generation for scripts with validation,
no cost/limits accounting.

### 4.8 Missing system modules

Animation/skinning, audio backend, navigation, networking, particles, terrain editing, prefabs,
cook/packaging, profiling, multi-platform windowing, and any GPU/CPU parallelism. All confirmed by
search, not assumed: zero occurrences of animation, skeleton, bone, joint, navmesh, network, socket,
or particle in non-test engine code; `AudioSourceComponent` exists with no mixer behind it.

## 5. The ten findings that block "Unity-class"

Ranked by how much future work they block per week of delay.

1. **No render hardware interface (RHI).** Without it, Vulkan, Metal, D3D12 and desktop GL are each
   a rewrite of `renderer.cpp` instead of a backend. This is the highest-leverage change in the
   project and it gets harder every week it is deferred, because every new render feature is written
   against raw GL.
2. **No render graph.** Every feature that needs a target (HDR, bloom, SSAO, TAA, volumetrics, GI)
   otherwise becomes another hand-coded pass with hand-managed state.
3. **LDR + per-fragment tone mapping.** Modern effects are all HDR intermediate work.
4. **Per-frame allocations and O(n) scene walks with uncached transforms.** This caps scene size
   regardless of how good the GPU code is.
5. **JSON as the only structural format** — scene (3.4 s at 20k), asset index, command replies.
6. **Whole-document commands over JNI.** Panel refresh cost grows linearly with the project, on the
   render thread.
7. **No asset pipeline**: no cook step, no import settings, no compression, no async, no hot reload.
8. **No job system.** Import, culling, physics, animation, skinning, shader compile, and asset
   streaming all want workers; there is exactly one thread.
9. **No animation, audio, navigation or networking**, i.e. three of the four things a "game engine"
   must do beyond rendering.
10. **No automated visual verification.** Tests use a recording mock; nothing proves a pixel ever
    looked right, so rendering regressions can only be found by eye.

## 6. What is genuinely good and must survive the transition

- The **command bus** (ADR 0001): one mutation path shared by UI, AI and future CLI tooling. Keep it
  as the *public automation API* even when the UI stops polling JSON.
- The **host-testability discipline**: engine logic builds and tests without a GPU; the mock GL
  records call sequences; every subsystem has host tests. This is why 102 tests exist with no
  device — it must extend to the RHI, not be abandoned.
- **Undo as first-class commands** rather than snapshots.
- **glTF/GLB import quality** (embedded buffers/images, node hierarchy, tangents, materials) — it is
  better than most hobby engines at this size.
- **The AI tool layer's permission model** — ahead of most engines of this size.
- **Documentation honesty**: STATUS/PROGRESS/AUDIT docs distinguish measured, automated and
  device-verified facts. That habit is an asset; the roadmap below depends on it.

## 7. Constraints and non-goals

Constraints that shape every decision:

- Native engine, C++20, no browser/electon layer. (User rule.)
- GL ES 3.0 must remain a supported *baseline* backend — the A17 is a target device, not the
  ceiling. Vulkan/high-end features are quality tiers, not the minimum.
- Android stays a first-class platform; desktop is the next platform, not a rewrite.
- Every phase must keep the app building, installing and running on the A17 at its tier.

Explicit non-goals for the next 12 months (stated so they are not silently promised):

- Full Unity parity (animation graph editor, terrain sculpting suite, asset store, DOTS-style
  burst compiler, console certification, C# scripting). These are multi-year, multi-team items.
- In-house UI toolkit, in-house physics engine, in-house audio mixer, in-house networking stack.
  Adopt proven libraries with permissive licences (see target architecture §14).
- Any feature that cannot be tested here will be marked unverified until a device run exists.

## 8. Risks

| Risk | Impact | Mitigation |
| --- | --- | --- |
| RHI introduced too late | every render feature written twice | make it P0, before any new render feature |
| Renderer rewrite breaks the working APK | regression, lost trust | strangler pattern: new path behind a flag, old path deleted only when parity tests pass |
| Scene storage rewrite breaks scenes/undo | data loss | dual format: read JSON v1, write v2; round-trip tests; keep `Scene` façade |
| Editor protocol change breaks the Compose UI | unusable editor | keep current commands as a compatibility layer; add v2 queries alongside |
| Single developer bandwidth | roadmap slips | phases sized to vertical slices that each leave a shippable state |
| Scope inflation ("add GI now") | nothing finishes | gates: each phase has measurable exit criteria; advanced graphics is P8, not P0 |
| Library churn (Jolt/miniaudio/Recast) | integration risk | wrap each behind an engine-owned interface, one per phase |

## 9. What this assessment could not measure

- **No GPU and no device.** Rendering statements are source-and-API-level; frame times, thermal
  behaviour, driver quirks and Mali-specific performance are unmeasured.
- **No Android toolchain locally**: Kotlin/Gradle/NDK builds happen only in CI; `cmake` and
  `glslangValidator` are absent from this sandbox.
- **No multi-device matrix** (A17 only, and only when the user runs it).
- Single-run timings on one machine: treat as trend data, not benchmarks.
- No memory profiling (no heaptrack/valgrind here); the allocation claims in R4 are read from source,
  not sampled.

## 10. Bottom line

BURHAN is a solid mobile engine with an honest test culture and an architecture that has reached its
ceiling in three specific places: **rendering has no abstraction, the world has no scalable storage
or threading, and the editor's transport is whole-document JSON**. Those three, plus the asset
pipeline and the missing simulation modules, are the difference between "a good prototype engine"
and "an engine that can carry real projects".

None of that requires throwing the code away. It requires a specific order of work:
RHI → render graph → HDR/post → world scale → asset pipeline → editor transport → simulation →
multi-platform → advanced graphics → AI depth. The next two documents define that target and that
order, with the effort and the gates attached.
