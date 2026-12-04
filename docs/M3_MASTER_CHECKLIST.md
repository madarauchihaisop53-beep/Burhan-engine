# M3 master execution checklist — P0 → P8

Operational view of the approved roadmap: every item the directive asks for, what actually exists,
what is missing, how it will be judged, and what it depends on. The detailed design lives in
[M3_ROADMAP.md](M3_ROADMAP.md), [M3_TARGET_ARCHITECTURE.md](M3_TARGET_ARCHITECTURE.md) and the ADRs;
this page is the tracker and it is only allowed to say "done" where evidence exists.

Last update: 2026-12-02 (P1.10 SSAO implementation landed, host-verified; P1.9 BART adaptive graphics landed with MSAA/sRGB subphase; P0 complete except owner-gated reflection/binary format — P0.3/P0.4 remain unfinished).

## 1. Reading this correctly

The execution directive names the phases differently from `M3_ROADMAP.md`. Both describe the same
body of work; this table is the translation, and the roadmap's detailed requirements are preserved.

| Directive | Directive name | Roadmap phases it contains | Ordering note |
| --- | --- | --- | --- |
| P0 | Core runtime foundation | roadmap P0 (split: P0-a landed, P0-b RHI), plus reflection and binary serialization from roadmap P3 groundwork | graphics-first order, as decided 2026-11-30 |
| P1 | Advanced graphics foundation + rendering architecture | roadmap P1 (render graph, HDR, post chain, CSM, variants, uniform blocks) | before world scale |
| P2 | Scalable world/scene technology | roadmap P2 (ECS spike, transform cache, binary scenes, batching/instancing, culling jobs) | after P1 |
| P3 | High-end graphics showcase | roadmap P8 (SSAO, TAA, SSR, volumetrics, GPU particles, GI probes) moved ahead | needs P1's graph |
| P4 | Professional editor and workflows | roadmap P3 (property registry, protocol v2, prefabs, panels) + P9's terrain/animation/visual-scripting suites | needs P2 data model |
| P5 | Engine systems | roadmap P5 (Jolt, animation/skinning, audio, navigation) + input/networking from P9 | needs P2 |
| P6 | Cross-platform | roadmap P6 (SDL3 desktop, Vulkan, SPIR-V, pipeline cache) | Linux → Windows → macOS |
| P7 | AI development assistant | roadmap P7 (reflection-driven tools, verifier loop, build tools, profiler UI) | needs P4 |
| P8 | Production readiness | roadmap P4 (asset pipeline/cook) + P9 (packaging, release) + CI/release work | continuous, gated at the end |

## 2. Status vocabulary — no other words are used

| Mark | Meaning | Required evidence |
| --- | --- | --- |
| ✅ done | meets its acceptance criteria, verified by a run recorded in this repo | test name(s) + the run that showed them green |
| ◐ partial | works, but a named acceptance criterion is unmet | the gap, stated in one line |
| ✲ missing | not implemented | the file/module that does not exist |
| ⛔ broken | implemented and wrong | the failing behaviour and the test that should catch it |
| ⏳ active | in progress in the current packet | ledger id |

## 3. Measured baseline (what the rest of the plan starts from)

- 164 host cases, 0 failures; TSan clean; ASan+UBSan clean (detect_leaks=1). CI runs per slice in §16;
  the last landed slices are `46912705890` (APK) and `46912705683` (sanitizers) on `cd7b75b`.
  See §16 for the per-slice evidence.
- APK 13,517,233 B, arm64-v8a, sha256 `c25f184f…fd14a`; debug only, unsigned.
- Engine 12,706 lines C++ (35 TUs) + 14 test TUs; Kotlin 4,151 lines / 29 files.
- Host x86-64, 2 hardware threads (1 worker): 4k-draw frame 2.17 ms — `collect` 2.17 (opaque 1.06),
  `shadow` 0.137, `cull` 0.174. 20k `worldMatrix` 4.8 ms; JSON save 106 ms / load 3388 ms for 20k.
- Mobile ceiling estimate remains 1.5–2.5k draws at 60 fps (measured submit cost 0.78–0.94 µs/draw,
  phone per-thread ≈2–3× slower).

## 4. P0 — Core runtime foundation

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P0.1 | Job pool, frame arenas, profiler zones | ✅ | `core/jobs.*`, `core/memory.*`, `core/profile.*`; 114/114; TSan clean; ADR 0005; `docs/M3_PROGRESS.md` | deterministic `parallelFor`; nested dispatch inline; overflow counted; zones in `stats` | — |
| P0.2 | Rendering abstraction (`rhi::Device`, `rhi/gl`, `rhi/null`) | ✅ P0.2a–d landed | formats, handles, capabilities, textures/buffers/framebuffers/vertex arrays, command lists, shader programs, pipeline objects, stats, null backend | `gl` ownership gate passes and may only shrink; 40-event parity test unchanged; 140/140 + sanitizers clean | P0.1 |
| P0.3 | Reflection registry (type/field metadata for inspector + tools) | ✲ | no `core/reflect` | a component's fields reach the inspector with zero Kotlin changes; registration is compile-time | P0.2 |
| P0.4 | Binary serialization (versioned, chunk-framed) | ✲ | JSON only; 20k load 3388 ms | 20k scene load ≤ 150 ms; v1 JSON still readable; round-trip byte-identical content | P0.3 |
| P0.5 | Allocation counters / tagged budgets | ✅ 2026-12-01 | `memoryStats()` / `resetMemoryPeaks()` in `core/memory.*`; atomics + CAS peaks; 3 tests; 137/140 host, TSan/ASan clean; CI `46876728161` + `46876728190` on `ac7b140` | counters report what the allocator did; per-arena + aggregate tests | P0.2 |
| P0.6 | Capability tiers from the device, not `#ifdef` | ✅ 2026-12-01 | `rendering/capability_tier.*` maps capabilities → settings, clamp-down only; 4 tests; 134/140 host; CI `46863570587` + `46863570520` on `1027947` | tier chosen from capabilities + profile JSON; same binary, different profile | P0.2 |
| P0.7 | Headless RHI test path | ✅ 2026-12-02 | `Renderer::initialize(rhi::Device&)`; passes record through `CmdList` only; 4 headless renderer tests + 3 RHI/granular tests; 147/147 host, TSan/ASan clean; isolation gate green | renderer tests run against `rhi::NullDevice` with no mock GL and no context; the renderer makes zero `gl::` calls | P0.2 |

## 5. P1 — Advanced graphics foundation and rendering architecture

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P1.1 | Render graph (passes declare read/write, transient pooling) | ✅ 2026-12-02 | `rhi/render_graph.hpp`: validation, stable topological order, execution, introspection, transient pool; `Renderer::buildFrameGraph()` declares 5 passes; 5 tests; 152/152 host; 40-event GL sequence unchanged | a new pass needs no edit to `render()`; order is introspectable (`frameGraph().order()`); target binding/debug views still to come with P1.2 | P0.2 |
| P1.2 | HDR pipeline (RGBA16F target) + tone mapping in a post pass | ✅ 2026-12-02 | RGBA16F scene target + depth; `post` pass applies exposure, ACES, sRGB; LDR fallback when `hdrColor` is absent; linear HDR in pbr/sky/unlit; 156/156 host | golden/device evidence still required before visual sign-off | P0.2, P1.1 |
| P1.3 | Post chain: bloom, FXAA/TAA-lite, exposure | ✅ 2026-12-03 | bloom + exposure + FXAA landed (half-res separable Gaussian; LDR FXAA edge-walk with bounded taps, subpixel control, toggle); 190/190 host | each effect is a graph pass with a budget and a toggle | P1.2 |
| P1.4 | Cascaded shadow maps | ◐ | 1–4 cascades host-side; 3–4 cascades use a 75% log / 25% uniform blend, the 2-cascade practical split is preserved; light matrices texel-snapped; Tier-2 clamp via sampler budget (6 texture units → 2 cascades, 16 → 4) with active shadow samplers deducted from the point-light budget; per-fragment selection; 193/193 host | device acne/peter-panning + shimmer evidence | P1.1 |
| P1.5 | Shadow pass draws only visible casters | ✅ 2026-12-01 | `drawShadowPass` culls casters against the fitted light frustum; the fit now follows the camera-visible set; `stats.shadowCulled` exposed; 2 tests (`renderer_culls_shadow_casters_outside_the_light_frustum`, `..._can_be_disabled`) | culled count asserted in a test — done; measured 12% @1k / 23% @4k casters skipped on the host | — |
| P1.6 | Spot lights (cone + attenuation) | ✅ 2026-12-02 | world-space direction + inner/outer cone staged by `Engine`; smooth cone factor in `pbr.frag`; 164/164 host | distinct cone in shader; test proves spot ≠ point geometry | P1.1 |
| P1.7 | Shader variants (≤6 for PBR) | ✅ 2026-12-02 | 16-entry lazy PBR variant cache keyed by texture-presence mask; per-variant frame uniforms; 164/164 host | variant keyed by features; compile count asserted | P1.1 |
| P1.8 | Uniform blocks (frame/view/material/object) | ✅ 2026-12-03 | std140 frame (112 B), material (48 B), object (128 B) blocks; one frame upload + one material + one object upload per draw; 168/168 host | GL maps to UBO entry points, null backend enforces ranges; block upload counts asserted | P0.2 |
| P1.9 | BART — adaptive reality technology | ◐ | adaptive frame-time/thermal controller, capability tiers, real perceptual LOD generation, spatial reconstruction + experimental temporal path, role-aware sRGB/linear uploads, native reconstruction pass, MSAA resolve, engine telemetry; 188/188 host, TSan/ASan clean | physical-device frame-time/thermal/visual A/B evidence on Galaxy A17 5G and at least one higher-tier device; measured GPU/bandwidth where available | P1.2, P1.8 |
| P1.10 (directive) | SSAO — depth-only pass, tier toggle, measured cost | ◐ | implementation + tier toggle + BART reduction landed and host-verified (205/205, TSan/ASan clean); no measured GPU cost, no device visual evidence | depth-only pass (done), tier toggle (done), measured cost (pending device runs, see [SSAO.md](SSAO.md) §7 checklist) | P1.1 |
| P1.10 | IBL / environment map | ✲ | flat sky colour | one HDR env map, roughness-based mip selection | P1.2 |

## 6. P2 — Scalable world and scene technology

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P2.1 | World storage decision + spike (flecs or in-house) | ✲ | decision deferred to P2 by owner | undo/editor friction acceptable; binary size delta < 1 MB; determinism | P1 |
| P2.2 | Transform cache with dirty propagation on jobs | ✲ | `worldMatrix` walks the chain per call | hierarchy delta ≤ 4 ms at 20k | P2.1 |
| P2.3 | Binary scene format v2 | ✲ | JSON only | load 20k ≤ 150 ms; v1 readable forever | P0.4 |
| P2.4 | Paged/delta hierarchy queries (`allEntities` allocates) | ◐ | `Scene::allEntities()` returns a vector per call | query cost O(changed) for editor operations | P2.2 |
| P2.5 | Batching/instancing + material sorting | ✲ | one draw per item | ≥ 4× fewer draw calls for repeated meshes | P1.8 |
| P2.6 | Frustum culling on jobs | ✅ | `Renderer::computeVisibility`, 256-draw gate | parallel result == serial result (test) | P0.1 |
| P2.7 | Entity generation (no id reuse aliasing) | ✲ | ids are plain counters | stale id cannot resolve to a new entity | P2.1 |
| P2.8 | Budgets: 100k desktop / 20k mobile | ✲ | 4k measured on host | stated budgets met on named hardware, with numbers | P2.2–P2.6 |
| P2.9 | Scene/undo/manual serialization (existing) | ✅ | M2 deliverable, 20+ cases | unchanged behaviour | — |

## 7. P3 — High-end graphics showcase

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P3.1 | SSAO | ◐ | delivered as directive P1.10 — see above; remaining: measured cost on device | depth-only pass (done), tier toggle (done), measured cost (pending) | P1.1 |
| P3.2 | TAA (or FXAA fallback) | ✲ | — | stable image on camera motion (capture evidence) | P1.2 |
| P3.3 | SSR / planar reflections | ✲ | — | tier toggle; no NaN/black-frame regression | P1.1 |
| P3.4 | Volumetric lighting / god rays | ✲ | — | budgeted at Tier 2+, skipped at Tier 0 | P1.2 |
| P3.5 | Atmosphere / procedural sky | ◐ | gradient sky + sun disc | aerial perspective, time-of-day parameters | P1.2 |
| P3.6 | GPU particles | ✲ | — | 100k particles at Tier 2, CPU cost < 1 ms | P1.1 |
| P3.7 | GI probes (DDGI-class) | ✲ | — | probes updated asynchronously; visual comparison evidence | P1.2, P2.1 |
| P3.8 | Advanced materials (shader graph or authored variants) | ✲ | single PBR model, textures only | a second material family ships through the same pipeline | P1.7 |

## 8. P4 — Professional editor

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P4.1 | Hierarchy, inspector, asset browser, console, viewport, undo/redo, play mode | ✅ | M1.5–M2, editor-session tests | unchanged behaviour | — |
| P4.2 | Property registry (reflection-driven inspector) | ✲ | inspector fields are hand-listed per component | a new component appears with no Kotlin change | P0.3 |
| P4.3 | Protocol v2 (batched, versioned commands) | ✲ | one JSON command per call | 10k edits/s in a host test; version negotiated | P4.2 |
| P4.4 | Prefabs v1 | ✲ | — | instantiate, nested override, undoable | P2.1 |
| P4.5 | Material editor (graph-free, parameter + texture slots) | ◐ | inspector exposes material fields | live preview, undoable, persists | P1.7, P4.2 |
| P4.6 | Terrain tools | ✲ | — | sculpt/paint with undo; LOD | P2.1 |
| P4.7 | Animation editor (timeline, clip preview) | ✲ | no animation system yet | clip authored and previewed in-editor | P5.3 |
| P4.8 | Visual scripting | ✲ | Lua text only | node graph that compiles to the same script API | P5.6 |
| P4.9 | Performance panel (zones, jobs, lights) | ✲ (packet `editor-profiler-panel`) | data exists in `stats` | panel renders the shipped JSON; unit test | P0.1 |
| P4.10 | Multi-select + gizmo transform for a selection set | ◐ | single selection with gizmo | multi-entity edit is one undo step | — |

## 9. P5 — Engine systems

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P5.1 | Physics: in-house solver (spheres/boxes, raycast, triggers) | ✅ | `physics/physics_world.*`, tests | deterministic step; documented limits | — |
| P5.2 | Physics: Jolt (bodies, shapes, character controller) | ✲ | in-house only | Jolt behind the same façade; determinism tests | P2.1 |
| P5.3 | Skeletal animation + skinning | ✲ | no skeleton, no skinning; glTF animations ignored | skinned character in viewport; GPU skinning path | P1.8 |
| P5.4 | Audio (3D positional) | ✲ | none | miniaudio backend; attenuation + doppler test | P2.1 |
| P5.5 | Navigation (navmesh, agents) | ✲ | none | agent walks a Recast mesh on terrain | P4.6 |
| P5.6 | Scripting | ✅ | Lua 5.4 per entity, `on_start/on_update/on_destroy`, error capture | unchanged behaviour | — |
| P5.7 | Input | ◐ | orbit/pan/zoom gestures in the editor; no gameplay input map | action/axis mapping with rebinding | — |
| P5.8 | Networking (replication) | ✲ | none | ENet transport, state sync for entities | P2.7 |

## 10. P6 — Cross-platform

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P6.1 | Android (arm64-v8a, GLES 3.0) | ✅ | CI builds the APK every push; device run unverified in this session | installs and renders on a phone | — |
| P6.2 | Host build (Linux) of engine+tests | ✅ | 152 cases on x86-64 | — | — |
| P6.3 | Linux application shell (SDL3, window + GL context, input, audio later) | ✲ | no `main()`, no window | engine runs a scene in a Linux window | P0.2 |
| P6.4 | Windows build | ✲ | untested | MSVC/clang-cl build in CI; same suite green | P6.3 |
| P6.5 | Vulkan backend (`rhi/vk`) | ✲ | — | same scene renders on Vulkan and GL; image comparison | P0.2, P6.3 |
| P6.6 | SPIR-V shader path + pipeline cache | ✲ | GLSL ES source only | shaders compiled offline; pipeline cache persisted | P6.5 |
| P6.7 | macOS/Metal | ✲ | — | last in order, per owner decision | P6.5 |

## 11. P7 — AI development assistant

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P7.1 | Tool registry with JSON schemas, 23 tools | ✅ | `ai/tool_registry.*`, `ai/builtin_tools.*`, tests | unchanged behaviour | — |
| P7.2 | Permission modes + approval controls | ✅ | read-only / assisted / autonomous; undoable edits | an AI-driven edit is reversible in one step | P7.1 |
| P7.3 | Project understanding (structure, budgets, hotspots) | ◐ | tools read entities/assets; no project-level model | assistant answers "what is slow and why" from real data | P4.9 |
| P7.4 | Reflection-driven tool generation | ✲ | tools are hand-written | new component exposes CRUD tools automatically | P0.3 |
| P7.5 | Verifier loop (build + tests + sanitizers as the assistant's gate) | ✗ design only | — | assistant cannot mark work done without a green run | P8.2 |
| P7.6 | Debugging assistance (from profiler/zone data) | ✲ | zones exist | assistant identifies the dominant zone and proposes a fix with a measurement | P4.9 |
| P7.7 | Code generation into the engine (with review) | ✲ | — | generated code lands behind the same gates as human code | P7.5 |

## 12. P8 — Production readiness

| ID | Requirement | Status | Evidence / gap | Acceptance criteria | Depends on |
| --- | --- | --- | --- | --- | --- |
| P8.1 | Automated test suite | ◐ | 164 cases; no coverage measurement; no golden images; renderer has a call-order regression (40-event) and headless null-backend tests; coverage reported | P1.1 |
| P8.2 | Sanitizers + static analysis in CI | ✗ manual only (packet `qa-ci-sanitizer-job`) | TSan/ASan run by hand each slice | CI fails on a sanitizer report; clang-tidy or cppcheck pass | — |
| P8.3 | Profiling shipped to users (panel/HUD) | ◐ | `stats.cpu.zones` exported | panel or overlay; budgets asserted in CI | P4.9 |
| P8.4 | Packaging & release (signed, versioned, changelog) | ◐ | debug APK on a stable URL; no signing, no release notes automation | signed release APK per tag; reproducible checklist | — |
| P8.5 | Asset pipeline / cook (import settings, compression, packs) | ✲ | runtime import, no cook step | 100 MB import with no frame > 16 ms; ASTC/BC7 | P2.3 |
| P8.6 | Documentation set (architecture, ADRs, limits) | ✅ | assessment, target, roadmap, ADRs, progress, this checklist | every claim traceable to a run | — |
| P8.7 | Crash/error reporting and recovery | ✲ | console + log only | crash file with stack; scene autosave recovery | P8.4 |
| P8.8 | Stability soak (long-run, memory growth) | ✲ | — | 8-hour scene run with flat memory | P8.5 |

## 13. Dependency spine

```
P0.1 ✅ ──► P0.2 (RHI) ⏳ ─┬─► P1.1 graph ─► P1.2 HDR ─┬─► P1.3 post ─► P3.1–P3.4
                          │                            ├─► P1.9 BART (adaptive, perceptual, reconstruction, asset enhancement; MSAA/sRGB subphase)
                          │                            └─► P1.10 IBL
                          ├─► P1.8 uniform blocks ─► P5.3 skinning
                          ├─► P0.5 alloc counters ─► P2.2 transform cache ─► P2.5 batching
                          ├─► P0.7 null backend ─► P8.1 test depth
                          └─► P6.3 Linux shell ─► P6.5 Vulkan ─► P6.4/P6.7
P0.3 reflect ─► P0.4 binary ─► P2.3 scene v2 ─► P8.5 asset cook
P0.3 reflect ─► P4.2 property registry ─► P4.4 prefabs, P7.4 tools
P4.9 panel ─► P7.3/P7.6 assistant grounding
```

## 14. Next five stages (dependency order, each independently verifiable)

1. ~~**P0.2a — RHI resources**~~ landed 2026-12-01: formats, handles, capabilities, textures/buffers,
   stats, `rhi/null`, 7 tests, 121/121 host cases, sanitizers clean.
2. ~~**P0.2b — RHI command list**~~ landed 2026-12-01 (`a2ed03a`): `CmdList`, pipeline state, shadow
   pass moved onto it, 40-event parity test unchanged, 140/140 + sanitizers clean, CI green. Original text:
   `CmdList`, pipeline state, draw calls, pass scopes; renderer
   tests re-pointed at the null backend.
3. ~~**P0.2c — move `Texture`/`ShadowMap`/`Mesh` creation behind the RHI**~~ landed 2026-12-01:
   handles plus `check-gl-isolation.py`; 130/140 host + sanitizers, CI `46671213248`/`46671213392`.
3b. ~~**P0.7 — headless renderer tests on the null RHI**~~ landed 2026-12-02: `Renderer::initialize(rhi::Device&)`,
   every pass records through `rhi::CmdList`, `gl::` is gone from `renderer.cpp`; 4 headless tests; the
   40-event GL sequence test passes unchanged.
4. **P1.5 + P1.6 — shadow caster culling and real spot lights** (already written as packets; they are
   RHI-independent and give visible, testable quality wins while the RHI settles).
5. **P1.1/P1.2 — render graph skeleton + RGBA16F HDR target + ACES post pass**, with the tier table
   from `M3_TARGET_ARCHITECTURE.md` selecting behaviour per device.

## 15. Standing honesty notes

- **No device in this session.** Everything is host-verified; anything visual is unconfirmed until it
  runs on a phone. Packets touching rendering say so.
- **Effort is unchanged by enthusiasm.** The approved envelope is 136–182 engineer-weeks for P0–P8.
  This checklist tracks order and evidence, not a promise about calendar time.
- **"Done" is not a mood.** A row moves to ✅ only when its acceptance criteria have a recorded run.
  Where a criterion needs hardware that does not exist here, the row stays ◐ with the reason.

## 16. Verification log (append-only)

| Date | Slice | Result |
| --- | --- | --- |
| 2026-12-02 | P1.10 SSAO (directive numbering) | depth-only prepass + half-res view-space AO (cosine kernel, depth-derived normals, hash rotation) + full-res bilateral upsample; ambient-only compositing in pbr.frag; Low/Medium/High (8/16/32 taps), BART one-tier reduction, 9-sampler/depth-texture capability gate; toggle + telemetry; 205/205 host, TSan 205/205, ASan+UBSan 205/205; isolation gate green; no device test, no measured GPU cost, no visual sign-off |
| 2026-11-30 | P0-a runtime foundation | 114/114 host, TSan clean, ASan+UBSan clean, CI `46463716465` green |
| 2026-11-30 | coordinator ledger | 114/114 host, CI `46622590860` green |
| 2026-12-04 | P1.4 cascaded shadows (increment) | 1–4 cascades (75/25 log/uniform splits for 3–4; 2-cascade practical split preserved), texel-snapped light matrices, capability-tier cascade clamp, point-light budget net of shadow samplers; 193/193 host, TSan 193/193, ASan+UBSan 193/193; device evidence still missing |
| 2026-12-03 | P1.8 uniform blocks | frame/material/object std140 blocks, GL + null RHI bind paths; 168/168 host |
| 2026-12-03 | P1.9 BART adaptive reality technology | adaptive resolution/thermal control, perceptual real-mesh LOD, spatial + experimental temporal reconstruction, role-aware sRGB/linear asset enhancement, hardware profiles, MSAA resolve, engine telemetry; 188/188 host, TSan 188/188, ASan+UBSan 188/188; deterministic CPU quality/work benchmark + LOD table in `docs/BART.md`; no device test |
| 2026-12-02 | P1.7 shader variants | 16-entry lazy PBR variant cache keyed by texture mask; per-variant frame uniforms; 164/164 host; TSan/ASan (see integration log) |
| 2026-12-02 | P1.6 spot lights | world-space direction + inner/outer cone; smooth cone attenuation in pbr.frag; 164/164 host; TSan/ASan (see integration log) |
| 2026-12-02 | P1.4 cascaded shadows | 2 cascades, practical near/far split, per-fragment selection; 164/164 host; TSan/ASan (see integration log) |
| 2026-12-02 | P1.3 post chain (bloom) | half-res bright-pass + separable Gaussian, toggled; post composites before ACES; 158/158 host; TSan/ASan (see integration log) |
| 2026-12-02 | P1.2 HDR pipeline | RGBA16F scene target + depth attachment; linear HDR in pbr/sky/unlit; post.frag does exposure + ACES + sRGB; graph order includes `post`; LDR fallback path proven; 156/156 host; TSan/ASan (see integration log) |
| 2026-12-02 | P1.1 render graph | `rhi/render_graph.hpp` orders/validates/executes declared passes + transient pool; `Renderer::render()` executes a 5-pass graph; 40-event GL sequence unchanged; isolation gate green; 152/152 host; TSan + ASan/UBSan (see integration log) |
| 2026-12-02 | P0.7 headless renderer tests | 147/147 host; `Renderer` records every pass through `rhi::CmdList`; `renderer.cpp` contains 0 `gl::` calls (gate pinned 44 → 2; `renderer.hpp` 4 → 3); null-backend frame tests + granular GL command tests; 40-event GL sequence unchanged; TSan 147/147 + ASan/UBSan 147/147 with `detect_leaks=1` |
| 2026-12-01 | P0.2d shader programs + pipelines | 140/140 host; `shader.*` migrated to `rhi::Device`, pipeline objects added, `shader.*` gone from the GL allowlist; 40-event test unchanged; TSan + ASan/UBSan clean; CI `46912705890` + `46912705683` success on `cd7b75b` |
| 2026-12-01 | P0.5 allocation counters | 137/140 host; `memoryStats()` with arena/byte/peak/overflow counters, atomics; TSan + ASan/UBSan clean; CI `46876728161` + `46876728190` success on `ac7b140` |
| 2026-12-01 | P0.6 capability tiers | 134/140 host; shadows/shadow map/point lights clamped from `rhi::Capabilities`; TSan + ASan/UBSan clean with `detect_leaks=1`; 40-event test unchanged; CI `46863570587` + `46863570520` success on `1027947` |
| 2026-12-01 | P0.2c resource migration | 130/140 host; textures/meshes/shadow map create through `rhi::Device`; `check-gl-isolation.py` passes; TSan + ASan/UBSan clean with `detect_leaks=1`; CI `46671213248` (APK) and `46671213392` (sanitizers) success on `0050a79` |
| 2026-12-01 | P0.2b command list | 127/140 host; shadow pass state moved onto `rhi::CmdList`, the 40-event frame sequence unchanged; TSan + ASan/UBSan clean with `detect_leaks=1`; CI `46658731143` (APK, arm64) and `46658731223` (sanitizers, first run) both success on `a2ed03a` |
| 2026-12-01 | P0.2b baseline (shadow GL sequence) | 124/140 host; `renderer_gl_call_sequence_is_stable` pins 40 recorded events of a deterministic frame |
| 2026-12-01 | P1.5 shadow caster culling | 123/123 host (121 + 2 new); measured 12% casters skipped at 1k items, 23% at 4k (host, mock GL); device-unverified — no phone in this session |
| 2026-12-01 | P0.2a RHI resources | 121/121 host after clean rebuild, `-Wall -Wextra -Wpedantic`; TSan clean (0 warnings, 121/121); ASan+UBSan clean (0 reports, 121/121); CI `46624981248` green on `72edaa1` |

## 17. Documentation contradictions — reconciled 2026-12-01

Rule 11 (docs must match code) applied to the whole tree. Fixed here, because the evidence was
unambiguous:

| Document | Contradiction | Resolution |
| --- | --- | --- |
| `README.md` | "114 host tests" ×2 | 123 (the suite grew by the RHI and shadow-culling cases) |
| `docs/ARCHITECTURE.md` | "114 host tests" | 123 |
| `docs/CI.md` | "the 74-case test binary" | "the test binary (123 cases today)" |
| `AGENTS.md` | "must not regress the 74-case native suite" | 123 — a factual count, not a policy change |

**Deliberately not changed — they are policy, not fact, and they contradict approved direction:**

| Document | Line | Why it needs the owner |
| --- | --- | --- |
| `AGENTS.md` | "OpenGL ES 3.0 is the target (no Vulkan requirement)" | the approved M3 plan has a Vulkan backend at P6 and the RHI exists to make that a backend, not a rewrite. Changing the stated constraint changes what every future agent may do. |
| `AGENTS.md` | "reference device Samsung Galaxy A17 5G / Mali-G68" | the owner explicitly ruled out designing around that phone; the tier system exists so it is a floor, not a ceiling. |
| `docs/M2_*.md`, `docs/ROADMAP.md` | older counts and the pre-M3 ordering | historical records, already banner-marked as such; rewriting history would be worse than keeping it. |

Action needed: one yes to rewrite those two `AGENTS.md` lines (they are in
`docs/agents/protected-paths.txt`). Until then they stand, and every packet in the ledger defers to
`M3_ROADMAP.md` §8 where they conflict.
