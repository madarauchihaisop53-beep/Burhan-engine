# M3 roadmap — from a good mobile engine to a general-purpose one

Phased plan to reach the architecture in [M3_TARGET_ARCHITECTURE.md](M3_TARGET_ARCHITECTURE.md),
starting from the measured state in [M3_ASSESSMENT.md](M3_ASSESSMENT.md).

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

## 3. Phase table

| Phase | Name | Depends on | Effort (EW) | Gate (summary) |
| --- | --- | --- | --- | --- |
| P0 | Foundation: RHI, jobs, memory, reflection-lite, profiling, headless-RHI tests | — | 14–18 | engine renders through RHI; zero GL outside `rhi/gl`; no per-frame allocations; jobs tested |
| P1 | Render graph, HDR pipeline, post chain, CSM, shader variants, material blocks | P0 | 12–16 | HDR + bloom + ACES verified; 2 cascades; variant count ≤ 6; draw CPU cost ≤ baseline |
| P2 | World scale: ECS spike, transform cache, binary scenes, culling jobs, batching/instancing | P0 | 14–18 | 100k entities desktop / 20k mobile budgets; scene load 20k ≤ 150 ms; hierarchy delta ≤ 4 ms |
| P3 | Editor core: property registry, protocol v2, multi-select, prefabs v1, panels | P1, P2 | 12–16 | new component reaches the inspector with zero Kotlin changes; all commands undoable |
| P4 | Asset pipeline: import settings, cook, compression, async, hot reload, packs | P2 | 12–16 | 100 MB asset imports with no frame > 16 ms; ASTC/BC7 in use; incremental cook |
| P5 | Simulation v1: Jolt, animation + skinning, audio, navigation | P2, P4 | 20–26 | deterministic physics tests; skinned character; 3D audio; navmesh agent on terrain |
| P6 | Multi-platform: SDL3 desktop, Vulkan backend, shader SPIR-V, pipeline cache | P1, P5 | 20–28 | same scene on desktop + A17; Vulkan/GL image parity; Tier 2 features on desktop |
| P7 | AI depth + tooling: reflection-driven tools, verifier loop, build/packaging, profiler UI | P3, P6 | 12–16 | AI completes a scoped task verified by build+tests, undoable; one-command builds |
| P8 | Advanced graphics: SSAO, TAA, SSR, volumetrics, GPU particles, GI probes | P1, P6 | 20–28 | each effect has a tier toggle and a measured budget; golden images for each |
| P9 | Breadth: networking, iOS/Metal, terrain suite, animation editor, visual scripting | P8 | 30–50 | shipping-quality vertical slice of each |

## 4. Phase detail

### P0 — Foundation (the phase that pays for everything else)

**Goal:** a graphics abstraction the engine can grow into, and the core infrastructure every later
phase assumes.

Deliverables:

- `core/jobs`: thread pool, job graph with dependencies, `parallel_for`, main/render affinity
  guarantees.
- `core/memory`: frame arena, linear arena, tagged budgets, allocation counters in debug.
- `core/reflect`: registration macros producing type/field metadata (name, type, range, category,
  default) for components, materials and settings.
- `core/serialize`: versioned binary writer/reader with chunk framing (used later by scenes/packs).
- `core/profile`: scoped CPU timers, counters, global frame stat struct, optional Tracy bridge
  (off by default on Android debug builds).
- `rhi`: `Device`, `CmdList`, resource/pipeline handles, capability query, format table.
- `rhi/gl`: ES 3.0 backend implemented over the existing `GlApi` table (no behaviour change yet).
- `rhi/null` (mock) backend ported from `tests/mock_gl.hpp`, recording at RHI level.
- `Renderer` internals rewritten to call the RHI; public API unchanged.

Exit criteria (measurable):

- The 102 existing native cases still pass; the mock-GL-based renderer tests are re-pointed at the
  RHI mock and still assert the same call ordering.
- `grep -rn "GlApi\|gl::"` outside `rhi/gl` returns nothing in engine code (test-enforced).
- Allocation counter is 0 per frame for a static 5k-entity scene at steady state.
- Job system: parallel_for over 100k items is ≥ 3× faster than serial on 4 cores in a host test;
  no data races under TSan in a stress test.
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
HDR/bloom/shadow cases; CPU cost per frame ≤ P0 baseline for the same scene; shadow pass draws only
culled casters (assert in a test); no regressions in the 102 cases.

Risk: software GL in CI may be unavailable → fallback: golden-image tests run locally/on device and
the CI keeps call-order tests. Stated in the phase report either way.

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

## 8. Decisions needed before P0 starts

1. **Scope confirmation**: this roadmap (mid-tier engine, P0→P8 ≈ 136–182 EW) as the target, with
   Unity parity as a long-term direction rather than a committed deliverable.
2. **P0 go-ahead**: RHI + core infrastructure is the recommended first phase. It changes internals
   and touches almost every rendering file, but changes no user-visible behaviour.
3. **World storage**: approve the flecs spike in P2 (with the in-house fallback) or mandate an
   in-house sparse-set from the start.
4. **Editor frontends**: keep Compose as the only shell for now (desktop shell decided at P6), or
   plan a shared UI layer earlier.
5. **Platform order after Android**: Linux/Windows first (Vulkan) or macOS/Metal? Recommendation:
   Linux CI first (cheap to test), Windows next, macOS later.

## 9. Immediate next actions (on approval)

1. ADR 0002/0003/0004 reviewed and accepted (this turn's documents).
2. P0 kickoff: `rhi/` headers + `rhi/gl` over the existing `GlApi`, `rhi/null` mock, jobs, arenas,
   reflection registry, profiler zones — each landed with tests, no visual change.
3. CI additions: RHI-level mock tests, allocation-counter test, TSAN job test, and the
   software-GL golden-image spike.
4. Status docs updated per merge; A17 checklist re-run at each phase boundary.

Nothing in this roadmap starts until those decisions are given. No merge, no rewrite, no removal of
working code happens without approval.
