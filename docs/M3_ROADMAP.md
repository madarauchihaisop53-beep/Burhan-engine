# M3 roadmap — from a good mobile engine to a general-purpose one

Phased plan to reach the architecture in [M3_TARGET_ARCHITECTURE.md](M3_TARGET_ARCHITECTURE.md),
starting from the measured state in [M3_ASSESSMENT.md](M3_ASSESSMENT.md).

> **Status (2026-12-03).** P0-a and the P0.2 RHI are landed and verified. P1.1–P1.8 are complete
> (graph, HDR, bloom, cascades, spot lights, variants, uniform blocks). **P1.9 is now BART — BURHAN
> ADAPTIVE REALITY TECHNOLOGY** (adaptive rendering, perceptual detail, spatial/temporal
> reconstruction, asset enhancement and hardware-aware optimisation), which also absorbs the former
> MSAA+sRGB packet as a subphase. P1.9 is host-verified; device evidence remains outstanding.

## 1. Honest framing

"Unity-class" is not a 12-month target, and any roadmap that claims otherwise is lying to you.
Unity is roughly 20 years of work by hundreds of engineers. What **is** achievable, and what this
roadmap targets, is a **credible mid-tier engine**: a real renderer with an HDR pipeline, scalable
worlds, a real asset pipeline, an editor that scales past toy scenes, physics/animation/audio/nav,
a Vulkan backend and a desktop platform — the engine you could actually ship a commercial indie game
on, and grow from there.

| Scope | Effort (engineer-weeks, EW) | Solo + agents | 3 engineers |
| --- | --- | --- | --- |
| P0–P3 (foundation + renderer + world + editor core) | 52–68 EW | ~20–26 months | ~5–6 months |
| P4–P6 (assets + simulation + Vulkan/desktop) | 52–70 EW | ~20–26 months | ~5–6 months |
| P7–P8 (AI depth, tooling, advanced graphics) | 32–44 EW | ~12–16 months | ~3–4 months |
| P9 (networking, more platforms, authoring suites) | 30–50 EW | 12–18 months | ~3–4 months |
| **Total to the end of P8** | **136–182 EW** | **~4–5 years** | **~13–17 months** |

Assumptions: one EW ≈ one focused week of a senior engine engineer, agent assistance included
(agents accelerate implementation, tests and docs; they do not remove design or device-verification
cost). Calendar numbers include integration, review and CI time, not holidays. If the team is you
plus agent assistance, read the solo column; it is the realistic one.

## 2. Sequencing rules

1. **Foundation before features.** No new render feature lands before the RHI and render graph
   exist; otherwise it is written twice.
2. **Every phase is a vertical slice.** At the end of each phase the app builds, the A17 runs it at
   Tier 0, the APK is published, and the docs say what is verified.
3. **Strangler pattern, never big bang.** New systems land behind interfaces with the old path
   alive until parity tests pass. `Scene`, `Renderer::render`, and the command bus keep their public
   shapes throughout.
4. **Tests come with the code**, including a regression test for every bug a phase touches.
5. **Device verification is a checklist, not a claim.** Each phase ships a short A17 checklist.
6. **A failed gate stops the phase**, and reports the failure — the M2 asset audit is the model.

7. **Graphics first (owner decision).** P0 and P1 — and the high-end rendering work that was scheduled
   for P8 (SSAO, TAA, SSR, volumetrics, GPU particles, GI probes) — move ahead of world scale, assets
   and simulation where the dependency graph allows it. World scale (P2), the asset pipeline (P4) and
   the simulation phase (P5) keep their order relative to each other but start later.
8. **Each step is approved before it starts.** P0 was split into P0-a (runtime foundation: approved
   and done) and P0-b (RHI + render graph: awaiting its own approval). No step inherits approval from
   a neighbouring one.

## 3. Phase table

| Phase | Name | Depends on | Effort (EW) | Gate (summary) |
| --- | --- | --- | --- | --- |
| ~~P0-a~~ | ~~Runtime foundation: jobs, frame arenas, profiler~~ — **landed 2026-11-30** | — | 3–4 | arena/jobs/profiler tested, TSan+ASan clean, frame zones in `stats` (see [M3_PROGRESS.md](M3_PROGRESS.md)) |
| P0-b | Rendering abstraction: RHI, render graph skeleton, reflection-lite, headless-RHI mock | P0-a | 11–14 | engine renders through RHI; zero GL outside `rhi/gl`; no per-frame allocations; jobs tested |
| P1 | Render graph, HDR pipeline, post chain, CSM, shader variants, material blocks | P0-b | 12–16 | HDR + bloom + ACES verified; 2 cascades; variant count ≤ 6; draw CPU cost ≤ baseline |
| P2 | World scale: ECS spike, transform cache, binary scenes, culling jobs, batching/instancing | P0-a | 14–18 | 100k entities desktop / 20k mobile budgets; scene load 20k ≤ 150 ms; hierarchy delta ≤ 4 ms |
| P3 | Editor core: property registry, protocol v2, multi-select, prefabs v1, panels | P1, P2 | 12–16 | new component reaches the inspector with zero Kotlin changes; all commands undoable |
| P4 | Asset pipeline: import settings, cook, compression, async, hot reload, packs | P2 | 12–16 | 100 MB asset imports with no frame > 16 ms; ASTC/BC7 in use; incremental cook |
| P5 | Simulation v1: Jolt, animation + skinning, audio, navigation | P2, P4 | 20–26 | deterministic physics tests; skinned character; 3D audio; navmesh agent on terrain |
| P6 | Multi-platform: SDL3 desktop, Vulkan backend, shader SPIR-V, pipeline cache | P1, P5 | 20–28 | same scene on desktop + A17; Vulkan/GL image parity; Tier 2 features on desktop |
| P7 | AI depth + tooling: reflection-driven tools, verifier loop, build/packaging, profiler UI | P3, P6 | 12–16 | AI completes a scoped task verified by build+tests, undoable; one-command builds |
| P8 | Advanced graphics: SSAO, TAA, SSR, volumetrics, GPU particles, GI probes | P1, P6 | 20–28 | each effect has a tier toggle and a measured budget; golden images for each |
| P9 | Breadth: networking, iOS/Metal, terrain suite, animation editor, visual scripting | P8 | 30–50 | shipping-quality vertical slice of each |

## 4. Phase detail

### P0-a — Runtime foundation (landed 2026-11-30)

Landed: `core/jobs` (deterministic `parallelFor`, nested dispatch inline, graceful thread-creation
failure), `core/memory` (`Arena` with alignment, overflow accounting, storage retained on reset),
`core/profile` (`BURHAN_PROFILE` zones, per-thread storage, merge on `endFrame`), renderer visibility
pass on the pool, engine/editor frame zones, `cpu`/`jobs` blocks in `stats`, `castShadow` honoured by
the shadow pass, allocation-free `Scene::worldMatrix`.

Verified: **114 host cases** (was 102), **TSan clean**, **ASan+UBSan clean**, stable repeated runs. Not
verified: anything on device (no device in this session); CI still owns the arm64/APK check. Details,
measurements and the honest reading of them: [M3_PROGRESS.md](M3_PROGRESS.md).

Deferred out of this step on purpose: reflection, binary serialization, allocation counters, Tracy
bridge (reasons in [ADR 0005](adr/0005-core-runtime-foundation.md)).

### P0-b — Rendering abstraction (awaiting approval)

**Goal:** a graphics abstraction the engine can grow into, and the reflection/serialization core the
inspector assumes.

Deliverables:

- `core/jobs`: dependency-aware dispatch on top of the landed pool (job graph, main/render affinity).
- `core/memory`: tagged budgets and debug allocation counters on top of the landed `Arena`.
- `core/reflect`: registration macros producing type/field metadata (name, type, range, category,
  default) for components, materials and settings.
- `core/serialize`: versioned binary writer/reader with chunk framing (used later by scenes/packs).
- `core/profile`: counters, a global frame stat struct, optional Tracy bridge (off by default on
  Android debug builds) — scoped CPU timers and zones already landed in P0-a.
- `rhi`: `Device`, `CmdList`, resource/pipeline handles, capability query, format table.
- `rhi/gl`: ES 3.0 backend implemented over the existing `GlApi` table (no behaviour change yet).
- `rhi/null` (mock) backend ported from `tests/mock_gl.hpp`, recording at RHI level.
- `Renderer` internals rewritten to call the RHI; public API unchanged.

Exit criteria (measurable):

- The 114 existing native cases still pass; the mock-GL-based renderer tests are re-pointed at the
  RHI mock and still assert the same call ordering.
- `grep -rn "GlApi\|gl::"` outside `rhi/gl` returns nothing in engine code (test-enforced).
- Allocation counter is 0 per frame for a static 5k-entity scene at steady state. (Baseline to beat:
  the P0-a profile puts ~2.1 ms of a 4k-draw frame in `collect`, half of it traversal.)
- Job system: parallel_for over 100k items is ≥ 3× faster than serial on 4 cores in a host test;
  no data races under TSan in a stress test. *Already true for the landed pool: TSan clean, and the
  2-thread sandbox shows 1.02–1.05× on culling, which is why the 3× gate is stated for 4 cores.*
- A17: same visual result as `8833007` (device checklist), same APK size ±5%.

Risk: the RHI surface may be too thin for Vulkan later (e.g. forgetting barriers or descriptor
sets). Mitigation: write the Vulkan-shaped API first and implement GL under it, then a small Vulkan
spike (a triangle) inside P0 to validate the contract, without shipping it.

### P1 — Render graph and HDR

**Goal:** effects have somewhere to live.

Deliverables: render graph with transient pooling and debug views; HDR RGBA16F target; post chain
(bloom, ACES/AgX, FXAA); cascaded shadows (2 cascades Tier 0–1, 4 Tier 2); uniform blocks
(per-frame/per-view/per-material/per-object); shader variant preprocessor with ≤ 6 variants for the
PBR program; per-material texture flags removed from the fragment hot path; `castShadow` respected;
light-frustum culling in the shadow pass; spot lights implemented (angle + attenuation).

Exit criteria: golden images (if the CI software-GL spike succeeds) or device screenshots for
HDR/bloom/shadow cases; CPU cost per frame ≤ P0 baseline for the same scene (the `cpu.zones` data
already exported by `stats` is the baseline); shadow pass draws only culled casters (assert in a
test); no regressions in the 114 cases.

Risk: software GL in CI may be unavailable → fallback: golden-image tests run locally/on device and
the CI keeps call-order tests. Stated in the phase report either way.

### P1 subphases — current state (2026-12-03)

| Subphase | State | Evidence |
| --- | --- | --- |
| P1.1 render graph | ✅ | stable topology, transient pool, 40-event parity |
| P1.2 HDR + tone mapping | ✅ | RGBA16F target, ACES + piecewise sRGB EOTF⁻¹, LDR fallback |
| P1.3 post chain | ✅ | bloom + exposure + FXAA; TAA-lite remains a separate optional item |
| P1.4 cascades | ◐ | 1–4 cascades + texel-snap host-verified (Tier-2 four-cascade path landed); device evidence remains |
| P1.5 shadow culling | ✅ | light-frustum caster culling measured on host |
| P1.6 spot lights | ✅ | cone + attenuation, shader/staging tests |
| P1.7 shader variants | ✅ | 16-entry lazy PBR cache, ≤6-class variant strategy preserved |
| P1.8 uniform blocks | ✅ | frame/material/object std140 blocks, RHI bindings |
| **P1.9 BART** | ◐ | adaptive/perceptual/reconstruction/asset/hardware systems implemented and host-verified; device A/B evidence remains |
| **P1.10 SSAO** (directive numbering) | ◐ | directive P1.10 = screen-space AO: depth prepass, half-res view-space AO, bilateral upsample, ambient-only compositing, BART one-tier reduction; host-verified; device cost + visual sign-off remain ([SSAO.md](SSAO.md)) |
| **P2-BART-2.4 HDR spatial reconstruction** (BART programme; not world-scale P2) | ◐ | `bart_spatial.frag` no longer clamps linear HDR to [0,1] before post (report D2); float CPU reference added; host 209/209, proxy shader check 16/16; no device, visual or performance evidence yet ([BART_P2_IMPLEMENTATION.md](BART_P2_IMPLEMENTATION.md)) |
| **P2-BART-2.2 native Android thermal** | ◐ | `platform/android_thermal.hpp` adapter over `AThermal_*` (status API 30, headroom API 31; runtime-resolved, no listeners). Governor: cooldown-gated cuts with first-escalation exception, floors (Throttling 0.70, Critical 0.50), clearing hysteresis (90 frames), gradual recovery, Warm and headroom guards. 21 new host tests, 265/265 on plain, ASan+UBSan and TSan. Not device-tested ([BART_P2_IMPLEMENTATION.md](BART_P2_IMPLEMENTATION.md)) |
| **Core Task 1 engine lifecycle** | ◐ | explicit state machine (8 states, one transition table), dependency-ordered init graph with rollback, idempotent dependents-first shutdown with a read-back ownership report, duplicate-init and after-shutdown refusal, separate app lifecycle, `failRuntime` recovery, ID-based JNI handle registry with drain-before-destroy, and an activity that no longer destroys the engine on recreation. Host 293/293 (plain, ASan+UBSan, TSan, verify-native); CI android-build and sanitizers success on 106a167. Not device-tested. Status `proposed`, awaiting review. |
| **P2-BART-2.1 GPU timing/telemetry** | ◐ | `GL_EXT_disjoint_timer_query` provider over an optional `GlApi` table, bounded non-blocking query ring, validity states and BART telemetry. Lifecycle audit: single-init contract and teardown order, with 10 new tests; host 244/244 on plain, ASan+UBSan and TSan builds. No device or performance evidence ([BART_P2_IMPLEMENTATION.md](BART_P2_IMPLEMENTATION.md)) |
| P1.10 IBL | ✲ | not started |

**P1.9 BART** is a dedicated adaptive-graphics milestone, not a rename of bloom and not BART-99.
Its dependency-ordered subphases are: research/feasibility → architecture/interfaces → hardware
detection/profiles → adaptive rendering → perceptual detail → reconstruction/upscaling → asset
enhancement → renderer integration → automated tests → performance/visual benchmarks. It includes
the former P1.9 MSAA/sRGB work as a completed subphase (multisample targets, explicit resolve,
capability clamp, correct colour/depth resolve filtering, and role-aware texture transfer). Full
technical details, controls, fallback rules and measured results are in [BART.md](BART.md).

**Naming note.** The execution directive's P1.10 is screen-space ambient occlusion, landed as
described above under the directive's number; the roadmap's own P1.10 slot (IBL) remains ✲ and the
checklist's P3.1 SSAO row is partially satisfied (implementation and tier toggle done; measured
cost pending device runs). Full details are in [SSAO.md](SSAO.md).

### P2 — World scale

**Goal:** projects bigger than a demo.

Deliverables: flecs spike behind `World` (gate: undo/editor friction acceptable, binary size delta
< 1 MB, determinism OK); transform cache with dirty propagation updated by jobs; binary scene format
v2 (read v1 JSON forever, keep JSON export); paged/delta hierarchy queries; instanced + batched
draw submission with material sorting; GPU-visible instance buffers; frustum culling on jobs;
entity generation (no id reuse).

Exit criteria: 100k-entity scene (desktop) simulates + culls + submits within the frame budget;
20k on the A17 within 12 ms CPU; 20k scene load ≤ 150 ms binary; memory per entity ≤ 128 B for the
core transform+render set; existing tests green.

Risk: ECS migration churn → façade + dual storage during migration, delete the old path only after
all tests pass and scenes round-trip.

### P3 — Editor core

**Goal:** the editor stops being hand-written per component and stops stalling on big scenes.

Deliverables: `editor_core` split from `EditorSession`; reflection-driven inspector; protocol v2
(property descriptors + value patches, paged hierarchy with revisions, batched commands, binary fast
path for high-rate data); multi-select and box selection; prefab v1 (create/instantiate/revert);
panel layout persistence; asset import settings UI stub.

Exit criteria: adding a new component requires zero Kotlin edits (demonstrated by a test component);
hierarchy refresh for 20k entities ≤ 4 ms and ≤ 32 KB on the wire; every mutating command is
undoable or explicitly marked; 63 JVM cases still pass with new ones for the protocol.

### P4 — Asset pipeline

**Goal:** real content, cooked.

Deliverables: GUIDs + content hashes; per-asset import settings; importer registry; async import and
cook with progress; meshoptimizer + LOD chains; BasisU/ASTC/BC7 textures with mips; audio conversion;
Lua bytecode; pack format with per-tier variants; hot reload; streaming for large assets; GLB/PNG/OGG
fuzz corpora.

Exit criteria: a 100 MB GLB imports with no frame > 16 ms; cooked textures are compressed and the
memory delta is measured; re-cooking an unchanged project is a no-op; hot reload updates a live
scene in < 300 ms; fuzzers run clean for 10k iterations.

### P5 — Simulation v1

**Goal:** the engine can run a game, not just show models.

Deliverables: Jolt behind `sim/physics` (bodies, shapes, character, raycast, layers, determinism
tests); animation runtime (glTF clips, crossfade, blend tree v1, GPU skinning path, bounds per pose);
miniaudio device + 3D emitters + buses; Recast/Detour build + query + agent steering. All four
exposed as components and as commands.

Exit criteria: determinism test (same inputs, 1000 steps, identical transforms hash); a skinned
character animates on the A17 within budget; audio plays with distance attenuation and no underruns
under load; an agent navigates a terrain with obstacles; ~30 new tests.

### P6 — Multi-platform and Vulkan

**Goal:** the engine is not Android-only, and the renderer is not GL-only.

Deliverables: `platform/window` over SDL3; desktop build (Linux first, Windows next); Vulkan backend
(volk + VMA) implementing the same RHI; glslang SPIR-V path for shaders; pipeline cache; Tier 2
features on desktop (4 CSM, MSAA, TAA hook, SSAO hook); CI jobs for desktop.

Exit criteria: the same project opens on desktop and on the A17; Vulkan and GL produce matching
images within tolerance on the golden scenes; A17 still runs Tier 0 with no regression; desktop
frame times measured and documented.

Risk: two backends double the surface. Mitigation: RHI contract first validated by a Vulkan spike
in P0; CI runs both; feature flags express backend differences, not code forks.

### P7 — AI depth and tooling

**Goal:** the AI assistant becomes useful on real work, and building/shipping is one command.

Deliverables: tool schemas generated from the reflection registry; dry-run + diff + transactional
execution with undo; verification hooks (build, host tests, scene validation) so the agent can check
its own work; project-wide search/context; cost and step limits; audit log. Tooling: build pipeline
(APK signing, desktop packaging, asset cook step), project settings, profiler panel fed by
`core/profile`, crash/assert reporting in the console.

Exit criteria: a scripted evaluation set of ~20 tasks (add a component, tune a material, write a Lua
behaviour, fix a broken reference) completes with build+tests green and a single undo step each;
builds are reproducible from a clean checkout in CI; profiler shows per-phase CPU and GPU timings.

### P8 — Advanced graphics

Deliverables, each behind a tier toggle with a budget: SSAO, TAA (with motion vectors from the
transform cache), SSR, volumetric fog/light shafts, GPU particles, light probes (SH) and irradiance
volumes/DDGI, better shadow filtering (PCSS/virtual shadow maps as a Tier 3 item), colour grading
LUT, and a debug view for each.

Exit criteria: each effect has a golden image, a measured cost at Tier 0/1/2, and an off switch;
Tier 0 (A17) budget still met with all mobile effects on; costs documented per device.

### P9 — Breadth

Networking (ENet + replication + authority), iOS/Metal backend, terrain sculpting suite, animation
timeline editor, visual scripting (compiled to the command/graph layer), marketplace-free package
format. Each item is its own mini-roadmap when reached; they are listed so nobody assumes they are
free.

## 5. Calendar view (solo, agent-assisted)

| Month | What exists |
| --- | --- |
| 1–4 | P0: RHI + core infra; identical rendering; APK green |
| 5–8 | P1: HDR, bloom, graph, cascades, variants |
| 9–13 | P2: 100k worlds, binary scenes, instancing, delta UI queries |
| 14–17 | P3: editor core, property registry, prefabs, protocol v2 |
| 18–22 | P4: cooked assets, compression, async, hot reload |
| 23–29 | P5: Jolt, animation, audio, nav |
| 30–37 | P6: desktop + Vulkan |
| 38–42 | P7: AI depth + build tooling |
| 43–50 | P8: advanced graphics |
| 51+ | P9: networking, iOS, authoring suites |

With three engineers the same content lands in roughly 13–17 months because P2/P4/P5 and P1/P6 can
run in parallel once P0 exists.

## 6. What the A17 sees at every phase

| Phase | A17 experience |
| --- | --- |
| P0 | identical visuals, same APK, smoother frame pacing (no per-frame allocations) |
| P1 | HDR-quality lighting, bloom, better shadows, FXAA, spot lights work |
| P2 | big scenes stay interactive; saving/loading is instant by comparison; UI stops stuttering |
| P3 | richer inspector, multi-select, prefabs, no panel stalls |
| P4 | real textures/meshes load fast, no freezing on import, compressed memory |
| P5 | animated characters, sound, physics that behaves, NPCs that path |
| P6 | same project also opens on a PC; the phone stays Tier 0 |
| P7 | the AI can do work and prove it; builds from the editor |
| P8 | SSAO/TAA/particles/fog switch on at Tier 1 where the device allows |

Tier 0 thresholds are enforced by tests, so the phone cannot silently fall off the roadmap.

## 7. Risk register

| Risk | Severity | Mitigation | Owner |
| --- | --- | --- | --- |
| RHI too thin/too thick, Vulkan port painful | high | Vulkan-shaped contract, triangle spike in P0, additive changes only | P0 |
| ECS migration breaks undo/serialization | high | façade, dual storage, round-trip tests, gate | P2 |
| Binary scene format loses data | high | v1 JSON read path forever, fuzz + round-trip tests | P2 |
| Editor protocol v2 breaks the Compose shell | medium | keep v1 commands as compatibility layer during transition | P3 |
| Third-party integration (Jolt/miniaudio/Recast) | medium | wrap behind interfaces, one phase each, licence audit | P5 |
| Desktop/Vulkan doubles testing cost | medium | shared RHI tests, golden images, CI matrix | P6 |
| Solo bandwidth | high | vertical slices, shippable state each phase, no parallel epics | always |
| Scope creep into "Unity parity now" | high | phase gates; P8/P9 are explicitly later | always |
| No GPU in the dev sandbox | high | device checklists + software-GL CI spike; label unverified | P1 |

## 8. Decisions taken

All four were answered by the owner on 2026-11-30 and are now constraints on this plan, not open
questions.

| # | Question | Decision | Effect on this plan |
| --- | --- | --- | --- |
| 1 | Scope and ordering: mid-tier engine by phases, or graphics first? | **Graphics first.** P0 + P1 and the high-end rendering work from P8 are front-loaded; world scale, assets and simulation start later. | §2 rule 7; §3 table keeps P2/P4/P5 numbering but their start moves behind the graphics phases. Total effort unchanged (§1). |
| 2 | P0 go-ahead for RHI + core infrastructure in one step? | **Smaller first step.** P0-a = jobs + arenas + profiler only. **P0-b (RHI) is not approved** and needs its own go-ahead. | P0 row split; P0-a landed with its own evidence page. |
| 3 | World storage: flecs spike or in-house sparse set? | **Decide at P2.** No flecs commit now; the `World` façade plan stays open. | ADR 0003 stays "proposed"; P2 gate unchanged. |
| 4 | Platform order after Android. | **Linux, then Windows**, then macOS/Metal. | P6 is re-ordered accordingly: SDL3 + Vulkan on Linux CI first. |

Still open (not needed to continue):

1. **P0-b approval** — the RHI + render-graph skeleton per [ADR 0002](adr/0002-render-hardware-interface.md).
2. **Editor frontends** — Compose-only until the desktop shell decision at P6.
3. **Effect budget** — how much of the frame the P1/P8 effects may take on Tier 0 (the profile JSON
   `cpu.zones` makes this measurable now).

## 9. Immediate next actions

1. **P0-b approval** (blocked on the owner): `rhi/` headers + `rhi/gl` over the existing `GlApi`,
   `rhi/null` mock, then the passes moved behind the RHI with the 114 cases green and no visual change.
2. Meanwhile, in the *unlocked* part of the graphics-first order: the shadow-pass caster culling and
   spot-light fix are small, testable and independent of the RHI — they belong to P1 but need no new
   abstraction, so they can land before P0-b if approved.
3. CI additions as each lands: sanitizer job (the local TSan/ASan runs are reproducible in CI),
   budget assertions on `cpu.zones`, and the software-GL golden-image spike.
4. Status docs updated per merge (`docs/M3_PROGRESS.md`, `docs/STATUS.md`); A17 checklist re-run at
   each phase boundary.

Nothing beyond P0-a starts until the matching approval is given. No merge, no rewrite, no removal of
working code happens without it.
