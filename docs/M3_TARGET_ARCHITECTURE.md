# M3 target architecture — the engine BURHAN is becoming

This is the architecture the roadmap builds toward. It is a **design**, not a description of the
current tree; the current state is in [M3_ASSESSMENT.md](M3_ASSESSMENT.md). Every irreversible
decision is also recorded as an ADR, and every phase that implements a slice of this document is
gated by tests and by the APK still running on the A17.

## 1. Design axioms

These rules exist to keep a growing engine from rotting. They are enforceable in review.

1. **No graphics API outside its backend.** Engine code names RHI types; only `rhi/gl` and
   `rhi/vk` include GL/Vulkan headers or call entry points. Enforced by a lint that greps for
   `gl::` / `GlApi` outside `rhi/gl`.
2. **Frame-critical code allocates nothing in steady state.** Frame arenas for per-frame data, no
   `std::vector` growth on the hot path, no `std::function` rebuilds per frame. Enforced by arena
   audit tests and by counting allocations in debug builds.
3. **One mutation path.** Commands (ADR 0001) remain the only way to mutate the world from UI, AI or
   tooling; every command is undoable or explicitly marked non-undoable. Engine-internal systems
   mutate through typed APIs that the command layer calls.
4. **Every subsystem is host-testable.** No GPU, no device, no window required for logic tests; the
   RHI is mockable exactly as `GlApi` is today.
5. **One source of truth per concept.** One reflection registry drives inspector UI, serialization,
   AI tool schemas and import settings. No hand-written per-field Kotlin.
6. **Formats are versioned and forward-read.** Scene, asset index and packs carry versions;
   readers accept older versions and refuse newer ones with a clear error.
7. **A feature is "done" when it has: implementation, host tests, an entry in the status docs, and
   an explicit note on whether it has been device-verified.**
8. **Adopt, don't reinvent**, for physics, audio, navigation, compression, windowing and networking;
   wrap each in an engine-owned interface so it can be replaced.
9. **Quality is a data-driven tier**, never a compile-time fork of the engine. The A17 runs the
   lowest tier; a desktop GPU runs the highest.

## 2. Layers

```
┌─────────────────────────────── frontends ────────────────────────────────┐
│ Android editor (Compose)      Desktop editor (later)      CLI / CI tooling│
└───────────────┬───────────────────────┬───────────────────────┬──────────┘
                │  command bus + view protocol (ADR 0001, 0004)  │
┌───────────────▼───────────────────────▼───────────────────────▼──────────┐
│ editor_core: commands, undo, selection, property registry, panels, gizmos │
├──────────────────────────────────────────────────────────────────────────┤
│ ai: tool layer (schemas from property registry), planner, verifier        │
├──────────────────────────────────────────────────────────────────────────┤
│ runtime: Engine (frame loops, phases, scene services, play mode)         │
├──────────────┬───────────────┬───────────────┬───────────────┬───────────┤
│ simulation   │ world         │ assets        │ renderer      │ scripting │
│ physics      │ ECS storage   │ import/cook   │ render graph  │ Lua +     │
│ animation    │ transforms    │ cache/stream  │ passes, tiers │ bindings  │
│ audio        │ queries       │ packs         │ post, shadows │ events    │
│ navigation   │ prefabs       │ hot reload    │ IBL/GI        │ sandbox   │
└──────────────┴───────┬───────┴───────┬───────┴───────┬───────┴───────────┘
                       │               │               │
┌──────────────────────▼───────────────▼───────────────▼───────────────────┐
│ rhi: device, pipelines, resources, command lists, swapchain, capabilities │
│  gl (ES 3.0/3.2)  |  vk (Android + desktop)  |  null/mock (tests)         │
├──────────────────────────────────────────────────────────────────────────┤
│ core: jobs, memory arenas, reflection, serialization, math, log, profile  │
├──────────────────────────────────────────────────────────────────────────┤
│ platform: window/input/files/GL context — Android (EGL), desktop (SDL3)   │
└──────────────────────────────────────────────────────────────────────────┘
```

## 3. Module catalogue

| Module | Responsibility | Today | Target phase |
| --- | --- | --- | --- |
| `core/jobs` | work-stealing pool, job graph, parallel-for, fences | absent | P0 |
| `core/memory` | frame/linear arenas, tagged heaps, budgets | absent | P0 |
| `core/reflect` | type/field registry, enum names, ranges, categories | absent | P1 |
| `core/serialize` | binary writer/reader, versioning, chunk stream | JSON only | P0/P2 |
| `core/profile` | scoped CPU/GPU timers, counters, Tracy bridge | counters only | P0 |
| `rhi` | device/pipeline/resource/command abstraction + capabilities | absent (`GlApi`) | P0 |
| `rhi/gl` | ES 3.0 baseline backend | implicit in `renderer.cpp` | P0 |
| `rhi/vk` | Vulkan 1.1+/1.3 backend (Android + desktop) | absent | P6 |
| `rhi/mock` | recording backend for tests | `tests/mock_gl.hpp` | P0 (port) |
| `render/graph` | pass declarations, transient pool, ordering, debug views | absent | P0/P1 |
| `render/passes` | shadow, forward+, post chain, overlays | hand-coded | P1 |
| `world` | entity storage, transform cache, queries, prefabs | `Scene` map | P2 |
| `assets` | import, cook, cache, streaming, packs | synchronous DB | P4 |
| `sim/physics` | Jolt wrapper: bodies, shapes, queries, character | own solver | P5 |
| `sim/anim` | clips, skinning, blend trees, state machine | absent | P5 |
| `sim/audio` | miniaudio: mixer, 3D, buses, streaming | component only | P5 |
| `sim/nav` | Recast/Detour: build, query, agents | absent | P5 |
| `sim/net` | ENet transport, replication, authority | absent | P8 |
| `scripting` | Lua VM, bindings, events, hot reload, sandbox | Lua update loop | P3 |
| `editor_core` | commands, undo, properties, panels, gizmos | `EditorSession` | P3 |
| `ai` | tool schemas, planner, verifier, permissions, audit | tool registry | P7 |
| `platform` | window, input, files, SAF, EGL/SDL3 | Android only | P0/P6 |

## 4. RHI contract (the pivotal design)

The RHI is deliberately **explicit and handle-based**, with no hidden global state, so that GL and
Vulkan can both implement it. Sketch (abridged; the real header lands in P0):

```cpp
namespace burhan::rhi {

enum class Backend { Null, GLES3, Vulkan };
enum class Format { R8, RGBA8, RGBA8Srgb, RGBA16F, R11G11B10F, D16, D24S8, D32F, BC7, ASTC4x4 };
enum class Usage { Sampled, ColorTarget, DepthTarget, Storage, Vertex, Index, Uniform };

struct Capabilities {                 // what a device can do; drives quality tiers
    int maxColorAttachments = 1;
    int maxTexture2D = 2048;
    int maxDrawIndirect = 0;          // 0 = unsupported
    bool computeShaders = false;
    bool indirectDraw = false;
    bool multiDrawIndirect = false;
    bool timestamps = false;
    bool anisotropy = false;
    bool textureCompressionASTC = false;
    bool textureCompressionETC2 = false;
    bool wireframe = false;           // debug only
    std::string deviceName, driverVersion, tierReason;
};

struct TextureDesc { Format format; uint32_t width, height, depthOrLayers; uint32_t mips;
                     Usage usage; const char* debugName; };
struct BufferDesc  { Usage usage; uint64_t size; const void* initial; const char* debugName; };

class Device {
public:
    virtual ~Device() = default;
    virtual const Capabilities& capabilities() const = 0;
    virtual ResourceHandle createTexture(const TextureDesc&) = 0;
    virtual ResourceHandle createBuffer(const BufferDesc&) = 0;
    virtual PipelineHandle createGraphicsPipeline(const GraphicsPipelineDesc&) = 0;
    virtual void destroy(ResourceHandle) = 0;

    // One command list per pass; the graph submits them in dependency order.
    virtual CmdList* beginCommands(const char* passName) = 0;
    virtual void submit(CmdList*) = 0;
    virtual void waitIdle() = 0;
};

}  // namespace burhan::rhi
```

Design rules for the contract:

- **No per-frame creation.** Pipelines are created at load/compile time; the graph never creates a
  pipeline mid-frame.
- **Bindless-lite**: fixed texture slots (16) and a single uniform ring buffer per frame, so GL and
  Vulkan agree. Full bindless is a Vulkan-only optimisation behind the same API later.
- **Uniforms as structures**: per-frame, per-view, per-material and per-object blocks; uploaded once
  per frame from an arena. Replaces ~30 `setFloat` calls per draw.
- **Explicit barriers only for Vulkan**; the GL backend ignores them, but the graph always emits
  them, so the Vulkan port is a backend, not a redesign.
- **Capabilities drive quality**: the tier is chosen from `Capabilities` + device profile, not from
  `#ifdef`.

Migration (strangler, no big bang): `Renderer` keeps its public surface (`submit`, `render`) while
its internals are rewritten over the RHI; the mock backend records at RHI level so the 102 existing
tests keep working; the GL backend initially calls through the existing `GlApi` table, so the loader
and shader path stay untouched until the Vulkan work.

## 5. Render graph

```cpp
graph.addPass("shadow.directional")
     .writes(shadowAtlas, DepthWrite)
     .uses(lightBuffers)
     .setExecute([](PassContext& ctx) { /* draws */ });

graph.addPass("opaque")
     .reads(shadowAtlas, IbL, lightGrid)
     .writes(hdrColor, depth)
     .setExecute(...);
```

- Passes declare resources; the graph computes order, aliases transients, and emits barriers.
- Built-in passes: `shadow.*`, `opaque`, `transparent`, `sky`, `ssao`, `bloom`, `tonemap`,
  `taa.resolve`, `overlay` (grid/gizmos), `debug.*` (wireframe, normals, shadow-cascade view).
- Transients live in a pool keyed by (format, size, usage); resolving them for GL means attaching
  framebuffers to textures, which the GL backend does internally when the graph asks for a target.
- Debug views come from the graph for free (render any pass output to the screen), which is how the
  "why is my model black" class of bug stops being guesswork.

## 6. Renderer feature set by quality tier

| Feature | Tier 0 Mobile (A17) | Tier 1 Mobile+ | Tier 2 Desktop High | Tier 3 Ultra (later) |
| --- | --- | --- | --- | --- |
| Backend | GL ES 3.0 | GL ES 3.2 / Vulkan | Vulkan 1.3 | Vulkan 1.3 |
| Lighting path | forward+, 8 point + 1 dir | forward+, clustered 32 | clustered 128 + IBL | clustered + DDGI probes |
| Colour | HDR RGBA16F, ACES | HDR, AgX option | HDR + grading LUT | same |
| Shadows | 1 cascade, 1024–2048, 3×3 PCF | 2 cascades + point atlas | 4 CSM + spot/point atlas | virtual shadow maps |
| AA | FXAA optional | MSAA 2× or FXAA | MSAA 4× + TAA | TAA + upscale |
| Post | ACES + optional FXAA | + bloom | + SSAO, bloom, TAA | + SSR, volumetrics, DoF |
| Textures | ETC2/ASTC where supported | ASTC | BC7/ASTC | BC7/ASTC |
| Draw strategy | batched + instanced | + indirect | GPU culling + indirect | GPU-driven megabuffer |
| LOD | off | 2 levels | 4 levels + impostors | virtual geometry |

The tier is a **profile asset** (JSON/`.bsn`-style, versioned): resolution scale, shadow settings,
post toggles, texture budget, light limits, max LOD, streaming budget. Device profiles ship with the
engine (`profiles/mobile-low.json`, `mobile-high.json`, `desktop-high.json`) and a project can pin a
minimum tier.

## 7. World model

Goals: 100k+ entities at 60 fps on desktop, 20–40k on mobile, cached transforms, cheap queries,
prefabs, stable ids for scenes/undo/AI.

Recommendation (ADR 0003): **flecs** as the storage/query engine behind a `World` façade, with a
spike gate.

- `World` owns `flecs::world`; components are plain C++ structs registered with the reflection layer.
- `Scene` remains the editor-facing façade (`createEntity`, `find`, `setParent`, `worldMatrix`,
  materials) and forwards to `World`; existing tests and undo commands keep compiling.
- Entity ids become a **handle**: `{index:40, generation:24}` exposed as a 64-bit value; the editor
  and scripts keep using `EntityId`, so the change is internal.
- Transform hierarchy uses cached world matrices updated once per frame by a jobbed pass with dirty
  propagation; queries read the cache, never recompute chains.
- Prefabs are flecs prefabs + an engine-level "prefab asset" record; instantiation is a command with
  a composite undo entry.
- Scene storage becomes **binary chunked** (P2): string table, component arrays, version header,
  optional compression. JSON v1 remains readable forever (import path), and JSON export remains for
  debugging/diffs.

If the flecs spike fails its gate (undo/editor friction, binary size, determinism), the fallback is
an in-house sparse-set storage with the same `World` interface — the façade is the insurance either
way.

## 8. Asset pipeline

```
source file ──import (per-asset settings)──► cooked artefact ──► content-addressed store
     │                     │                        │                     │
  .glb/.fbx/.png     importer registry        meshoptimizer,        pack per tier/
  .wav/.ogg/.lua     (plugin per type)        BasisU/ASTC, LODs,    platform, hashes,
                                              collision hulls       hot-reload watch
```

- **Ids**: GUID per source file, content hash per cooked artefact, so ids survive renames and
  re-cooks are incremental (the `forge-asset-pipeline` skill's NEW/CHANGED/UNCHANGED model).
- **Import settings** per asset (scale, unit conversion, normals mode, compression, LOD bias,
  texture type, max size) stored beside the source and edited in the inspector.
- **Async**: import and cook run on worker threads with progress events; the render thread never
  blocks. Large files stream in with a placeholder and a visible state, never a frozen frame.
- **Cook step** (offline, also available in-editor): meshoptimizer vertex cache/overdraw
  optimisation + LOD chain, BasisU/ASTC textures with mips in the file, optional Draco geometry,
  audio format conversion, Lua bytecode.
- **Packs**: chunked, memory-mapped on desktop, `AAssetManager`-streamed on Android; per-tier
  variants (Tier 0 textures at half resolution, for example).
- **Hot reload**: file watcher → reimport → asset event → live entities update. Editor-only.

## 9. Threading model

| Thread | Owns | Runs |
| --- | --- | --- |
| Main | world mutation, commands, scripting, play mode | fixed-step simulation, frame phases |
| Render | RHI submission only | graph execution, GPU resource updates |
| Workers (N = cores−1) | jobs | culling, transform update, skinning palette, import/cook, navmesh build, shader compile |
| Asset IO | file reads, decode | streaming, decompression |
| Audio | mixer callback | mixing, streaming buffers (never blocks) |
| AI/network (optional) | provider calls, sockets | outside the frame; results arrive as commands on main |

Frame phases: `input → commands → fixedUpdate(sim) → animation → transform cache → cull → submit →
graph render → present → editor events`. Each phase is a scoped profiler zone; budgets are asserted
in tests at Tier 0 settings.

## 10. Editor architecture

- **`editor_core` (C++)** owns: command registry + undo, selection, property registry, panel view
  models, gizmo interaction, asset browser model, play-mode state, AI tool exposure. It has no UI
  dependency and is host-tested (today most of this is in `EditorSession`, which becomes a thin
  adapter over `editor_core`).
- **Property registry** (reflection) generates inspector fields, AI tool schemas and serialization.
  New components stop requiring Kotlin changes.
- **Transport v2** (ADR 0004): keep the JSON command bus as the *automation API*, add:
  - property descriptors requested once per type, then value patches (`{id, field, value}`);
  - paged hierarchy with `sinceRevision` deltas instead of full dumps;
  - batched multi-command frames (`{"cmds":[...]}`) so a UI action is one JNI round trip;
  - binary path for high-rate data (viewport stats, gizmo drags) using a packed struct.
- **Desktop editor**: same `editor_core`, different shell (decision at P6; candidates: SDL3 + ImGui
  for tooling speed, or a retained-mode UI if a DCC-style editor is wanted). Compose stays the
  Android shell.
- **Panels to add**: multi-select + box select, prefab editor, material graph (typed node graph →
  shader), animation timeline, terrain sculpting, build/settings, profiler, asset import settings.

## 11. Simulation modules

| System | Choice | Licence | Why | Engine-owned interface |
| --- | --- | --- | --- | --- |
| Physics | **Jolt Physics** | MIT | production-proven, multithreaded, deterministic, Android/ARM64 | `sim/physics` bodies/shapes/queries; `RigidBodyComponent` maps to it |
| Animation | own runtime + glTF clips | MIT (own) | skinning, blend trees, state machine are small; editors are the cost | `sim/anim` pose/sampler/state machine |
| Audio | **miniaudio** | public domain / MIT-0 | one file, decode + mix + 3D + backends per platform | `sim/audio` device, buses, emitters |
| Navigation | **Recast & Detour** | zlib | the standard for navmesh build/query | `sim/nav` builder, query, agent |
| Networking | **ENet** first | MIT | small, reliable-UDP, good enough for co-op | `sim/net` transport + replication |
| Scripting | **Lua 5.4** (existing) | MIT | already integrated and tested | `scripting` VM, bindings, events |
| Windowing | **SDL3** on desktop | zlib | one API for Win/Linux/macOS, Vulkan surface | `platform/window` |
| GPU debug/profiling | **Tracy** | BSD-3 | CPU+GPU zones, Android support | `core/profile` |

All are permissively licensed, all are wrapped: no leaky types in public headers, so a swap is a
module change, not an engine change.

## 12. Platform and backend matrix

| Platform | Window/input | Backend | Tier range | Phase |
| --- | --- | --- | --- | --- |
| Android (arm64) | EGL + GLSurfaceView / GameActivity | GL ES 3.0 → Vulkan | 0–1 | today / P6 |
| Linux, Windows | SDL3 | Vulkan, GL 4.6 fallback | 2–3 | P6 |
| macOS (later) | SDL3 | MoltenVK | 2 | P8+ |
| iOS (later) | UIKit | Metal via RHI (new backend) | 1–2 | P9+ |
| Headless (CI, server) | none | null backend + software GL (ANGLE/SwiftShader) | tests | P1 |

## 13. Testing and verification strategy

| Layer | What | Where |
| --- | --- | --- |
| Unit | every core module, mock RHI, mock FS | host, every push (exists, grows) |
| Integration | import → world → render graph → submit; scene save/load; undo | host |
| Golden image | render fixed scenes through the graph in headless software GL, compare RMS | CI (spike in P1; needs ANGLE/SwiftShader on the runner) |
| Determinism | same inputs → identical transform/physics output, twice | host |
| Fuzz | GLB/PNG/OGG/Lua parsers with mutation corpora | host, nightly |
| Performance | per-phase budgets (ms) with tolerance thresholds, tracked over time | host + device |
| Device | A17 checklist per milestone, screen recordings for visual features | user device |
| Packaging | APK contents, ABI, shader presence, size delta | CI (exists) |

Honest position: this sandbox has no GPU and no device, so **golden images are a CI capability we
must prove (P1 spike), not a claim**. Until a runner renders, visual correctness stays a device
checklist item.

## 14. Dependencies and licences

| Dependency | Use | Licence | Introduced |
| --- | --- | --- | --- |
| glm, stb_image, nlohmann/json, Lua 5.4 | existing | MIT / PD / MIT / MIT | in tree |
| flecs | world storage/queries/prefabs | MIT | P2 |
| meshoptimizer | mesh optimisation, LODs | MIT | P4 |
| Basis Universal (basisu) | KTX2/Basis texture compression | Apache-2.0 | P4 |
| KTX-Software (libktx) | container + transcode | Apache-2.0 | P4 |
| Jolt Physics | rigid bodies | MIT | P5 |
| miniaudio | audio | PD/MIT-0 | P5 |
| Recast & Detour | navigation | zlib | P5 |
| Tracy | profiling | BSD-3 | P0 |
| SDL3 | desktop windowing/input | zlib | P6 |
| volk, Vulkan-Headers, VMA | Vulkan loading + memory | Apache-2.0 / MIT / MIT | P6 |
| ENet | transport | MIT | P8 |
| Draco (optional) | geometry compression | Apache-2.0 | P4/P8 |

Policy: permissive only (MIT/BSD/Apache/zlib/PD). Anything GPL stays out of the engine core. Every
addition gets a row here, a licence file under `third_party/`, and a `docs/` note.

## 15. What we deliberately do not build

- A UI toolkit (use Compose on Android; ImGui or a minimal retained UI on desktop).
- A physics solver beyond the interim one (Jolt instead), or an audio mixer (miniaudio), or a
  navmesh generator (Recast).
- A C#/TypeScript scripting VM. Lua stays; visual scripting compiles to the graph/command layer.
- A home-grown shader language. GLSL(+SPIR-V via glslang) with a variant preprocessor.
- A cloud service, account system or asset store. Projects are folders.

## 16. How this stays honest

Each phase ends with: code, host tests, a CI run, an APK, a `M3_PROGRESS` entry stating what is
verified on device versus automated, and an updated status doc. Anything that cannot be verified
here (GPU behaviour, framerates, driver quirks) is labelled unverified rather than implied. If a
phase's gate fails, the phase does not "complete" — it reports the failure, like the M2 work did.
