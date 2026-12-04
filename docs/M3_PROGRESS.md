# M3 progress — P0-a: runtime foundation (landed)

Living record of what M3 has actually shipped, with the numbers that were measured and the things
that are *not* done. The plan lives in [M3_ROADMAP.md](M3_ROADMAP.md); the reasoning behind this
slice is [ADR 0005](adr/0005-core-runtime-foundation.md).

Last updated: 2026-12-02. P0-a (runtime foundation) and all of P0-b (RHI resources, command lists, resource migration, shader programs/pipelines) plus P0.5/P0.6/P0.7 are landed, P1.1–P1.9 (HDR, post chain, CSM, variants, uniform blocks, BART) and P1.10 (SSAO, directive numbering) are landed host-verified. P0.3 (reflection) and P0.4 (binary serialization) remain unfinished.

## 1. What is in the engine now

| Area | Change | Files |
| --- | --- | --- |
| Frame memory | `Arena`: bump allocator, alignment ≤ 256, overflow accounting, `create<T>()`, storage retained across `reset()` | `core/memory.{hpp,cpp}` |
| Parallelism | `JobSystem`: `max(1, hw−1)` workers capped at 16, deterministic `parallelFor(count, grain, fn)`, nested dispatch runs inline, graceful degradation when a thread cannot start | `core/jobs.{hpp,cpp}` |
| Timing | `Profiler` + `BURHAN_PROFILE("name")`: per-thread slot arrays, merge on `endFrame()`, sorted samples, frame milliseconds; disabled ⇒ empty | `core/profile.{hpp,cpp}` |
| Renderer | precomputed visibility mask (parallel above 256 draws, grain 128, buffer reused across frames) shared by the opaque pass; zone names `cull` / `shadow` / `opaque` / `overlay`; shadow pass now honours `DrawItem::castShadow`; light list is a `std::span`, so callers keep the storage | `rendering/renderer.{hpp,cpp}` |
| Engine | owns the pool (`Engine::jobs()`) and a 64 KB frame arena, brackets frames with `beginFrame`/`endFrame`, zones `sim` / `collect` / `render`; `statsJson()` gained `cpu.frameMs`, `cpu.zones[]`, `jobs{}`, `lights{point,max,arenaOverflows}` | `runtime/engine.{hpp,cpp}` |
| Editor bridge | one frame = one profiler frame; zones `update` and `command` | `editor_bridge/editor_session.cpp` |
| Scene | `Scene::worldMatrix` walks the parent chain with one inline 64-entry array instead of allocating per call | `scene/scene.cpp` |

Public behaviour is unchanged: same visuals, same commands, same JSON shapes plus additive fields.

## 2. Verification (all run, nothing assumed)

| Check | Result |
| --- | --- |
| Host suite, full clean rebuild, `-Wall -Wextra -Wpedantic` | **114 cases, 0 failures** (was 102) |
| ThreadSanitizer (`-fsanitize=thread`) | **clean** — 0 warnings, 114/114 |
| AddressSanitizer + UndefinedBehaviorSanitizer | **clean** — 0 reports, 114/114 (final state) |
| Native suite stability | 3 consecutive runs, 113/113 each; final state 114/114 |
| CI run [46463716465](https://github.com/madarauchihaisop53-beep/Burhan-engine/actions/runs/46463716465) | **success** on `cc5707b` — arm64 build, host suite, APK `13,517,233 B`, sha256 `c25f184f…fd14a` |
| Android/device | **not run in this session** (no device, no NDK here) — CI compiles arm64 and builds the APK |

The TSan run earned its keep: it found a use-after-scope in `JobSystem::parallelFor` (a worker could
still read the caller's `Dispatch` after `parallelFor` returned). The protocol that fixes it is
described in ADR 0005 and is covered by the nested-dispatch test.

New test cases (`tests/test_core.cpp`, plus one in `tests/test_renderer.cpp`):

- `arena_aligns_allocations_and_tracks_usage`, `arena_reset_reuses_storage_and_reports_overflow`,
  `arena_create_constructs_objects_in_place`, `arena_allocate_array_constructs_contiguous_items`
- `jobs_parallel_for_covers_every_index_once`, `jobs_parallel_for_is_deterministic`,
  `jobs_nested_parallel_for_runs_inline_without_deadlock`,
  `jobs_parallel_for_beats_serial_on_multiple_cores`
- `profiler_nests_zones_and_merges_worker_threads`, `profiler_disabled_records_nothing`
- `engine_frame_reports_profile_zones_and_job_workers`
- `renderer_parallel_culling_matches_serial_and_honours_cast_shadow`

## 3. Measured numbers (host, x86-64, 2 hardware threads ⇒ 1 worker)

These are host measurements on a 2-thread sandbox, not phone numbers. They are useful for trends and
for the ratio between passes; per-thread throughput on an A17 is roughly 2–3× lower.

**Cull parallel vs serial** (`/tmp/bench3`, best of 8 frames, mock GL so GPU time is excluded):

| Draws | serial | with pool | ratio |
| --- | --- | --- | --- |
| 1,000 | 0.45 ms | 0.48 ms | 0.94× (below the 256-draw gate, stays serial) |
| 4,000 | 1.80 ms | 1.78 ms | 1.01× |
| 10,000 | 3.74 ms | 3.63 ms | 1.03× |
| 20,000 | 6.16 ms | 5.74 ms | 1.07× |

Run-to-run variance on this shared host is roughly ±5%; only the trend and the ratio are worth reading.

Honest reading: with a single worker there is almost nothing to win, and the frame is not cull-bound.
The pool earns its keep on cores 3–4 and on the heavier per-item work that arrives later (skinning,
caster culling, animation), not on frustum tests alone.

**Where a frame actually goes** (median of 20 frames, 1280×720, mock GL, profiler on):

| Scene | frame | `collect` | `opaque` | `shadow` | `cull` | dispatch |
| --- | --- | --- | --- | --- | --- | --- |
| 1,000 draws | 0.67 ms | 0.67 ms | 0.41 ms | 0.034 ms | 0.062 ms | 1 × 8 chunks |
| 4,000 draws | 2.17 ms | 2.17 ms | 1.06 ms | 0.137 ms | 0.174 ms | 1 × 32 chunks |

The useful conclusion is what the profiler says out loud: **traversal/submission is about half the
CPU frame, culling is ~5%.** So the next CPU-side win is the draw-list and transform path (arena +
cached world matrices + batching, P2), not more culling parallelism. This is exactly the kind of
statement the previous code could not make, because nothing measured it.

## 4. What is deliberately not done

- ~~**No RHI.**~~ **Resolved for resources and state on 2026-12-01.** `rhi::Device` owns textures and
  buffers; `rhi::CmdList` carries the shadow pass's pipeline state. What remains is resource *creation*
  inside `rendering/` (GpuTexture/ShadowMap/GpuMesh still own GL handles) and the shader/uniform path.
  The rest of this bullet is kept for history only:
- **Old note.** `Renderer` used to call `GlApi` directly; `rhi/` did not exist. P0-b required its own
  approval (see roadmap §8).
- No dependency graph, work stealing or fibers in the pool.
- No allocation counters/tagged budgets. The arena has exactly one production user today — the
  per-frame point-light staging in `Engine::renderFrame` (reported as `stats.lights`); the draw list
  and the culling mask still use their own reused vectors.
- No Tracy bridge, no profiler UI — the JSON from `statsJson()` is the data source the editor panel
  will read in P7.
- Shadow pass still draws every caster inside the light's view (no light-frustum culling); spot lights
  still render as point lights; transparency, IBL, MSAA, HDR targets: unchanged (P1).
- The 256-draw threshold and grain 128 are first guesses from measurement, to be re-tuned on device.

## 4b. P0.2a — RHI resource layer (landed 2026-12-01)

`rhi/` now exists — the first piece of the rendering abstraction (ADR 0002, now **accepted** under the
owner's P0–P8 directive). No renderer behaviour changed: this slice is the contract plus two backends.

| Piece | Files | Evidence |
| --- | --- | --- |
| Format table with an `available` flag and a reason | `rhi/rhi.cpp` | `rhi_format_table_is_self_consistent_and_honest` — `Rgba16f` is *unavailable* on purpose |
| Generation-checked handles | `rhi/detail/resource_table.hpp` | `rhi_handles_are_generation_checked` — a destroyed handle never aliases a reused slot |
| Shared validation | `rhi.cpp` | `rhi_rejects_invalid_descriptions_with_a_reason` — extent, format, max size, mip chain, depth uploads |
| GL backend over `GlApi` | `rhi/gl_device.{hpp,cpp}` | `rhi_gl_backend_asks_the_driver_for_the_right_calls` — asserts `GL_SRGB8_ALPHA8`, `BufferData` size, `BufferSubData`, `Finish` |
| Null (recording) backend | `rhi/null_device.{hpp,cpp}` | `rhi_null_device_accounts_for_resources` — bytes, uploads, refusals |
| Failure behaviour | both backends | incomplete GL table names the missing entry point instead of crashing |

Verification: **121 host cases, 0 failures** after a clean rebuild with `-Wall -Wextra -Wpedantic`;
ThreadSanitizer clean (0 warnings); ASan+UBSan clean (0 reports); CI run `46624981248` green on
`72edaa1` (arm64 build + APK). Delivered later: command lists (P0.2b, `a2ed03a`). Not in this slice: passes/pipelines, mip generation, and the renderer
migration — those are P0.2b/P0.2c, listed in the master checklist.

Honest gaps introduced by the slice: `Scene`/`Texture`/`Mesh`/`ShadowMap` still call GL directly, so
"no `gl::` outside `rhi/gl`" is **not** yet true and is not claimed.

## 4c. P1.5 — shadow caster culling (landed 2026-12-01)

The shadow pass used to draw every caster in the scene, and the light box was fitted to *all* of
them — a box covering casters kilometres away spends its texels on nothing and makes culling
impossible by construction. Both halves are fixed:

- the light box is fitted to the **camera-visible** set (falling back to the whole scene when nothing
  is visible), so shadow texels follow the image;
- `drawShadowPass` tests each caster's world AABB against the fitted light frustum and skips it,
  reporting `RenderStats::shadowCulled`.

Measured on the host (mock GL, so this is geometry submission, not GPU time):

| Items | drawn | shadow casters drawn | casters culled | skipped |
| --- | --- | --- | --- | --- |
| 1,000 | 438 | 882 | 118 | 12% |
| 4,000 | 1,328 | 3,099 | 901 | 23% |

Trade-off, stated because it is real and unverified on a device: an occluder just outside the camera
frustum can no longer cast into the visible area. Cascaded shadow maps (P1.4) are the proper fix; the
`frustumCulling` flag restores the previous behaviour exactly, and a test pins that.

## 5. Next step

P0-b (RHI + render-graph skeleton + `rhi/null` mock + moving the existing passes behind it) is
designed in [ADR 0002](adr/0002-render-hardware-interface.md) and blocked on approval. If approved, it
lands as its own sequence of commits with the 114 cases staying green and no visual change.

## 4d. P0.2b — command lists (landed 2026-12-01, `a2ed03a`)

`rhi::CmdList` + `rhi::PipelineState`, with `GlCmdList` issuing the calls and `NullCmdList` counting them.
The shadow pass now declares one pipeline state (depth test + write, `Less`, no blend, front-face
culling, polygon offset 1.5/3.0), clears depth and ends the pass through the command list; the `gl::`
state calls left that function.

**Parity is measured, not asserted.** `renderer_gl_call_sequence_is_stable` pins the 40-event GL
sequence of a deterministic frame and was captured *before* the migration; it passes **unchanged**
after it. It caught two real mistakes during the wiring (`GlApi` lives in `burhan`, and the
depth-compare constants were incomplete).

No redundant-state elimination, deliberately: dedup changes the emitted sequence, so it belongs to the
render graph where it can be measured.

Evidence: host 127/127 after a clean rebuild; ThreadSanitizer 127/127 with 0 warnings; ASan+UBSan
127/127 with 0 reports and `detect_leaks=1`; CI `46658731143` (arm64 + APK) and `46658731223`
(sanitizer workflow, first run) both success on `a2ed03a`.

**Still open:** `GpuTexture`, `ShadowMap` and `GpuMesh` create and own GL objects directly — that is
P0.2c, and it is what the `gl::`-free gate depends on.

## 4e. P0.2c — resource migration (landed 2026-12-01)

`GpuTexture`, `GpuMesh` and `ShadowMap` no longer own GL objects. They hold `rhi` handles and a device
pointer; creation and destruction go through `rhi::Device`. The RHI gained what the call sites actually
needed, no more: sampler/compare state on `TextureDesc`, depth framebuffers with a completeness check,
vertex arrays with a declared attribute layout, and `bindFramebuffer` / `bindTexture` / `drawIndexed` on
`CmdList`.

**Rendering behaviour is unchanged, and that is measured:** `renderer_gl_call_sequence_is_stable` — the
40-event frame sequence captured before P0.2b — still passes untouched through both migrations.

The gate (`scripts/check-gl-isolation.py`, wired into the sanitizer workflow) fails on GL ownership
calls outside `rhi/`, on any `gl::`/`GlApi` in the three migrated systems, and on any new file entering
the pinned inventory. **Stated exception:** shader program objects in `shader.cpp` remain outside the
RHI until the P1.1 pipeline work; they are pinned by file and count.

Evidence: 130/130 host after a clean rebuild; ThreadSanitizer 130/130 with 0 warnings; ASan+UBSan
130/130 with 0 reports and `detect_leaks=1`; `check-gl-isolation.py` passes; CI `46671213248`
(arm64 + APK) and `46671213392` (sanitizers, gate included) both success on `0050a79`.

Two real bugs were found and fixed on the way: the null backend accepted a colour texture as a depth
attachment (now rejected identically to the GL backend), and two tests handed the asset database a
device that died before the engine's cached meshes — a lifetime bug the old `destroy(gl)` signature had
been hiding.

## 4f. P0.6 — capability tiers (landed 2026-12-01)

`rhi::Capabilities` was collected and never read. `rendering/capability_tier.*` now maps it onto
`RenderSettings`: shadows are disabled when the device reports no depth textures, the shadow map is
clamped to the device's maximum texture size, and point lights are clamped to the sampler budget with
the four material samplers reserved. It never raises a requested value, it records exactly what it
changed, and `Renderer::initialize` logs the clamp instead of rendering differently in silence.

Evidence: 134/134 host on a clean rebuild; TSan 134/134 with 0 warnings; ASan+UBSan 134/134 with 0
reports and `detect_leaks=1`; isolation gate green; CI `46863570587` (arm64 + APK) and
`46863570520` (sanitizers) success on `1027947`. The 40-event frame-sequence test is untouched and
still passing — with the mock device's capabilities no clamp fires, which is itself the check that a
capable device is left alone.

## 4g. P0.5 — allocation counters (landed 2026-12-01)

`core/memory.*` now exposes `memoryStats()`: live arenas, reserved capacity, live bytes, peak bytes,
allocation/reset/overflow counts. Counters are atomics updated by the allocator itself, so they cannot
drift from what happened; the peak is raised with a CAS loop so concurrent arenas are safe.

Three tests: allocation and reset accounting (bytes return, peak is kept), overflow counting that costs
nothing, and aggregation across arenas with `resetMemoryPeaks()`. The aggregation test asserts on
monotonic totals only — an absolute live-bytes assertion raced with worker threads from earlier tests,
and weakening the *test* would have hidden that it was the assertion that was wrong, not the counters.

Evidence: 137/137 host, TSan 137/137 with 0 warnings, ASan+UBSan 137/137 with 0 reports and
`detect_leaks=1`; CI `46876728161` and `46876728190` success on `ac7b140`.

## 4h. P0.2d — shader programs and pipeline objects (landed 2026-12-01)

`rendering/shader.cpp` no longer creates GPU objects: it is a handle plus typed uniform helpers over
`rhi::Device`. `ShaderProgramDesc` + `ShaderHandle` + one tagged `UniformValue` (nine virtuals would grow
with every uniform kind) and `PipelineDesc`/`PipelineHandle` + `CmdList::bindPipeline`.

`bindPipeline` applies state **then** `UseProgram` — the order the shadow pass has always used — so the
40-event frame-sequence regression test passes unchanged through a third migration.

The null backend is a validation backend: it rejects empty sources, stale programs, uniforms on a dead
handle and pipelines over a dead shader, exactly as the GL backend refuses them.

Gate: `shader.cpp` and `shader.hpp` have left the permitted direct-GL inventory entirely.

Evidence: 140/140 host, TSan 140/140 with 0 warnings, ASan+UBSan 140/140 with 0 reports and
`detect_leaks=1`, isolation gate green; CI `46912705890` (arm64 + APK) and `46912705683`
(sanitizers) success on `cd7b75b`.

## 4i. P0.7 — renderer tests on the null RHI backend (landed 2026-12-02)

`Renderer` no longer calls GL at all. Every pass — sky, shadow, opaque, grid, overlay, frame
prologue/epilogue — records through `rhi::CmdList`; the 35 direct `gl::` call sites measured on
2026-12-01 are gone from `renderer.cpp`, and the isolation gate's pin for that file fell from 44 to
the 2 references of the `GlApi` compatibility overload, and `renderer.hpp`'s pin fell from 4 to 3. The gate itself gained the check its
docstring already promised: a pinned file that *grows* its GL references now fails (verified by
planting one).

The only new RHI concepts the migration needed were the ones the work list predicted: blend factors
(so the overlay passes' `SrcAlpha`/`OneMinusSrcAlpha` is expressible) and granular state setters on
`CmdList` (`setClearColor`, `setDepthTest`, `setDepthWrite`, `setDepthCompare`, `setBlendEnabled`,
`setBlendFactors`, `setCullEnabled`, `setCullMode`, `setPolygonOffset`, `setFrontFace`, `setScissor`,
`bindVertexArray`). `setPipeline` remains the complete-state path a P1.1 pipeline object will own;
the granular setters exist so the migration could be proven call-for-call, and the 40-event
`renderer_gl_call_sequence_is_stable` test passes **unchanged** through it — the parity proof that
the renderer change is a refactor, not a rendering change.

`Renderer::initialize(rhi::Device&, …)` is the backend-independent entry point; the existing
`initialize(const GlApi&, …)` builds and owns a `GlDevice` and delegates. Entry-point completeness
moved from `Renderer::initialize` into `GlDevice::initialize`, which is where a GL-only concept
belongs (test: `gl_device_rejects_an_incomplete_entry_point_table`). `deviceInfo()` is filled from
`rhi::Capabilities`.

Four headless renderer tests run whole frames over `rhi::NullDevice` with no function table at all:
`renderer_runs_a_full_frame_on_the_null_backend` (pass order, framebuffer/clear/viewport counts,
draw counts, sampler units, blend factors), `renderer_null_backend_culls_and_counts_draws_without_a_context`,
`renderer_null_backend_honours_disabling_shadows`, and
`renderer_null_backend_applies_the_capability_clamp`. Two more pin the new RHI surface
(`cmd_list_gl_granular_state_matches_the_calls_it_replaces`,
`cmd_list_pipeline_state_comparison_covers_blend_factors`).

**A real latent bug the migration exposed:** the shadow map was bound with `glActiveTexture(GL_TEXTURE0 + 4)`
followed by `CmdList::bindTexture(3, …)`, which itself activates its unit — so the depth texture was
bound on **unit 3**, the slot `uMetalRoughTex` samples, while `uShadowTex` was set to 4. The direct
`gl::` call had become dead weight that made the bug invisible. It is now `bindTexture(4, …)` on both
backends; the headless test asserts unit 4 is the last texture unit bound. **This changes rendering
on device** (shadows were previously sampled from whatever was on unit 4, i.e. nothing), so visual
shadow correctness is unverified here — no device in this session.

Evidence: 147/147 host after a clean rebuild; TSan 147/147 with 0 warnings; ASan+UBSan 147/147 with
0 reports and `detect_leaks=1`; `check-gl-isolation.py` green and proven to fail on a planted
regression; 40-event parity test unchanged. Device-unverified: no phone/GPU in this session.

## 4j. P1.1 — render graph (landed 2026-12-02)

`rhi/render_graph.hpp` (header-only, so the protected Android source list is untouched): passes
declare `read`/`write` on named resources; `compile()` validates names, rejects duplicate resources,
duplicate passes and cycles, and produces a stable topological order; `execute()` runs it. The
transient pool returns the same texture handle for a repeated (format, extent), so a graph rebuilt
every frame does not churn GPU allocations.

Ordering semantics are data-flow, not declaration order: a read resolves to the nearest preceding
writer, and a read declared *before* its writer still resolves to that writer (this frame's value).
A resource with no writer is imported/constant and adds no edge. Write-after-write keeps declaration
order. Ties break by declaration index, so the order is deterministic — which is what makes a frame
testable at all.

`Renderer::render()` no longer hard-codes pass order: `buildFrameGraph()` declares
`sky → shadow.directional → opaque → grid → overlay` and their resource dependencies once, and
`render()` updates per-frame inputs (camera, sun, light matrix, visible set, stats) and executes.
The frame prologue (default framebuffer, clear, front face, cull) stays outside the graph until the
HDR target (P1.2) turns it into a final blit.

**The 40-event `renderer_gl_call_sequence_is_stable` test passes unchanged**: the compiled graph
reproduces the historical frame order exactly, so this is a structural refactor, not a rendering
change. Introspection: `renderer.frameGraph().order()`.

Honest scope, also in the header: the graph orders and executes, but passes still bind their own
targets (automatic target binding arrives with P1.2's HDR target), there is no pass culling (every
declared pass has a side effect the frame needs), and there are no barriers because GL ES 3.0 has
nothing to express there — that part belongs to `rhi/vk` in P6.

Tests: `render_graph_orders_passes_by_declared_dependencies`,
`render_graph_rejects_cycles_unknown_resources_and_duplicate_names`,
`render_graph_transient_pool_reuses_matching_targets`,
`render_graph_preserves_declaration_order_for_independent_passes`,
`renderer_declares_its_frame_as_a_render_graph`.

Evidence: 152/152 host after a clean rebuild; TSan and ASan/UBSan runs recorded in the integration
log; isolation gate green; 40-event test unchanged.

## 4k. P1.2 — HDR scene target + ACES post pass (landed 2026-12-02)
The frame no longer renders directly into the swapchain. `Renderer` creates an `Rgba16f` colour
target plus a `Depth24` target and a framebuffer, the scene passes render linear HDR into it, and a
new `post` pass samples it and performs the display transform (exposure, ACES filmic fit, sRGB
encode). `pbr.frag`, `sky.frag` and `unlit.frag` now write linear values; the old per-shader tone
map/encode is kept only for the LDR fallback path.

RHI changes are capability-gated and backward compatible:
- `Format::Rgba16f` is available; `Capabilities::hdrColor` lets a device refuse it.
- `FramebufferDesc` accepts color and/or depth; wrong attachment types are rejected by both backends.
- `Renderer` falls back to the previous direct-to-screen pipeline if the HDR target cannot be
  created, so the renderer still works on devices without renderable half-float colour.

Acceptance: 156 host cases, 0 failures; post-pass content test; HDR and LDR-fallback renderer tests;
color/depth framebuffer test; the GL sequence test gains exactly the six post-pass events; isolation
gate green.
Evidence: TSan 156/156 on rerun (one timing-test flake under concurrent build load, no TSan
warning), ASan+UBSan+LSan 156/156. No device test.

P1.1 evidence, for reference: 152/152 host after a clean rebuild; TSan and ASan/UBSan runs recorded
in the integration log; isolation gate green; 40-event test unchanged.

## 4l. P1.3 — post chain: bloom + exposure (landed 2026-12-02)
Bloom is a graph pass in the HDR chain. `bloom.frag` runs a bright-pass extraction (soft-knee
threshold in luminance) and a separable 9-tap Gaussian at half resolution, ping-ponging between two
RGBA16F targets. `post.frag` adds the bloom before exposure and the ACES fit. `RenderSettings` has
`bloomEnabled`, `bloomThreshold` and `bloomStrength`; the pass stays declared in the graph and does
no work when disabled, so toggling an effect does not recompile the frame graph.

Acceptance: 158 host cases, 0 failures; the bloom toggle changes the draw count by exactly the
extract + two blur taps; graph order is sky → shadow → opaque → grid → overlay → bloom → post;
isolation gate green.
Evidence: TSan and ASan/UBSan (see integration log). No device test.

P1.2 evidence, for reference: 156/156 host; TSan 156/156 on rerun (timing flake under concurrent
load, no TSan warning); ASan+UBSan+LSan 156/156. No device test.

## 4m. P1.4 — cascaded shadow maps (landed 2026-12-02)
`ShadowMap shadowMap_[2]` replaces the single map. A practical split divides view depth into a
near slice and the remainder; each cascade gets a rotation-stable bounding sphere in light space
(far cascade also grows over the visible scene bounds as a safety net). The PBR shader picks the
near or far cascade per fragment from `dot(worldPos - cameraPos, cameraForward)` against
`uShadowSplit`, so cascade selection is view-depth based rather than radial.

`RenderSettings::shadowCascades` (default 2) clamps to `kMaxShadowCascades`; setting 1 restores a
single-map frame. Missing shadow maps are created lazily, so a settings change does not require
reinitialization.

Acceptance: 161 host cases, 0 failures; two-cascade and one-cascade renderer tests; near/far
selection shader test; GL parity sequence updated with the second cascade's shadow pass.
Evidence: TSan/ASan (see integration log). No device test.

P1.3 evidence, for reference: 158/158 host; TSan 158/158 on rerun (timing flake under concurrent
load, no TSan warning); ASan+UBSan+LSan 158/158. No device test.

## 4n. P1.6 — spot lights (landed 2026-12-02)
`LightType::Spot` no longer renders as a point light. `PointLight` carries a direction and
inner/outer cone angles; `Engine` stages the world-space direction from the entity transform and
derives a 20-degree soft core from the serialized outer angle. `pbr.frag` applies a smooth cone
factor on top of the existing windowed inverse-square range attenuation. A point light is the
same code path with cos(outer) = -1, so the cone is 1 everywhere and behaviour is unchanged.

Acceptance: 163 host cases, 0 failures; `pbr_shader_applies_a_spot_cone` and
`renderer_stages_spot_direction_and_cone`; isolation gate green.
Evidence: TSan/ASan (see integration log). No device test.

P1.4 evidence, for reference: 161/161 host at landing; 193/193 after the 2026-12-03 increment (see §4p). No device test.

## 4o. P1.7 — PBR shader variants (landed 2026-12-02)
`pbr.frag` now uses `HAS_BASE_COLOR_TEX`, `HAS_NORMAL_TEX`, `HAS_METAL_ROUGH_TEX` and
`HAS_EMISSIVE_TEX` compile-time masks. `Renderer` keeps a 16-entry variant cache keyed by the
material's texture-presence mask, compiles a program lazily the first time a combination is drawn,
and reuses it on later frames. The opaque pass applies frame uniforms to the active variant, so
the variant switch is correct without duplicating frame state across a base program.

`RenderStats::shaderVariants` reports how many variants are live, which is what the test asserts:
two materials with different texture masks produce two variants, and a second frame does not
compile more.

Acceptance: 164 host cases, 0 failures; `renderer_compiles_one_pbr_variant_per_texture_combination`;
isolation gate green.
Evidence: TSan/ASan (see integration log). No device test.

P1.6 evidence, for reference: 163/163 host; TSan/ASan (see integration log). No device test.

## P1.8 uniform blocks

`FrameBlock` (camera position/forward, sun direction/colour/intensity, sky/ground/ambient/exposure)
is 112 bytes and uploaded once per frame. `MaterialBlock` (base colour, emissive, metallic,
roughness, opacity) is 48 bytes per draw, and `ObjectBlock` (model plus a padded normal matrix) is
128 bytes per draw. All three are std140, binding points 0/1/2, and the shader declares them as
`layout(std140) uniform` blocks so the CPU arrays and the GPU layout cannot drift.

The RHI gained `bindUniformBuffer` and `bindUniformBlock` on both device and command list. The GL
backend maps them to `glBindBufferBase`/`glBindBufferRange`/`glGetUniformBlockIndex`/
`glUniformBlockBinding`; the null backend validates buffer ranges and reports the block bindings.
`Renderer` creates the three buffers at init, binds block indices once per program (including lazy
PBR variants), updates frame state once, and updates material/object blocks per draw.

Stats: `uniformBlockUploads == 1` per frame, `materialBlockUploads` and `objectBlockUploads` count
per-draw updates. The GL uniform table is still used for everything outside the blocks (shadow
matrices, light arrays, sampler units), which is intentional: those are the next candidates.

Acceptance: 168 host cases, 0 failures; block tests in `test_rhi.cpp` and `test_renderer.cpp`;
isolation gate green; TSan/ASan in verification log. No device test.

## 4p. P1.4 — four cascades and texel snapping (landed 2026-12-03)
`kMaxShadowCascades` is now 4. `RenderSettings::shadowCascades` (default 2) still requests 1–4; the
capability tier clamps the request to the device sampler budget (material samplers 0–3 are fixed;
units 4–7 are the shadow cascades) and records the clamp in `CapabilityClamp`
(`shadowCascadesFrom`/`shadowCascadesTo`). Six texture units clamp a 4-cascade request to 2
cascades (and the point-light budget to 0); sixteen units keep 4 cascades and 8 point lights. The
active shadow samplers are also deducted from the point-light budget, so a 4-cascade request can
never silently over-subscribe a small device.

Split scheme: two cascades keep the original practical split
(`near + range * shadowCascadeSplit`, the 2026-12-02 image is unchanged). Three and four cascades
blend 75% logarithmic (`nearZ * (farZ / nearZ)^p`) with 25% uniform (`nearZ + range * p`) at each
slice boundary — logarithmic keeps resolution near the camera where contact detail lives, the
uniform term protects the far slices. `shadowCascadeSplit` is retained only for the 2-cascade path.

`ShadowMap::lightMatrix` gained an optional `snapResolution`: the light-view translation is
snapped to whole shadow-map texels before the matrix is returned, so the projected texel grid no
longer drifts sub-texel as the camera translates (classic shadow crawl). The renderer requests
snapping at `settings_.shadowMapSize`; `snapResolution = 0` keeps the unsnapped path. This snaps
the view translation only — a slice sphere that grows continuously still rescales the grid, so the
increment reduces translation-induced sub-texel drift; it does not re-quantise the projection scale.
No device shimmer was measured.

The opaque pass binds cascades on sampler units 4–7 (`uShadowTex` … `uShadowTex3`), uploads
`uShadowCascadeCount`, `uShadowSplit`/`uShadowSplit1`/`uShadowSplit2`, the four light matrices
(dummy-filled from cascade 0 when a cascade is absent) and reports `stats.shadowCascades`
(0 when shadows are off). `pbr.frag` picks the cascade per fragment from view depth against the
three split uniforms; single-cascade devices clamp to cascade 0 cleanly.

Acceptance: 193 host cases, 0 failures (was 190); new tests cover the capability clamp (6 units →
2 cascades / 0 point lights; 16 units → 4 cascades / 8 point lights), the four-cascade render path,
and light-matrix texel-snap stability (x/y/w rows stable under camera translation; snapped vs
unsnapped projections differ for an off-center box). GL isolation gate green. No device test;
anocost/peter-panning still unverified. Sanitizer runs: see the verification log and integration
log.

## 4q. P1.10 — screen-space ambient occlusion (landed 2026-12-02)

A real SSAO subsystem, not a placeholder: a depth-only prepass re-submits the visible/LOD-filtered
opaque set into a depth-only framebuffer over the scene depth texture (no colour attachment exists,
so no colour can be written); `ssao.frag` reconstructs view-space positions from the resolved depth
(`uInvProjection`), derives view-space normals from screen-space derivatives, and evaluates a
cosine-weighted hemisphere kernel (deterministic, fixed-seed, z ≥ 0, progressive spacing) with one
hashed in-plane rotation per AO texel and a range-weighted depth compare; the AO field is rendered
at half scene resolution (`Rgba16f`, `Rgba8Unorm` fallback) and bilaterally upsampled to full scene
resolution by `ssao_blur.frag` (5×5 Gaussian × view-space depth weight). `pbr.frag` multiplies the
filtered AO into the ambient term only (diffuse + specular IBL approximation) on sampler unit 8;
direct sun, point lights and emissive are never occluded.

Scalable by construction: `ssaoQuality` 0 = auto (resolved at draw time from the sampler budget —
9–11 units → Low, 12–15 → Medium, 16+ → High; unreported units → High), 1 = Low (8 taps), 2 = Medium
(16), 3 = High (32). Quality is a draw-time uniform; changing it never rebuilds targets or programs.
BART's adaptive core can reduce SSAO by exactly one tier under pressure (thermal Critical or scale
< 0.65, `reducedSsao`), never below Low, never above the request; `stats.ssaoReducedByBart` reports
when it engaged. Capability gate: no depth textures or ≤ 8 sampler units ⇒ SSAO disabled with a tier
note and the AO unit deducted from the point-light budget; no HDR target ⇒ passes absent from the
graph and the frame renders exactly as before P1.10.

Acceptance: 205 host cases, 0 failures (was 193; +4 renderer-integration incl. toggle/order/quality
fallback tests, +8 SSAO unit cases); TSan 205/205; ASan+UBSan 205/205; GL isolation gate green; the
stable GL call sequence is deliberately extended with the three AO passes and restored to the
pre-P1.10 order when SSAO is disabled (test-asserted); frame graph introspection is test-asserted at
10 passes (SSAO on) and 7 (off); kernel table determinism, hemispheric distribution, progressive
spacing and quadrant coverage are test-asserted; shaders are packaged in the APK (16 files incl.
`ssao.frag`, `ssao_blur.frag`).

Honesty box: no GPU cost measured, no device run, no visual sign-off. The pass list (one depth-only
geometry re-submit, one half-res full-screen pass of 8/16/32 taps, one full-res 5×5 blur) is the
cost model, not a measurement. A17 device checklist lives in [SSAO.md](SSAO.md) §7. The directive's
P1.10 is SSAO; the roadmap's own P1.10 (IBL) remains ✲ unstarted, and the checklist's P3.1 moves to
◐ (implementation + tier toggle done; measured cost pending device runs). MSAA+SSAO double geometry
submission and derivative-normal faceting are documented in [SSAO.md](SSAO.md) §6.
