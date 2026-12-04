diff --git a/docs/BART_P2_RESEARCH.md b/docs/BART_P2_RESEARCH.md
new file mode 100644
index 0000000..a1d142d
--- /dev/null
+++ b/docs/BART_P2_RESEARCH.md
@@ -0,0 +1,1979 @@
+# BART P2 — Research, Architecture Audit & Development Roadmap
+
+**BURHAN ADAPTIVE REALITY TECHNOLOGY — P2 research and planning deliverable**
+
+| | |
+| --- | --- |
+| Date | 2026-12-04 |
+| Branch inspected | `arena/010c7d06-burhan-engine` (HEAD `485b9aa`, base of PR #4 head `arena/13766739-burhan-engine`) |
+| Status | **RESEARCH AND PLANNING ONLY.** No source files were modified, no commits were made, no PRs were created or merged, no releases were published. This document is the sole deliverable. |
+| Scope | The entire P2 phase is reserved exclusively for BART. Every work package below directly improves BART or infrastructure strictly required by BART. |
+| Approval | Implementation begins only after the owner reviews and approves this roadmap (§12 lists the explicit approval asks). |
+
+**Evidence discipline used throughout this document.** Every implementation claim is tied to a file,
+function, test, commit or CI run that was actually inspected. Every external technique is tied to a
+primary source that was actually read (§Appendix A). Status labels are used exactly as defined in
+§2. Nothing measured on the host is presented as a device measurement. Nothing estimated is
+presented as measured. Where the repository contradicts the task description, the repository wins
+and the discrepancy is stated (§2.6).
+
+---
+
+## 0. Method, evidence base and limitations
+
+### 0.1 What was inspected
+
+- **Git state**: branch, HEAD, shallow-clone depth (deepened read-only to 60 commits), `main`
+  topology, PR #1–#5 states via `gh pr list/view`, CI runs via `gh run list` and `gh pr checks`.
+- **BART sources, read in full**: `rendering/bart.hpp` (323 lines), `rendering/bart_impl.hpp`
+  (543), `rendering/bart_mesh.hpp` (188), `rendering/renderer.hpp` (468), `rendering/renderer.cpp`
+  (1885), `rendering/capability_tier.cpp` (171), `rendering/ssao.hpp` (110), shaders
+  `bart_spatial.frag`, `bart_temporal.frag`, `ssao.frag`, `ssao_blur.frag`, `pbr.frag`, `post.frag`,
+  `fxaa.frag`.
+- **RHI**: `rhi/rhi.hpp`, `rhi/cmd_list.hpp`, `rhi/render_graph.hpp`, `rhi/gl_device.cpp`
+  (capabilities, texture/framebuffer creation, MSAA resolve), `rendering/gl_api.hpp` (the complete
+  `GlApi` function table), `platform/android_platform.cpp` (GL loading), `EngineSurfaceView.kt`
+  (EGL context, ES 3.0).
+- **Integration**: `runtime/engine.cpp`/`engine.hpp` (hardware profile, LOD provider, telemetry
+  injection, `stats["bart"]` JSON), `assets/asset_database.cpp` (`meshLod`, role-aware `texture()`),
+  `rendering/mesh.hpp` (vertex layout), glTF importer (skin/animation status).
+- **Validation**: `tests/test_bart.cpp`, `tests/test_renderer.cpp` (all 49 test names),
+  `tests/test_ssao.cpp`, `scripts/build-host-tests.sh`, `.github/workflows/android-build.yml`,
+  `.github/workflows/sanitizers.yml`, `scripts/check-gl-isolation.py`,
+  `scripts/verify-agent-policy.py`, `scripts/agent-task.py`.
+- **Ledgers and docs**: `docs/agents/backlog.json` (all 25 packets), `COORDINATOR.md`, `RESUME.md`,
+  `INTEGRATION_LOG.md`, `protected-paths.txt`, `AGENTS.md`, `docs/BART.md`, `docs/SSAO.md`,
+  `docs/STATUS.md`, `docs/CI.md`, `docs/ARCHITECTURE.md`, `docs/M3_ROADMAP.md`,
+  `docs/M3_MASTER_CHECKLIST.md`, `docs/M3_PROGRESS.md`, `docs/M3_TARGET_ARCHITECTURE.md`,
+  `docs/BURHAN_ENGINE_MASTER_DIRECTIVE.md`.
+
+### 0.2 What was run in this session (read-only with respect to sources)
+
+| Check | Result | Notes |
+| --- | --- | --- |
+| `JOBS=2 ./scripts/build-host-tests.sh --run` | **205 cases, 0 failures**, exit 0 | Clean rebuild of the exact HEAD tree. Builds only into the gitignored `build-host/` directory; no tracked file changed. This is fresh host evidence for this report, not a device test. |
+| `python3 scripts/check-gl-isolation.py` | **gl isolation ok** | Pinned exception counts unchanged. |
+| `python3 scripts/verify-agent-policy.py` | **ok** (both owner policy statements present) | |
+| `python3 scripts/agent-task.py validate` | **ledger ok: 25 packets, 5 proposed, 0 in progress, 19 done** | |
+| `gh pr checks 4` | `build` **pass** (2m24s) | |
+| `gh run list` | android-build **success** on `485b9aa` (run 47339754491) and on `main` `775cfa6` (47342320230); sanitizers **success** on `c908718` (47339213825) and `main` (47342320033) | `485b9aa` is a docs-only commit (1 line in `INTEGRATION_LOG.md`); the sanitizers workflow ignores `docs/**`, so the last sanitizer evidence for this code is its parent `c908718`, which is code-identical. |
+
+**Not run in this session**: no physical-device test, no emulator test, no sanitizer rebuild
+(CI evidence above is cited instead), no GPU profiling, no visual capture. No device is reachable
+from this environment; that limitation is unchanged from `docs/STATUS.md` §5.
+
+### 0.3 External research actually read
+
+Primary sources fetched and read during this investigation (full list with URLs in Appendix A):
+AMD FSR2 README/integration documentation (MIT), the Khronos `EXT_disjoint_timer_query`
+extension specification, the Android NDK Thermal API reference (all four chunks, including API
+levels and callback semantics), the Android NDK `AHardwareBuffer` reference, Qualcomm Snapdragon
+GSR v1/v2 READMEs (BSD-3-Clause), `zeux/meshoptimizer` README (MIT, simplification sections),
+Garland & Heckbert's original QEM paper (SIGGRAPH 97 PDF) and the author's QEM research page,
+the ESPCN and FSRCNN arXiv abstracts, Tencent/ncnn README (BSD-3-Clause), Google LiteRT GPU
+delegate documentation plus the repository's own verified `litert-runtime` skill, and the
+Khronos `glBlitFramebuffer` rules. Device specifications for the Galaxy A17 5G were cross-checked
+against GSMArena and NanoReview.
+
+### 0.4 Limitations stated explicitly
+
+1. The clone was shallow (depth 1); history was deepened read-only. Commit-level claims below use
+   the deepened history and the GitHub API.
+2. PR #4's base is the integration branch `arena/79a9944e-burhan-engine`, **not** `main`. `main`
+   (via merged PR #5) contains P1.6–P1.9/BART but **not** the four-cascade P1.4 increment, P1.10
+   SSAO, or the per-commit APK CI changes. This branch (PR #4 tip + one docs commit) contains all
+   of them. Any P2 plan must state which topology it builds on (§7.0).
+3. No claim in this document about GPU milliseconds, bandwidth, thermals or visual quality on real
+   hardware is a measurement. All such numbers are either clearly labelled models/estimates or
+   cited third-party measurements on other hardware.
+
+---
+
+## 1. Executive assessment
+
+### 1.1 What BART actually is today
+
+BART is a **real, host-verified adaptive-rendering subsystem** with five genuinely working pillars
+and three contract-only pillars:
+
+**Working (host-verified):**
+1. A deterministic adaptive-resolution controller (`bart::AdaptiveController`) with asymmetric
+   EMA filtering, deadband, cooldowns, severe-overload bypass, thermal penalties, and clamped
+   scale range. It drives a scaled HDR scene target and a separate `bart.reconstruct` graph pass.
+2. A perceptual-detail heuristic (`bart::perceptualDetail`) that selects real LODs from a real
+   generator (`bart::generateLod`, deterministic vertex clustering) through a real LOD provider
+   wired into `AssetDatabase::meshLod`, with selection/importance protection and shadow-caster
+   decisions shared between the shadow, SSAO-prepass and opaque passes.
+3. A spatial reconstruction path: GPU Catmull-Rom upscaler with neighbourhood clamping and
+   restrained sharpening (`bart_spatial.frag`), plus a deterministic CPU reference
+   (`bart::upscaleSpatial`) and an honest quality/work benchmark harness.
+4. Capability-tier classification from measured RHI capabilities (`bart::classify`) plus a
+   clamp-down-only settings tier (`applyCapabilityTier`) that now also gates SSAO.
+5. Role-aware texture uploads (sRGB colour vs linear data, mipmaps, per-role cache entries) and
+   BART telemetry in `RenderStats` and `stats["bart"]` JSON.
+
+**Contract-only or experimental (not production):**
+1. **GPU timing**: `FrameTelemetry.gpuFrameMs` exists and `Engine::setGpuFrameTime()` injects it,
+   but **nothing in the engine measures GPU time**. There are no query objects anywhere in the
+   codebase. The controller's actual signals are CPU submission time and the present/vsync
+   interval, combined with `max()`.
+2. **Thermal**: `bart::ThermalProvider` is a clean injection interface, but **no platform adapter
+   exists** (no `AThermal*`, no Kotlin `PowerManager` usage). `Engine` sets
+   `bartTelemetry().thermal = Unknown` every frame.
+3. **Temporal reconstruction**: an experimental depth-reprojected history blend with a 3×3 clamp.
+   No jitter, no motion vectors, no previous-depth buffer, no camera-cut detection beyond an
+   explicit manual reset. It is off by default and correctly labelled experimental.
+4. **Local AI**: an honest gated contract (`resolveBackend`) that always falls back to spatial
+   with a reason. No runtime, no model, no inference — exactly as the directive requires.
+
+### 1.2 Maturity judgement
+
+BART is at **"working prototype with production-grade engineering hygiene"**: the architecture
+seams (RHI-only GPU access, toggles, fallbacks, determinism, telemetry, tests) are genuinely good
+and unusually honest for a project at this stage. The *intelligence* is not yet there: it cannot
+see the GPU, cannot see thermals, cannot reconstruct temporally in a production sense, and several
+of its quality decisions are computed but never applied. The single most important P2 insight is:
+
+> **BART currently governs quality using the wrong primary signal.** `measured = max(cpuFrameMs,
+> gpuFrameMs, presentMs)` conflates CPU submission, GPU execution and vsync. With vsync present,
+> the present interval alone pins `measured` near the display period regardless of GPU load, so
+> the controller can neither detect GPU headroom reliably nor distinguish a CPU bottleneck from a
+> GPU bottleneck. It will happily lower image resolution when the CPU — not the GPU — is the
+> bottleneck. Fixing measurement is the foundation of everything else in P2.
+
+### 1.3 The biggest limitations, ranked
+
+1. **No GPU measurement** (no timer queries, no per-pass timing, no GPU/CPU-bound classification).
+2. **Partially dead governor outputs**: `QualityDecision::shadowResolutionScale`,
+   `textureMipBias`, `reducedShadows`, `reducedPost` and `temporalHistoryValid` are computed but
+   **never consumed by the renderer** (§2.6-D1). Only `renderScale`, `lodBias` and `reducedSsao`
+   actually affect the frame.
+3. **HDR reconstruction bug**: `bart_spatial.frag` clamps the reconstructed colour to `[0,1]`
+   before the tone-mapping post pass, destroying HDR headroom in the reconstructed path
+   (§2.6-D2). The CPU reference is RGBA8-only, so host benchmarks cannot see this.
+4. **Temporal path is not a TAAU**: no jitter, no per-object motion, an approximate disocclusion
+   test that samples *current* depth at the reprojected UV (§2.6-D3), and history destroyed on
+   every scale change.
+5. **No thermal adapter** and no proactive thermal policy.
+6. **LOD quality and hitch risk**: vertex clustering has no error metric, no seam preservation,
+   and LODs are generated **synchronously on the render thread** at first request
+   (`AssetDatabase::meshLod` inside draw passes).
+7. **Render-target churn**: every scale change destroys and recreates scene, bloom, LDR, SSAO and
+   history targets and rebuilds the frame graph — a hitch and a temporal-stability killer.
+8. **Zero device evidence**: no GPU timing, thermal curve, bandwidth figure or visual sign-off
+   exists for BART on any hardware.
+
+### 1.4 What P2 should be
+
+P2 should convert BART from "adaptive resolution with honest fallbacks" into a **measured,
+coordinated, perceptual quality governor**: real GPU timing → a unified cross-pass governor with
+cost/benefit awareness → HDR-correct spatial reconstruction → a production mobile-first TAAU →
+error-driven geometry → memory/bandwidth discipline → a device-validated evidence package. AI
+stays optional and gated; the evidence (§5-I) says a well-built conventional TAAU is the better
+mobile investment today. §7 defines this as nine stages plus one optional, owner-gated spike.
+
+### 1.5 A numbering collision the owner must resolve
+
+The repository's existing `docs/M3_ROADMAP.md` and `docs/M3_MASTER_CHECKLIST.md` define **P2 as
+"World scale" (ECS spike, transform cache, binary scenes, batching/instancing)**. The new directive
+reserves P2 exclusively for BART. This document follows the directive (P2 = BART) and recommends
+the owner explicitly renumber the world-scale programme (e.g. to P3) or label this programme
+"P2-BART" in the ledger. **No renumbering has been performed** — it is an approval ask (§12), not
+a unilateral change. The same naming discipline already used for P1.10 (directive SSAO vs roadmap
+IBL, documented in `docs/SSAO.md` §8) is the precedent to follow.
+
+---
+
+## 2. Verified implementation inventory
+
+Status labels (as required): **Implemented and verified** (host tests + CI, no device claim) ·
+**Implemented but incompletely verified** (code exists, host coverage partial or device pending) ·
+**Partially implemented** (some outputs/paths real, others not wired) · **Planned but not
+implemented** · **Experimental** · **Missing** · **Unknown because evidence is unavailable**.
+
+### 2.1 Repository and PR state (verified 2026-12-04)
+
+| Item | Verified state | Evidence |
+| --- | --- | --- |
+| Current branch | `arena/010c7d06-burhan-engine`, clean working tree | `git status` |
+| HEAD | `485b9aa` "docs(agents): record P1.10 CI outcome…" (docs-only, parent `c908718`) | `git log`, `git show --stat` |
+| `main` | `775cfa6` = merge of **PR #5** (2026-12-04 13:17Z) | `git log main`, `gh pr list` |
+| PR #3 | **MERGED** into `arena/79a9944e-burhan-engine` (2026-12-04 10:29Z): "P1.6–P1.9: lighting, uniform blocks, and adaptive BART graphics" | `gh pr list` |
+| PR #4 | **OPEN**, MERGEABLE/CLEAN, base `arena/79a9944e-burhan-engine`, head `arena/13766739-burhan-engine`, 6 commits; `build` check pass | `gh pr view 4`, `gh pr checks 4` |
+| PR #5 | **MERGED** into `main`: brings PR #3's content (P1.6–P1.9/BART) to `main` | `gh pr list` |
+| Content delta HEAD vs `main` | +P1.4 four-cascade increment, +P1.10 SSAO (`ssao.hpp`, 2 shaders, 12 tests), +capability-tier SSAO gating, +per-commit APK CI, +docs | `git diff --stat main..HEAD` (30 files, +1879/−120) |
+| CI on HEAD | android-build success (47339754491); sanitizers success on code-identical parent `c908718` (47339213825) | `gh run list` |
+| Ledger | 25 packets: 19 done, 5 proposed, 0 in progress; `p1-bart` and `p1-ssao` **done** | `agent-task.py validate`, `backlog.json` |
+| Host suite on HEAD | **205/205** (this session, clean rebuild) | §0.2 |
+| Device evidence | **None** for BART/SSAO/P1.4 on any hardware | `docs/BART.md` §4, `docs/SSAO.md` §6–7, `INTEGRATION_LOG.md` |
+
+**Consequence for P2**: the authoritative BART+SSAO code is on the PR #4 line, not yet on `main`.
+P2 implementation should branch from the PR #4 head (as this session's branch does) and must not
+assume `main` contains SSAO or four cascades until PR #4 is merged by the owner.
+
+### 2.2 BART subsystem inventory
+
+| Subsystem | Status | Evidence (file · symbol · test) |
+| --- | --- | --- |
+| Capability tiers from measured hardware | **Implemented and verified** (host) | `bart.hpp::HardwareProfile/classify`; `bart_impl.hpp::classify` (score-based, no device names); `engine.cpp:113–122` builds profile from RHI caps + `hardware_concurrency`; test `bart_capability_tiers_come_from_measured_hardware_not_device_names`. Note: `memoryBudgetBytes` is never populated by the engine (stays 0), so the memory score component is inert in practice. |
+| Settings clamp by capability | **Implemented and verified** (host) | `capability_tier.cpp::applyCapabilityTier` (shadows, shadow size, MSAA, cascades, point lights, SSAO gate + tuning clamps); tests `capability_tier_*` (9 cases). Clamp-down only, logged. |
+| Adaptive resolution controller | **Implemented and verified** (host) | `bart_impl.hpp::AdaptiveController::update` (asymmetric EMA α=0.35/0.08, deadband, cooldown, severe bypass ×1.25, thermal penalty, Warm ×0.95); tests `bart_adaptive_controller_respects_budget_deadband_and_cooldown`, `bart_adaptive_state_never_leaves_the_configured_range`, `bart_thermal_pressure_forces_adaptation_even_inside_the_deadband`. |
+| Scaled HDR targets + reconstruction pass | **Implemented and verified** (host) | `renderer.cpp::createSceneTargets` (scale clamp 0.25–1.0), `buildFrameGraph` pass `bart.reconstruct`, `drawBartReconstructionPass`; tests `renderer_bart_scales_scene_and_reconstructs_before_post`, `renderer_bart_disabled_preserves_native_path`. |
+| Perceptual detail selection | **Implemented but incompletely verified** | `bart_impl.hpp::perceptualDetail` (distance/screen-radius/triangle-pixels/importance/selection); `renderer.cpp::computePerceptualDecisions`; tests `bart_perceptual_detail_protects_selection_and_reduces_invisible_cost`, `renderer_bart_perceptual_lod_uses_real_mesh_and_protects_selection`. Heuristic, not error-metric-driven; no LOD hysteresis; device visual quality unverified. |
+| Mesh LOD generation (vertex clustering) | **Implemented and verified** (host, algorithm only) | `bart_mesh.hpp::generateLod` (grid weld, degenerate removal, normal rebuild, honest `generated=false`); `asset_database.cpp:640 meshLod` (lazy cache keyed `(id<<8)|lod`); test `bart_mesh_lod_generates_real_reduced_geometry`. No UV/seam preservation, no error bound; **generated synchronously on the render thread** at first request. |
+| Spatial reconstruction (GPU) | **Implemented but incompletely verified** | `bart_spatial.frag` (Catmull-Rom 16-tap, cross-neighbour clamp, luma-preserving sharpen); CPU reference `bart_impl.hpp::upscaleSpatial`; test `bart_spatial_reconstruction_is_deterministic_and_measures_quality`. **HDR clamp bug** (§2.6-D2); GPU output never visually validated. |
+| Temporal reconstruction | **Experimental** | `bart_temporal.frag` (camera reprojection from depth, 3×3 clamp, 2% relative depth rejection, `uHistoryWeight≤0.95`); `renderer.cpp` ping-pong `bartColor_[2]`, `bartPreviousViewProj_`, `resetBartHistory()`; test `renderer_bart_temporal_path_uses_history_and_resets_honestly`. Off by default (`TechniqueToggles::temporalReconstruction=false`). No jitter/motion vectors/previous depth/cut detection (§2.6-D3). |
+| Reconstruction backend resolver + AI gate | **Implemented and verified** (host) | `bart_impl.hpp::resolveBackend`; `AiBackendStatus` defaults `compiled=false, modelLoaded=false`; test `bart_technique_toggles_are_independent_and_never_simulate_ai`. No runtime/model ships — honest by construction. |
+| Role-aware texture uploads | **Implemented and verified** (host) | `asset_database.cpp:575 texture(device,id,role)` (per-role key, `textureRoleIsSrgb`, mipmaps, counters `srgbTextureCount_`/`mipmappedTextureCount_`); test `bart_texture_roles_distinguish_color_from_data`. |
+| GPU frame-time measurement | **Missing** (injection contract only) | `engine.hpp:125 setGpuFrameTime`; `bart.hpp::FrameTelemetry.gpuFrameMs`; only caller outside tests is none (grep). No `glGenQueries`/`QueryCounter`/`EXT_disjoint_timer_query` anywhere; `GlApi` table has no query entry points. |
+| Thermal sensing | **Missing** (injection contract only) | `bart.hpp::ThermalProvider`; `engine.hpp:119 setThermalProvider`; `engine.cpp:441` sets `thermal = Unknown` each frame. No `AThermal*`/`PowerManager` code in C++ or Kotlin (grep). |
+| Governor outputs: shadow scale / mip bias / reduced shadows / reduced post | **Partially implemented — computed, not wired** | `bart_impl.hpp` computes them; grep of `renderer.cpp` shows **zero consumers** of `shadowResolutionScale`, `textureMipBias`, `reducedShadows`, `reducedPost` (§2.6-D1). |
+| Governor output: SSAO reduction | **Implemented and verified** (host) | `renderer.cpp:643 resolveSsaoQuality` consumes `reducedSsao`; `ssao.hpp::resolveQuality` (one tier, never below Low); tests `ssao_quality_resolution_is_explicit_and_reduces_under_bart_pressure`, `renderer_ssao_explicit_quality_is_honoured_and_reduces_under_bart_pressure`. |
+| MSAA + BART coexistence | **Implemented but incompletely verified** | `renderer.cpp::resolveSceneTarget` before bloom/reconstruct/post; `gl_device.cpp:422 resolveFramebuffer` (colour LINEAR, depth NEAREST, separate blits); tests `renderer_bart_and_msaa_resolve_together_before_reconstruction`, `renderer_msaa_resolves_before_post_and_falls_back_when_unsupported`. ES 3.0 blit rules (identical rects, matching formats, NEAREST depth, non-MSAA destination) are satisfied by construction [R20]; real-driver behaviour unverified. |
+| Telemetry / JSON | **Implemented and verified** (host) | `RenderStats::bart*` fields; `engine.cpp:606–623 stats["bart"]` (enablement, tier, scale, extents, backend, reason, perceptual counts, adaptations, thermalThrottles, gpuFrameMs, presentMs); test coverage via `test_native_bridge.cpp` (injects `setGpuFrameTime(12.5)`). No percentiles, no per-pass GPU times, no decision journal. |
+| CPU quality/work benchmark | **Implemented and verified** (host) | `bart_impl.hpp::runReconstructionBenchmark/makeReferenceImage/imageMetrics`; test `bart_benchmark_reports_measured_quality_and_modelled_work_separately`; numbers in `docs/BART.md` §4 (PSNR 21.96/22.01/19.58 dB at 0.75/0.50/0.35; "modelled GPU work" explicitly not a GPU timing). |
+| BART master default | **Implemented and verified** | `RenderSettings::bartEnabled=false` (pre-BART path preserved); test `renderer_bart_disabled_preserves_native_path`; 40-event GL sequence test unchanged with BART off. |
+
+### 2.3 Rendering architecture inventory (BART-relevant)
+
+| Component | Status | Evidence |
+| --- | --- | --- |
+| RHI device/resource layer | Implemented and verified (host) | `rhi/rhi.hpp` (generation-checked handles, shared desc validation, `DeviceStats` incl. `textureBytes`/`bufferBytes`), GL + null backends; `test_rhi.cpp`. |
+| Command lists | Implemented and verified (host) | `rhi/cmd_list.hpp`, `gl_cmd_list.cpp`, `null_cmd_list.hpp`; 40-event GL call-sequence regression test `renderer_gl_call_sequence_is_stable`. |
+| Render graph | Implemented but incompletely verified | `rhi/render_graph.hpp`: declaration validation, stable Kahn topological order, execution, introspection, transient pool. **Does not bind framebuffer targets, does not cull unused passes, does not alias transients by lifetime**; the renderer owns all targets explicitly and the transient pool is unused by the renderer. Cross-frame history must be imported (documented in the header). |
+| HDR pipeline | Implemented and verified (host) | RGBA16F scene target + Depth24, ACES + sRGB in `post.frag`, LDR fallback; tests `renderer_hdr_target_uses_rgba16f_and_post_resolves_it`, `renderer_falls_back_to_ldr_when_hdr_is_unavailable`. |
+| Post chain (bloom/exposure/FXAA) | Implemented and verified (host) | Half-res separable bloom; FXAA after tone map into LDR target; tests `renderer_bloom_can_be_toggled_off`, `renderer_fxaa_can_be_toggled_as_post_chain_pass`. **Bloom reads the scaled scene colour (pre-reconstruction); FXAA/TAA interaction is unmanaged** (both can run; no policy). |
+| Cascaded shadows (1–4) | Implemented but incompletely verified (device pending) | `renderer.cpp::computeShadowCascades` (practical log/uniform blend, texel-snapped `ShadowMap::lightMatrix`), `drawShadowPass` per cascade; tests `renderer_supports_four_shadow_cascades_with_stable_splits`, `shadow_light_matrix_texel_snap_is_stable`. On PR #4 line only. |
+| Shadow caster culling (P1.5) | Implemented and verified (host) | Light-frustum AABB culling, `stats.shadowCulled`; 2 tests; measured 12%@1k / 23%@4k casters skipped on host (`INTEGRATION_LOG.md`). |
+| SSAO (P1.10) | Implemented but incompletely verified (device pending) | `ssao.hpp` + `ssao.frag`/`ssao_blur.frag`; depth-only prepass, half-res AO, bilateral upsample, ambient-only multiply on unit 8; 12 tests; `docs/SSAO.md`. **Present on this branch, absent on `main`.** |
+| PBR variants / uniform blocks | Implemented and verified (host) | 16-entry lazy variant cache keyed by texture presence; std140 frame/material/object blocks; tests `renderer_compiles_one_pbr_variant_per_texture_combination`, `renderer_uploads_frame_constants_through_one_uniform_block`. |
+| Skinning / animation | **Missing** | glTF importer has no skin/joint/weight handling (grep); `docs/ARCHITECTURE.md` "No skeletal animation… yet"; roadmap P5.3. **Consequence: skinned motion vectors cannot be implemented in P2; rigid+camera motion only (§5-D).** |
+| Transparent-object pass | **Missing** | Forward opaque pass + blended editor overlays only; no sorted transparency. Reactive/transparency masks are forward-looking hooks, not current inputs. |
+| GPU timer queries | **Missing** | No query entry points in `GlApi`; no RHI query API. |
+| MRT / multiple colour attachments | **Missing** (RHI is single-colour) | `FramebufferDesc` has one `color`; `glDrawBuffers` exists in the `GlApi` table but is unused. ES 3.0 supports ≥4 draw buffers, so velocity MRT is feasible but requires an additive RHI change. |
+| Texture compression | **Missing** (awareness needed by BART) | Uploads are RGBA8/RGBA16F; no ETC2/ASTC path. ETC2 is core ES 3.0; ASTC needs extension probing. Full compression pipeline is P4 asset work; BART needs capability + memory awareness only. |
+
+### 2.4 Validation inventory
+
+| Asset | Verified state |
+| --- | --- |
+| Host suite | 205 cases on HEAD (this session). BART-specific: 10 unit tests in `test_bart.cpp` + 5 renderer integration tests (`renderer_bart_*`) + 2 SSAO/BART interaction tests. `docs/BART.md`'s "14 BART-focused tests" predates SSAO; the precise current count is 17 BART-touching cases. |
+| Sanitizers | CI: TSan and ASan+UBSan (leak detection on) green on `c908718` and `main` `775cfa6` (§0.2). Workflow is advisory (not a merge gate), no suppressions. |
+| GL isolation gate | Green; pinned exceptions documented (`shader.*` removed from pinned list at P0.2d). |
+| Android CI | Per-commit debug APK + rolling tags; host tests + Kotlin unit tests run in the same job; APK contents verified (badging, ABI, shaders). |
+| ARM64 ABI check | `scripts/verify-arm64-abi.sh` (compile/link/JNI-export check, not a device test). |
+| Shader validation | Shaders validated with glslang in earlier milestones (`docs/ROADMAP.md`); host tests assert shader-source properties (e.g. `ssao_shader_sources_stay_honest`). No GPU compile in this session. |
+| Device benchmark procedure | Defined but **not executed**: `docs/BART.md` §4 "Physical device — Not run", `docs/SSAO.md` §7 checklist. |
+| Visual golden images | **Missing** — no capture/regression harness exists. |
+
+### 2.5 Existing roadmap / backlog state
+
+- `backlog.json`: `p1-bart` **done**, `p1-ssao` **done**, `p1-cascaded-shadows` **done** (with
+  device-evidence caveat in the checklist), `p1-render-graph`/`p1-hdr-pipeline`/`p1-post-chain`/
+  `p1-spot-lights`/`p1-shader-variants`/`p1-uniform-blocks`/`p1-msaa-srgb` **done**. Proposed
+  (owner-gated): `p0-reflection`, `p0-binary-serialization`, `graphics-spot-lights` (stale
+  duplicate of done `p1-spot-lights`), `editor-profiler-panel`, `qa-ci-sanitizer-job` (workflow
+  already exists; ledger entry is stale).
+- `M3_MASTER_CHECKLIST.md`: P1.9 BART ◐ (device A/B pending), P1.10 SSAO ◐ (device cost pending),
+  P1.10 IBL ✲, P3.2 TAA ✲. **P2 in the checklist = world-scale** (collision, §1.5).
+- Protected paths (owner approval required to touch): both `CMakeLists.txt`, Gradle files,
+  `core/*.hpp`, `scene/serializer.*`, `docs/adr/**`, verification scripts, `.github/**`,
+  `AGENTS.md`. This is why BART/SSAO are header-only; P2 must respect the same constraint or ask.
+
+### 2.6 Discrepancies between the reported baseline and the verified repository
+
+These are the findings the task explicitly asked for — repository evidence over reported claims:
+
+- **D1 — Governor outputs are partially dead.** `docs/BART.md` lists "resolution/shadow/texture/
+  mip/post decisions" as implemented. The *decisions* are computed
+  (`bart_impl.hpp::AdaptiveController::update`), but the renderer consumes only `renderScale`,
+  `lodBias` and `reducedSsao`. `shadowResolutionScale`, `textureMipBias`, `reducedShadows`,
+  `reducedPost` have **zero consumers** in `renderer.cpp` (verified by grep). Shadow resolution,
+  cascade count, mip bias and post reduction are therefore **not actually adaptive at runtime**.
+  P2.3 must wire them or remove the claim.
+- **D2 — Spatial reconstruction destroys HDR.** `bart_spatial.frag` ends with
+  `color = clamp(sharpened, 0.0, 1.0)` (and the sharpen branch always runs at the default
+  sharpness 0.25). The scene target is RGBA16F linear HDR; the post pass applies exposure + ACES
+  *after* reconstruction. Reconstructed frames therefore lose all values >1.0 before tone mapping
+  — highlights clip and bloom-threshold interplay changes versus the native path. The CPU
+  reference is RGBA8, so the host benchmark cannot detect this. This is a correctness bug, not a
+  tuning issue (P2.4).
+- **D3 — Temporal disocclusion test is approximate.** `bart_temporal.frag` computes
+  `previousDepth = texture(uDepth, historyUv).r` — it samples the **current** depth buffer at the
+  reprojected location, not a previous-frame depth buffer, and compares it to the current pixel's
+  depth. That detects some depth discontinuities but is not a true reprojection-depth test; with
+  no previous depth target and no motion vectors, moving objects ghost. The shader also mixes a
+  bilinearly-sampled *render-resolution* current colour with *output-resolution* history without
+  a proper reconstruction filter. Correctly labelled experimental; P2.5/P2.6 replace it.
+- **D4 — "GPU frame-time monitoring" is injection-only.** The prompt's baseline says "Frame-time
+  monitoring" and the docs say GPU time is "optionally measured (platform timer query)". No
+  platform timer query exists; `setGpuFrameTime` has no production caller. The controller runs on
+  CPU + present interval today (§1.2).
+- **D5 — Thermal is a contract, not a capability.** "Injected thermal telemetry" is accurate;
+  "thermal throttling response" is real *given* a provider, but no provider ships. The engine
+  hard-sets `Unknown` every frame, so thermal logic is dormant on device.
+- **D6 — P1.10 SSAO is implemented** (contrary to "do not assume it is present"): 12 tests, two
+  shaders, graph passes, capability gating and BART one-tier reduction all exist on this branch
+  (`c908718`). It is **not** on `main` (PR #4 open). The governor already has a real SSAO lever.
+- **D7 — Memory-budget tiering is inert.** `HardwareProfile::memoryBudgetBytes` is never set by
+  `Engine::initializeGraphics` (no memory query), so `classify()` always scores 0 for memory.
+  Tiering works but is blind to RAM. P2.8 should feed a real budget (e.g. Android
+  `ActivityManager.MemoryInfo`/`sysconf` or a conservative per-tier constant) — honestly labelled.
+- **D8 — History is destroyed on every scale change.** `createSceneTargets()` destroys and
+  recreates the native-resolution `bartColor_[2]` history targets and resets
+  `bartHistoryValid_` whenever the adaptive scale changes — even though history is at *output*
+  resolution and does not need resizing. This couples resolution adaptation to temporal resets
+  and guarantees instability under an active governor (P2.6/P2.8).
+- **D9 — Editor overlays are upscaled.** Grid, axes, selection bounds and gizmos render into the
+  scaled scene colour and are reconstructed with the scene. Thin 1-px editor lines are exactly
+  the content spatial upscaling damages most; UI should composite at native resolution after
+  reconstruction (§6-N1).
+- **D10 — `docs/BART.md` test count is stale** (14 vs 17 BART-touching cases today) and
+  `docs/STATUS.md` still describes the M1.5 packaging state (it says so itself). Neither is a
+  functional problem; both are ledger-hygiene items for P2.9.
+
+---
+
+## 3. Architectural assessment
+
+### 3.1 How BART integrates today (verified map)
+
+```
+RHI capabilities ─► HardwareProfile ─► bart::classify ─► CapabilityTier (logged)
+        │                                   (memoryBudgetBytes never populated — D7)
+        └─► applyCapabilityTier(settings)  [clamp-down: shadows/MSAA/cascades/lights/SSAO]
+
+Engine::update ─► FrameTimer.rawDelta ─► bartTelemetry.presentMs
+Engine::render ─► lastStats.cpuMilliseconds ─► bartTelemetry.cpuFrameMs
+                  (gpuFrameMs: injection only; thermal: Unknown — D4/D5)
+                          │
+                          ▼
+        bart::AdaptiveController::update (deterministic)
+                          │ QualityDecision
+                          ├─ renderScale ─► createSceneTargets (scaled HDR) ─► graph rebuild
+                          ├─ lodBias ─► computePerceptualDecisions ─► LodProvider ─► AssetDatabase::meshLod
+                          ├─ reducedSsao ─► resolveSsaoQuality (one tier down)
+                          └─ shadowResolutionScale / textureMipBias / reducedShadows /
+                             reducedPost / temporalHistoryValid ─► NOT CONSUMED (D1)
+
+Frame graph (compiled order):
+sky → shadow.directional → [ssao.prepass → ssao → ssao.blur] → opaque → grid → overlay
+    → [bloom] → [bart.reconstruct] → post → [fxaa]
+
+bart.reconstruct: spatial (Catmull-Rom + clamp + sharpen, HDR-clamped — D2)
+                  or experimental temporal (depth reprojection + 3×3 clamp — D3)
+                  ping-pong native-res history; MSAA resolved before reconstruct/post
+post: exposure + ACES + sRGB; reads reconstructed image when active
+```
+
+### 3.2 Strengths (preserve these)
+
+1. **The RHI seam is real.** BART headers include no GL/Vulkan/Metal; all GPU work goes through
+   `rhi::Device`/`CmdList`; the isolation gate enforces it. A Vulkan backend remains a backend,
+   not a rewrite — exactly the owner's policy.
+2. **Determinism as a design rule.** Controller decisions, LOD generation, SSAO kernel and the
+   CPU upscaler are deterministic functions of inputs; the graph's stable topological sort keeps
+   the GL call sequence testable. This is the foundation of a replayable benchmark harness.
+3. **Honest fallbacks everywhere.** No MSAA → single sample; no HDR → LDR; no spatial shader →
+   native; no temporal inputs → spatial; no AI → spatial with reason; no depth textures → no
+   SSAO/shadows. Unsupported paths degrade, never crash.
+4. **Toggles and master-off default.** `bartEnabled=false` preserves the pre-BART frame
+   byte-for-byte (test-pinned). Every technique is independently toggleable.
+5. **A test culture with teeth.** 205 host cases, mock-GL call-sequence pinning, null-backend
+   full frames, sanitizer CI, GL-isolation and policy gates. P2 can extend this machinery rather
+   than invent validation from scratch.
+6. **Clean injection interfaces.** `ThermalProvider`, `LodProvider`, `TextureLookup`,
+   `setGpuFrameTime` — the seams P2 needs already exist; most P2 work is *implementing the other
+   side of contracts that were designed correctly*.
+7. **Header-only discipline under protected build files.** BART/SSAO logic lives in headers
+   compiled through test TUs, avoiding silent build-system changes. P2 should keep this pattern
+   for logic and ask approval only where a new .cpp/third_party is genuinely needed.
+
+### 3.3 Limitations and risks
+
+1. **The render graph is an ordering layer, not a resource manager.** Passes bind their own
+   framebuffers; the transient pool exists but is unused; no lifetime analysis/aliasing; no pass
+   culling. Every BART scale change therefore churns real GPU allocations (D8) and rebuilds the
+   graph. TAAU's extra targets will make this worse unless P2.8 adds pooling.
+2. **Single-colour framebuffers.** No MRT means a velocity buffer needs either an extra geometry
+   pass or an additive RHI change (§5-D). `glDrawBuffers` is already in the function table.
+3. **No query objects.** The RHI has no timestamp/elapsed-query abstraction; adding one is the
+   first P2 deliverable and must be designed backend-agnostically (GL ES EXT, desktop GL core,
+   future Vulkan `vkCmdWriteTimestamp`).
+4. **Controller lives inside the renderer.** `Renderer::render()` both measures and governs;
+   there is no separable "governor" object with a cost model. P2.3 should extract a
+   `bart::QualityGovernor` that consumes a `FrameMeasurement` and produces a `QualityPlan`,
+   keeping `AdaptiveController` as its resolution sub-policy (preserve working code).
+5. **Perceptual model is heuristic.** Distance/screen-radius/triangle-pixel thresholds with magic
+   constants; no geometric error, no hysteresis (LOD can flip per frame), no silhouette error
+   bound. The importance/selection protection is good and should be kept.
+6. **Synchronous LOD generation on the render thread.** First request for a LOD runs
+   `generateLod` + GPU upload inside a draw pass — a guaranteed hitch on first sight of a complex
+   mesh. The job system exists (`core/jobs`) and is unused here.
+7. **Signal conflation** (§1.2) and **dead outputs** (D1) mean the "hardware-aware optimisation"
+   pillar is currently mostly resolution + LOD bias + SSAO tier.
+8. **HDR correctness** (D2) and **temporal approximation** (D3) are the two visual-quality bugs
+   that must be fixed before any quality claim.
+9. **Editor overlays inside the scaled target** (D9) — perceptually wrong place for UI.
+10. **No device feedback loop.** Nothing in the tree captures a frame, a GPU timing trace or a
+    thermal curve on device; the benchmark harness is CPU-only by design (honest, but P2 needs
+    the device side).
+
+### 3.4 Opportunities
+
+- The graph's pass list is already introspectable (`frameGraph().order()`), so **automatic
+  per-pass GPU instrumentation** can wrap every pass lambda with a query pair without touching
+  pass bodies — a small change with large diagnostic payoff (P2.1).
+- `DeviceStats` already counts texture/buffer bytes — a real foundation for memory telemetry
+  (P2.8), distinct from bandwidth estimation.
+- The SSAO prepass proves the "extra geometry pass into a shared depth target" pattern; a
+  velocity prepass can reuse it, and the two can later fuse into one MRT prepass (P2.5).
+- The variant system (16 lazy PBR variants) is a ready-made substrate for material quality tiers
+  (P2.3/P2.8) without a shader graph.
+- The `LodProvider` seam means a better simplifier (meshoptimizer) can be swapped in without
+  touching renderer code (P2.7).
+
+---
+
+## 4. Technical gap analysis (ranked by impact × leverage)
+
+| # | Gap | Current state | Target state | Impact | P2 stage |
+| --- | --- | --- | --- | --- | --- |
+| G1 | GPU execution visibility | No queries; CPU+present conflation | Async per-pass + per-frame GPU timing, disjoint-safe, GPU/CPU-bound classification | Critical — every quality decision depends on it | P2.1 |
+| G2 | Governor completeness | 5 of 8 decision fields dead; no cost model | Unified cross-pass governor with measured costs, priorities, floors, hysteresis | Critical — turns BART into a coordinator | P2.3 |
+| G3 | HDR reconstruction correctness | [0,1] clamp before tone map | HDR-preserving (pre-exposed) reconstruction + controlled sharpening | High — visible quality bug | P2.4 |
+| G4 | Production temporal reconstruction | Experimental camera-only blend | Jitter + velocity + history confidence + cut detection (mobile-first TAAU) | High — the flagship BART capability | P2.5/P2.6 |
+| G5 | Thermal intelligence | Contract only | Native AThermal adapter + proactive headroom policy | High on mobile — sustained performance | P2.2 |
+| G6 | Geometry error intelligence | Heuristic clustering, sync generation | Error-driven LOD (QEM-class), async/import-time, hysteresis | High — perceptual geometry pillar | P2.7 |
+| G7 | Memory/bandwidth discipline | Target churn, no pooling, inert memory tier | Target pool, history persistence, format intelligence, honest estimates | High — TAAU feasibility on 4 GB devices | P2.8 |
+| G8 | Device evidence & visual validation | None | Repeatable benchmarks, captures, metrics, A/B, soak, sign-off | Critical for credibility — "measurable" is a BART requirement | P2.9 |
+| G9 | Material/shading adaptivity | Global variants only | Per-object material tiers, mip/anisotropy policy, cost-aware | Medium | P2.3/P2.8 |
+| G10 | UI compositing | Overlays upscaled with scene | Native-res overlay compositing after reconstruction | Medium (editor UX) | P2.4/P2.6 |
+| G11 | Telemetry depth | Scalars only | Percentiles, per-pass GPU, decision journal, replay | Medium — enables G1/G2/G8 | P2.1 |
+| G12 | Optional AI reconstruction | Honest gate, no runtime | Measured feasibility decision; production only if it beats TAAU | Low priority — optional | P2.10 (optional) |
+
+---
+
+## 5. Research findings
+
+Each area below separates **established technique** (spec/paper/mature implementation) from
+**experimental/speculative**, states what it means for *this* repository, and gives a
+recommendation. Sources are in Appendix A (R-refs).
+
+### 5.A Real GPU performance intelligence
+
+**Established.**
+- `EXT_disjoint_timer_query` (OpenGL ES extension #150, written against ES 2.0+, complete,
+  version 9, 2020) provides `GenQueriesEXT/BeginQueryEXT(TIME_ELAPSED_EXT)/EndQueryEXT/
+  QueryCounterEXT(TIMESTAMP_EXT)/GetQueryObjectuivEXT(QUERY_RESULT_AVAILABLE_EXT/
+  QUERY_RESULT_EXT)/GetQueryObjectui64vEXT` and the `GPU_DISJOINT_EXT` latch [R1]. Key semantics
+  verified from the spec text:
+  - Results are **asynchronous**: poll `QUERY_RESULT_AVAILABLE_EXT` first; reading the result of
+    a pending query forces completion "within a finite amount of time" — i.e. a stall. Never
+    block on the current frame's queries.
+  - **Disjoint events** (e.g. GPU power-state changes on mobile) invalidate all timings since the
+    last `GPU_DISJOINT_EXT` read; the latch clears on read. Any robust design must check it every
+    poll and discard affected samples.
+  - On tilers, "fully realized" may mean *tile memory*, not system memory — elapsed times measure
+    what the driver considers the pass boundary; per-pass numbers on tilers are indicative, not
+    identical to desktop semantics.
+  - Minimum 30 counter bits when non-zero; a zero bit count means "no useful information" — probe
+    `QUERY_COUNTER_BITS_EXT` and treat 0 as unsupported.
+  - Reusing a query object before retrieving its result loses the earlier result — a ring of
+    in-flight queries (N-frame latency) is required, not a single query.
+- Desktop OpenGL: timer queries are core since GL 3.3 (`ARB_timer_query` lineage,
+  `glGenQueries/glQueryCounter(GL_TIMESTAMP)/glGetQueryObjectui64v`); the same ring/disjoint
+  architecture applies (disjoint is less common on desktop but the abstraction should still
+  model it). Future Vulkan: `vkCmdWriteTimestamp` + query pools map onto the same RHI interface.
+- **GPU-bound vs CPU-bound classification** is standard practice: compare filtered GPU execution
+  time against filtered CPU submission time and the frame budget. Resolution scaling only helps
+  when GPU-bound; when CPU-bound, reduce submission-side work (draws, casters, LOD) instead.
+- **Memory/bandwidth reality on ES**: there is no portable bandwidth counter. What is honestly
+  available: `DeviceStats` resource bytes (already implemented), format-aware render-target size
+  computation, and *estimated* bandwidth from pass input/output sizes (e.g. a full-screen pass at
+  W×H reading N taps ≈ W·H·N·bytesPerPixel of traffic, labelled as a model). Vendor counters
+  (Mali Streamline, Adreno GPU profiler) exist but are external profiling tools, not runtime API.
+
+**Applicability to this repo.** The `GlApi` X-macro table makes adding the EXT entry points
+mechanical; `eglGetProcAddress` + `libGLESv3.so` fallback loading already exists
+(`android_platform.cpp`). Extension presence must be probed via `glGetString(GL_EXTENSIONS)`
+(ES 3.0: `glGetStringi`/`GL_NUM_EXTENSIONS`) — the current `queryCapabilities()` does not read
+the extension string at all, so P2.1 adds that. Availability is **device-dependent**: some Mali
+and Adreno drivers expose `EXT_disjoint_timer_query` (or the older
+`EXT_disjoint_timer_query_webgl2` variant on WebGL2 stacks), some expose nothing. The A17's
+Mali-G68 MP2 [R19] must be probed at
+runtime, never assumed. Fallback ladder: (1) EXT elapsed queries per pass; (2) timestamp pairs
+around the whole frame; (3) CPU submission + present-interval heuristics with explicit
+"GPU time unknown" telemetry (today's behaviour, honestly labelled).
+
+**Recommendation.** P2.1: an RHI `GpuTimer` abstraction (query ring, async poll, disjoint latch,
+capability flag), automatic per-pass instrumentation by wrapping graph pass lambdas, a
+`FrameMeasurement` struct (cpu/gpu/present, per-pass gpu, percentiles p50/p95/p99 over a 120-frame
+ring, confidence/staleness flags), and a GPU/CPU-bound classifier feeding the governor. Measure:
+whole scene, shadow cascades, SSAO trio, opaque, bloom, reconstruct, post, fxaa. Do **not** claim
+bandwidth measurement; expose *estimated* pass traffic separately labelled.
+
+### 5.B Native Android thermal intelligence
+
+**Established (API levels verified against the NDK reference [R2]):**
+- `AThermal_acquireManager`, `AThermal_getCurrentThermalStatus`,
+  `AThermal_registerThermalStatusListener`/`unregister`, `AThermal_releaseManager`: **API 30**.
+- `AThermal_getThermalHeadroom(manager, forecastSeconds)`: **API 31** (not 30 — a common
+  misconception). Semantics that matter:
+  - Tracks **slow-moving skin-temperature sensors**, not GPU temperature. Polling faster than
+    ~1 Hz can return **NaN**; the system needs several seconds of samples before forecasting
+    works (until then it returns current headroom regardless of `forecastSeconds`).
+  - Returns a non-negative float: **1.0 = the SEVERE throttling threshold**; >1.0 possible with
+    no implied mapping; NaN when unsupported or over-polled. It is a forecast of *system*
+    throttling (CPU, GPU, other subsystems), not a GPU thermometer.
+- `AThermal_getThermalHeadroomThresholds`: per-status thresholds (OEM-defined; conservative
+  minimum across sensors on older devices; cached before API 36).
+- `AThermal_registerThermalHeadroomListener`/`unregister`: **API 36**; callbacks run on the
+  **system binder thread pool**, fire only on significant throttling/threshold changes, and do
+  **not** replace periodic `getThermalHeadroom` polling for forecast monitoring.
+- Status enum: NONE(0), LIGHT(1), MODERATE(2), SEVERE(3), CRITICAL(4), EMERGENCY(5), SHUTDOWN(6),
+  ERROR(−1).
+
+**Applicability.** minSdk is 26, so every thermal call needs runtime API-level gating. The clean
+pattern that matches this repo's style: a `platform/android_thermal.{hpp,cpp}` adapter that
+`dlopen`/`dlsym`s `libandroid.so` symbols (the same loader philosophy as `GlApi`), checks
+`android_get_device_api_level()`, and implements `bart::ThermalProvider`. Mapping proposal:
+NONE→Nominal, LIGHT→Warm, MODERATE→Throttling, SEVERE→Throttling, CRITICAL/EMERGENCY/SHUTDOWN→
+Critical, ERROR/unsupported→Unknown. Headroom adds a *proactive* channel: a filtered trend of
+`getThermalHeadroom(10)` sampled at 1 Hz lets the governor tighten the budget *before* status
+escalates (e.g. headroom >0.8 sustained → pre-emptive one-step budget reduction), with hysteresis
+so noisy/NaN data never causes oscillation. Listener callbacks write an atomic status; the render
+thread reads it — no locks on the frame path. Lifecycle: acquire on engine init, unregister +
+release on shutdown; the adapter must tolerate absence (API <30, OEM-disabled, `ENOSYS`).
+
+**Recommendation.** P2.2. Keep the BART core platform-free (it already is): the core consumes
+`ThermalState` + an optional `ThermalHeadroom` struct; only the adapter knows Android. Do not
+overreact: headroom is a forecast, NaN is normal, and status changes are the authoritative
+throttle signal. Device validation requires a sustained-load soak recording status/headroom vs
+governor decisions (§9).
+
+### 5.C Unified cross-pass quality governor
+
+**Established.** Adaptive quality governance with per-technique cost/benefit models, priority
+ordering, quality floors, hysteresis and cooldowns is standard engine practice (the prompt's
+policy list is sound). The research contribution here is architectural, not algorithmic:
+- A **cost model** per technique: measured GPU ms per pass (P2.1) at each quality level, cached
+  per device/tier, with a fallback analytic model (pixels × taps × bytes) when unmeasured.
+- A **visual-importance model**: screen-space coverage, selection/gameplay importance (already in
+  `DrawItem`), silhouette sensitivity, UI proximity. BART already has the inputs.
+- A **budget allocator**: given GPU/CPU/memory/thermal budgets, choose the quality vector that
+  maximizes estimated perceptual value. A greedy marginal-benefit allocator (drop the
+  lowest-value-per-ms lever first) is deterministic, explainable and testable — preferable to a
+  black-box optimizer. Separate budgets per resource class (GPU ms, CPU ms, bytes, thermal
+  headroom) as the prompt suggests.
+- **Hysteresis/cooldowns/floors**: keep the existing deadband/cooldown machinery; extend it from
+  "scale only" to every lever; never cross a developer floor; never switch techniques every frame.
+
+**Repo-specific findings.**
+- The governor's levers already partially exist: `shadowCascades` (1–4), `shadowMapSize`,
+  `ssaoQuality` (tiers), `msaaSamples`, `fxaaEnabled`, `bartMinScale/MaxScale`, LOD bias,
+  `textureMipBias` (dead, D1). P2.3 wires them into one decision object.
+- **FXAA × temporal**: FSR2's guidance is that temporal reconstruction replaces a separate AA
+  pass [R3]; SGSR2 likewise outputs the final AA'd image [R5]. Running FXAA *after* a good TAAU
+  double-filters edges (softening) and costs a full-screen pass; running it *before* is pointless.
+  But a blanket "FXAA off when temporal" rule is wrong for the fallback path: when TAAU falls back
+  to spatial (history invalid, unsupported), FXAA is the only AA. Recommended policy: governor
+  selects an **AA mode** = {None, FXAA, TAAU, MSAA}; TAAU active ⇒ FXAA off by default (developer
+  override allowed); spatial fallback ⇒ FXAA available; MSAA and TAAU are mutually exclusive by
+  default (TAAU supersedes MSAA; MSAA remains for the native path). This is a policy with
+  fallbacks, not a blanket rule.
+- **SSAO** is already integrated (P1.10) with a one-tier BART reduction — P2.3 generalizes this
+  pattern (cost-aware tier selection) instead of rebuilding it.
+- **Bloom placement**: FSR2 recommends bloom after upscaling [R3]; the current pipeline runs bloom
+  on the scaled scene (cheaper, but bloom operates at render resolution). This is a legitimate
+  cost/quality trade, not a bug; P2.4 should measure both placements and let the governor choose
+  (cheap bloom at render res on low tiers, post-upscale bloom on high tiers).
+
+**Recommendation.** P2.3: extract `bart::QualityGovernor` (deterministic, host-testable) consuming
+`FrameMeasurement` + `ThermalInput` + `SceneImportance` and emitting a `QualityPlan` (resolution,
+AA mode, reconstruction backend, cascades, shadow size, SSAO tier, material tier, LOD bias, mip
+bias, post flags). Keep `AdaptiveController` as the resolution sub-policy initially; wire every
+plan field to a real renderer consumer (fixing D1) with a test per lever. Developer constraints:
+floors/ceilings/locked levers per tier, exposed through `RenderSettings` additions (additive,
+default-preserving; no serialization change).
+
+### 5.D Advanced temporal reconstruction / TAAU
+
+**Established — the reference implementations and what they actually require:**
+
+*AMD FSR2 (2.2.1, MIT) [R3][R4]* — studied in detail:
+- Inputs: render-res colour (linear HDR supported), render-res depth (inverted/infinite
+  recommended), **motion vectors** in screen-space pixel range `<-w,-h>..<w,h>` at render res
+  (16-bit internal precision), optional **reactive mask** (R8) for particles/alpha-blended content
+  that leaves no depth/velocity footprint, optional **transparency & composition mask**, optional
+  1×1 exposure. Motion vectors must be **unjittered** unless a cancellation flag is set.
+- **Jitter**: Halton(2,3) sub-pixel offsets applied to the projection of *all* rendering;
+  sequence length `ceil(8·n²)` for scale factor n (Quality 1.5×→18, Performance 2×→32); never a
+  null jitter vector; the dispatch must be told the applied jitter.
+- Algorithm: luminance pyramid → reconstruct & dilate (closest-depth velocity dilation) → depth
+  clip → locks → **reproject & accumulate** (Lanczos-like upsample of current, YCoCg bounding-box
+  colour rectification of history, disocclusion masking, shading-change detection, lock-based
+  stability) → **RCAS** sharpening at presentation res.
+- **Camera jump cuts**: explicit `reset` flag clears history.
+- **Mipmap bias**: `log2(render/display) − 1` (e.g. −2.0 at 2×) to restore texture detail.
+- **Memory**: ~115 MB working set / ~90 MB persistent at 1080p Quality on desktop DX12 — far too
+  heavy for a 4 GB phone; a mobile TAAU must be an order of magnitude leaner.
+- **Hard constraint for this repo**: FSR2 is HLSL **compute** (CS_6_2/6_6), requires typed UAV
+  load and R16G16B16A16_UNORM; backends are DX12/Vulkan. **GL ES 3.0 has no compute shaders**, so
+  FSR2 cannot be integrated directly. It is an algorithmic reference, not a drop-in. (Its
+  fragment-shader-reimplementable ideas — YCoCg clipping, velocity dilation, reactive masks,
+  jitter conventions, reset semantics — are what P2 borrows.)
+- Placement guidance: SSAO/reflections/denoisers before upscaling; tonemap/bloom/grain after [R3].
+
+*Qualcomm Snapdragon GSR (BSD-3-Clause) [R5][R6]* — the mobile-first reference:
+- **SGSR1**: single-pass fragment shader, 12-tap Lanczos-like scaling + adaptive sharpening,
+  one input texture, designed for Adreno tiling; UI recommended at device resolution.
+- **SGSR2**: temporal upscaler with a **2-pass fragment-shader variant recommended for mobile**
+  (no compute required): a *Convert* pass (depth clip from current + reprojected previous depth,
+  luma history, edge/highlight bits) and an *Upscale* pass. Inputs: colour, depth, **velocity for
+  dynamic objects only — zero for static objects** (camera motion comes from a
+  `clipToPrevClip = prevViewProj · inverse(currentViewProj)` matrix, exactly the depth-reprojection
+  idea BART's experimental shader already uses), pre-exposure ratio, `reset` flag, `bSameCamera`
+  stillness test. Internal targets: MotionDepthClip RGBA16F + luma R32UI at render res; history
+  ping-pong. This validates a **hybrid velocity model** (camera-from-depth + per-object velocity
+  only where objects move) as the right mobile architecture — much cheaper than full-screen
+  per-pixel velocity for everything.
+
+**What a production BART TAAU needs (synthesis for this forward ES 3.0 renderer):**
+1. **Motion vectors**: rigid per-object velocity from previous/current model matrices (runtime
+   `prevModel` per entity; **no serialization change**); camera/background velocity from
+   `clipToPrevClip` depth reprojection (SGSR2-style). Skinned-mesh velocity is **deferred**: the
+   engine has no skinning/animation system yet (P5.3); the velocity buffer format and shader
+   interface must be designed so skinned velocity can be added later without rework. Velocity
+   dilation (closest-depth 3×3) handles thin geometry. Format: RG16F at render res (ES 3.0
+   renderable with the same float-colour gate as the HDR target), encoded/decoded with an explicit
+   convention (pixel-space, unjittered, current→previous).
+2. **Jitter**: Halton(2,3), phase count from scale (`ceil(8/scale²)` capped, e.g. 32), applied to
+   the projection for scene rendering; unjittered matrices for velocity and reprojection; jitter
+   phase resets deterministically on history reset; jitter disabled entirely when temporal is off
+   (stable behaviour on toggle).
+3. **History validation**: previous-depth reprojection test (keep a previous-depth copy or use
+   SGSR2's depth-clip formulation), velocity divergence, YCoCg **variance clipping** (γ-adjustable
+   box) instead of plain min/max clamp, history-confidence accumulation, reactive-mask hook
+   (optional input; no transparency pass exists yet, so the hook ships unused-but-tested),
+   pre-exposure to keep HDR history in range and make exposure changes history-safe.
+4. **Camera transitions**: automatic cut detection (view-proj delta threshold, position teleport,
+   projection/FOV change, viewport resize, scene load) → history reset; first frame renders
+   current-only. The manual `resetBartHistory()` remains as the explicit override.
+5. **Quality targets**: ghosting bounded on disocclusion, no shimmer in static scenes, stable
+   slow/fast camera motion, thin geometry/foliage handled by dilation + variance clip, specular
+   highlights preserved by pre-exposure + YCoCg clipping (not RGB clamp).
+6. **Memory discipline**: history at output res (2× RGBA16F ≈ 40 MB at 1080×2340; R11G11B10F
+   option ≈ 20 MB with pre-exposure, quality to be measured), velocity + luma + depth-clip at
+   render res (≈ 10 MB at 0.67 scale). History must **survive scale changes** (fix D8) — only
+   render-res inputs resize.
+7. **TAA mode**: at scale 1.0 the same pipeline is a pure temporal AA (temporal supersampling
+   with `maxScale>1` remains possible later) — one architecture, two modes.
+
+**Experimental/speculative**: lock-based stability (FSR2 "locks") and luminance-pyramid shading
+change detection are effective but add passes/memory; start with variance clipping + confidence
+and add locks only if measured ghosting demands them. Neural temporal reconstruction is out of
+scope (§5.I).
+
+**Recommendation.** P2.5 (velocity/jitter/cut infrastructure) then P2.6 (SGSR2-inspired 2-pass
+fragment TAAU with FSR2-grade history validation). Do **not** port FSR2 wholesale (compute-only,
+desktop memory budget). Do **not** keep the experimental shader as the production path. FXAA
+policy per §5.C. Device acceptance: temporal-stability and ghosting metrics (§9), not PSNR alone.
+
+### 5.E Advanced spatial reconstruction
+
+**Established.**
+- Current BART spatial path: Catmull-Rom 16-tap + cross-neighbour clamp + restrained luma-only
+  sharpen — a reasonable baseline, but with the HDR clamp bug (D2) and a fixed sharpen amount.
+- **EASU/RCAS (FSR1, MIT)** [R7] — verified against `ffx_fsr1.h`: EASU is a single-pass,
+  directionally/anisotropically adaptive radial Lanczos-2 approximation (12-tap kernel, 1×–4×
+  area scaling) whose ringing is removed by clamping output to the min/max of the nearest 2×2
+  input neighbourhood — the same clamp idea BART already uses. RCAS solves for the maximum
+  local sharpness before clipping, has a built-in noise-limiting path (`FSR_RCAS_DENOISE`),
+  takes sharpness in stops (0 = maximum, each stop halves it) and is a non-scaling pass applied
+  after EASU. FSR2's RCAS description confirms the 5-tap cross, the no-clipping weight solve and
+  the MSAA-input stabilization trick [R3]. **Design caveat:** FSR1's own integration guidance
+  targets post-tonemap [0,1] LDR input ("best to apply EASU ... after tonemapping but before
+  film grain or composite of the UI") [R7]; BURHAN reconstructs *before* ACES post, so P2.4
+  follows the FSR2/SGSR pre-exposed linear-HDR convention instead — a deliberate adaptation of
+  the filter math, not a literal port of FSR1's pipeline placement.
+- **SGSR1 (BSD-3)** [R5]: single-pass 12-tap Lanczos-like + adaptive sharpen, explicitly designed
+  for mobile tiling and power — the strongest mobile reference for a *combined* upscale+sharpen
+  pass.
+- HDR handling: reconstruction must operate in linear HDR with **pre-exposure** (divide by a
+  stable exposure estimate, reconstruct, multiply back) so sharpening/clipping behave well and
+  history stays in range; FSR2 requires linear HDR input and handles exposure internally [R3].
+
+**Applicability.** A modular reconstruction ladder fits the existing `ReconstructionBackend`
+enum and `resolveBackend` seam: None (native) → SpatialFast (bilinear/Lanczos-lite, lowest tier)
+→ SpatialQuality (EASU-style edge-adaptive + optional RCAS) → Temporal (P2.6) → LocalAi (gated).
+Sharpening must be controlled: RCAS-style local-contrast solve with a sharpness ceiling and
+noise detection beats the current fixed `amount·(center−blur)` unsharp mask, which can amplify
+noise and halo on high-contrast edges. Ringing suppression: keep the neighbourhood clamp but in
+pre-exposed space; chroma preservation: keep the luma-delta approach. Split vs combined passes:
+on mobile tilers a single combined pass saves a full-screen round-trip (SGSR1's design point);
+RCAS as a separate pass is justified only when sharpening must run at output res after temporal
+(FSR2's placement). Recommend: combined edge-adaptive upscale+sharpen for the spatial path;
+optional separate RCAS after TAAU (TAAU output is already at output res, so a light RCAS is cheap).
+
+**Recommendation.** P2.4: fix HDR (pre-exposure, remove [0,1] clamp), upgrade the filter to an
+EASU-style edge-adaptive reconstruction with a deterministic CPU reference, add RCAS-style
+sharpening with a noise/halo guard, expose sharpness as a setting, and benchmark PSNR/SSIM/FLIP +
+measured GPU cost at scales 0.5/0.67/0.75/1.0 against the current shader. Keep the CPU reference
+for host tests; extend it to float HDR so D2-class bugs become testable.
+
+### 5.F Perceptual geometry and advanced LOD
+
+**Established.**
+- **QEM (Garland & Heckbert, SIGGRAPH 97)** [R8][R9]: iterative vertex-pair contraction with a
+  4×4 quadric error matrix per vertex (10 floats); contracts arbitrary pairs (aggregation,
+  non-manifold support); fast (70k→100 faces in ~15 s in 1997) and high-fidelity. The Vis 98
+  extension [R10] generalizes quadrics to **attributes** (colour, texture, normals) — the basis of
+  seam-aware simplification; the thesis [R11] is the full treatment. (Both are listed on the
+  author's project page [R9] and were **not** re-read for this report; the practical embodiment
+  relied on here is meshoptimizer's attribute-weighted simplifier [R12].) The SIGGRAPH 97 paper
+  itself — read directly — already preserves normal/colour/texture discontinuities via
+  heavily-weighted constraint quadrics (§6), and characterizes **vertex clustering**
+  (Rossignac–Borrel) as "very general and can be very fast. However, they provide poor control
+  over their results and these results can be of rather low quality" (§2) — exactly the
+  limitation of BART's current `generateLod` (it searches cell sizes to hit a ratio, welds
+  across seams, rebuilds normals).
+- **meshoptimizer (MIT)** [R12]: production C/C++ simplification used by gltfpack:
+  `meshopt_simplify` (topology-aware, preserves attribute seams/borders inferred from the index
+  buffer), `meshopt_simplifyWithAttributes` (normal/UV/colour weights), `meshopt_SimplifyPermissive`
+  + `vertex_lock` for faceted meshes, `meshopt_simplifySloppy` (fast, seam-ignoring — the
+  clustering analogue). Crucially it returns a **normalized error** usable for screen-space LOD
+  selection: `e = distance · tan(fov/2)·2/screenHeight; lod_ok = e·factor ≥ lod_error` — a
+  principled replacement for BART's magic thresholds. It also provides vertex-cache/fetch
+  optimization (relevant to mobile GPUs that transform sequential vertex ranges) and meshlet
+  builders (future GPU-driven work, §5.K).
+
+**Applicability.** The `LodProvider` + `AssetDatabase::meshLod` seam means the simplifier can be
+swapped without renderer changes. Two integration options:
+- **Option A (recommended): adopt meshoptimizer** in `third_party/` (MIT, no runtime deps,
+  amalgamatable). Requires owner approval (new third-party code + `CMakeLists.txt` is protected).
+  Generate LOD chains at **import time** (or async on first request via `core/jobs`), store the
+  per-LOD error, and select LODs by projected screen-space error with hysteresis. Keep the
+  existing clustering generator as the zero-dependency fallback and for tiny meshes.
+- **Option B: header-only QEM in `bart_mesh.hpp`** (no build change). Reinvents a solved problem;
+  only justified if the owner refuses the dependency. Not recommended given the directive's
+  "adopt, don't reinvent" axiom and meshoptimizer's maturity.
+
+**Hybrid policy.** Clustering (fast, bounded) for runtime emergencies and tiny meshes;
+QEM-with-attributes for authored LOD chains; precomputed LODs preferred over runtime generation;
+importance-aware selection keeps the existing selection/importance protection; shadow passes use
+the same LOD decision (already shared) but may bias coarser (shadow error is less visible);
+LOD transitions get hysteresis (a screen-error band, not a threshold) to stop per-frame popping.
+Geometric error ≠ perceptual error: silhouettes and close-ups need tighter error bounds than
+interior detail — the importance weight and a silhouette term (e.g. error projected against the
+view ray) modulate the threshold. Skinning compatibility is deferred with animation (P5.3); the
+LOD chain format must not assume static positions.
+
+**Recommendation.** P2.7: error-driven LOD with meshoptimizer (Option A, approval-gated), async
+generation, hysteresis, seam/boundary preservation tests, and a measured comparison against
+clustering (triangle counts, Hausdorff-ish error, visual captures). Do not discard the existing
+generator — it remains the fallback and the deterministic host-test reference.
+
+### 5.G Material and shading intelligence
+
+**Established.** Shader permutation/variant selection (already present: 16 PBR variants), mip
+biasing (FSR2's `log2(scale)−1` recommendation [R3]), anisotropic-filtering control, and
+screen-space material importance are standard, low-risk levers. Distant-material simplification
+(drop normal maps / merge metallic-roughness to constants beyond a screen-size threshold) is a
+common mobile optimization. Branch/divergence costs are real on mobile GPUs; the variant system
+already removes per-material branches.
+
+**Applicability.** BART can allocate shading cost by visible contribution without touching
+assets: (1) per-object material tier from the same perceptual decision (close/selected → full;
+distant/tiny → simplified variant with fewer texture samples); (2) mip bias from render scale
+(FSR2 formula) — note this *increases* texture detail when upscaling, the opposite of the current
+dead `textureMipBias=+1` under pressure, so the governor must choose deliberately (detail vs
+bandwidth); (3) anisotropy clamp per tier; (4) normal-map quality tiers. All of these are
+non-destructive: original assets are never modified; tiers select variants/samplers at draw time.
+Shader cost measurement comes free from P2.1 per-pass timing (opaque pass cost vs material mix).
+
+**Recommendation.** Fold into P2.3 (governor levers) + P2.8 (sampler/mip policy): a
+`MaterialQuality` tier {Full, Reduced, Minimal} mapped onto the existing variant cache plus
+sampler state, selected per object by screen contribution, with a developer floor. Protect
+silhouette (geometry, not material), surface identity (base colour always), large-scale structure
+(low mips always), close-up detail (importance), and highlights (specular kept until the lowest
+tier). Measure opaque-pass GPU ms per tier on device before claiming savings.
+
+### 5.H Memory and bandwidth intelligence
+
+**Established.** Render-target format selection (R11G11B10F vs RGBA16F — 4 vs 8 bytes/px,
+renderable on ES 3.0 via `EXT_color_buffer_float` where supported, probe by framebuffer
+completeness like the existing HDR path), transient resource reuse and lifetime analysis (the
+render graph's stated design direction), mip selection, and texture-cache policy are standard.
+**Honest measurement boundaries**: ES exposes no bandwidth counters; `DeviceStats.textureBytes/
+bufferBytes` are real allocation accounting; pass traffic is an *estimate*; vendor profilers are
+offline tools. Bandwidth-aware reconstruction = choosing formats/taps/resolutions that minimize
+estimated traffic per unit quality — a model-driven decision, not a measured one.
+
+**Applicability (concrete numbers at the A17's 1080×2340 [R19]):**
+- RGBA16F output-res history ×2 ≈ **40.4 MB**; R11G11B10F history ×2 ≈ **20.2 MB** (pre-exposure
+  required; banding risk in dark gradients — measure).
+- Scene colour+depth at scale 0.67 ≈ 9.1 MB + 4.5 MB; velocity RG16F render-res ≈ 4.5 MB; luma R8
+  ≈ 1.1 MB; depth-clip RGBA16F ≈ 4.5 MB. TAAU total ≈ 50 MB (RGBA16F history) — acceptable on
+  4 GB only with pooling and no churn.
+- Current churn: every scale step destroys/recreates scene+bloom+LDR+SSAO+history and rebuilds
+  the graph (D8). A pool keyed by (format, extent) with LRU eviction and a byte budget fixes both
+  the hitch and the peak-memory spike.
+- `memoryBudgetBytes` is inert (D7); feed it from a real source (Android `ActivityManager`
+  memory class / `MemoryInfo`, or a conservative tier constant) and label it.
+- ETC2 is core ES 3.0; ASTC needs `GL_KHR_texture_compression_astc_ldr` probing. Full texture
+  compression is P4 asset-pipeline work; BART P2 scope is **capability awareness + memory
+  accounting + render-target format intelligence**, not an asset compressor.
+
+**Recommendation.** P2.8: graph-owned transient pool with lifetime analysis (finish the design
+the graph header already states), target pooling across scale changes, history persistence (D8),
+R11G11B10F option with fallback, real memory-budget tiering, `DeviceStats`-based telemetry, and
+clearly-labelled estimated bandwidth per pass. Resource aliasing only where the graph can prove
+non-overlap (GL ES 3.0 has no explicit aliasing API — reuse means destroy/recreate or FBO
+re-attachment; true aliasing arrives with Vulkan).
+
+### 5.I Optional local AI reconstruction
+
+**Established.**
+- **ESPCN** (Shi et al., CVPR 2016) [R13]: features extracted in LR space + sub-pixel convolution
+  upscaling; first CNN real-time 1080p SR on a K2 GPU; ~+0.15 dB image / +0.39 dB video over
+  prior CNN SR at an order of magnitude less compute. **FSRCNN** (Dong et al., ECCV 2016) [R14]:
+  compact hourglass CNN, deconvolution at the end, >40× speedup over SRCNN, real-time on a generic
+  CPU in the paper's configuration. Both are the right *class* of model for mobile (tiny,
+  LR-space compute); modern compact variants exist but these are the canonical references.
+- **ncnn** (BSD-3-Clause) [R15]: no third-party runtime deps, CPU + **Vulkan** backends, Android
+  prebuilts with Vulkan, pnnx conversion from PyTorch/ONNX. A C++ engine can embed it directly.
+- **LiteRT** (Apache-2.0) [R16][R17]: GPU delegate (OpenGL ES / OpenCL backends), CPU XNNPACK,
+  bundled AARs or Play-services runtime; the repo's own verified `litert-runtime` skill documents
+  the critical operational facts: single-thread confinement, buffer reuse, **`model.run` enqueues
+  GPU work asynchronously — benchmark must include output readback**, warm-up for shader
+  compilation, GPU→CPU fallback. The Play-services runtime requires GMS (a dependency the
+  directive's offline rule argues against); the bundled runtime is self-contained.
+- **Interop** [R18]: `AHardwareBuffer` is shareable zero-copy across processes and bindable to
+  EGL/GL (`eglGetNativeClientBufferANDROID` + `eglCreateImageKHR`,
+  `EGL_ANDROID_image_native_buffer`) and to Vulkan (`VK_ANDROID_external_memory_android_hardware_buffer`).
+  **But**: sharing a handle is not zero synchronization. GL ES 3.0 importing an EGLImage needs
+  `GL_EXT_EGL_image_storage` (or `glEGLImageTargetTexture2DOES`), format/usage support must be
+  probed (`AHardwareBuffer_isSupported`), and cross-API access needs explicit fence
+  synchronization (`EGLSync`/native fence FDs, Vulkan semaphores). The inference runtime must
+  *import* external memory (ncnn's Vulkan backend would need external-memory import support;
+  LiteRT's GPU delegate manages its own GL/OpenCL context). Neither is a turnkey zero-copy path
+  from this engine's GL ES 3.0 renderer today.
+
+**Scope note (verified this session).** The repo's existing `app/src/main/cpp/ai/`
+(`tool_registry`, `builtin_tools`) is the *editor's LLM tool-calling layer* — schema-described
+scene/asset operations for OpenAI-compatible/Gemini providers — **not** an inference runtime.
+A tree-wide search finds no neural-inference code, no model files and no runtime dependency;
+the only "inference" mention in native code is BART's own honest `LocalAi` gate
+(`bart.hpp:242,257`). P2.10 would be a separate, self-contained component; it does not build on
+the editor tool layer, and BART-99 (asset compression R&D) remains out of scope.
+
+**Critical assessment (the prompt asks whether AI is actually worthwhile).** On a Mali-G68 MP2
+class GPU, a well-built conventional TAAU (SGSR2-class, 2 fragment passes, ~50 MB) is very likely
+to beat a tiny CNN upscaler on *latency, power and integration risk*: the CNN adds inference
+scheduling, a second GPU context or CPU readback (glReadPixels stalls the pipeline — the exact
+thing P2.1 eliminates), quantization quality loss, model storage/licensing, and thermal load
+competing with rendering. ESPCN/FSRCNN quality gains over bicubic are real but modest (+0.15–0.4 dB
+class); temporal reconstruction gains are larger and free of inference. The honest conclusion:
+**AI reconstruction is not the priority; conventional TAAU is.** AI remains a legitimate optional
+backend *if* a future measured comparison shows a perceptual win at acceptable latency/power on
+target devices.
+
+**Recommendation.** Keep the existing honest gate unchanged. Optionally, a **time-boxed,
+owner-gated feasibility spike (P2.10)** at the end of P2: train/convert a tiny ESPCN/FSRCNN-class
+model (INT8/FP16), run it via ncnn (CPU and Vulkan) on the A17 and a higher-tier device, measure
+end-to-end latency *including readback*, memory, thermal delta and PSNR/SSIM/FLIP vs the P2.6
+TAAU at equal render scale, and write a go/no-go report. Kill criteria: inference+transfer latency
+> 2 ms at 1080p output, or quality ≤ TAAU, or thermal delta unacceptable, or zero-copy interop
+not achievable without a Vulkan backend. No production dependency, no fake inference, no blocking
+of normal rendering — the existing `resolveBackend` fallback stays authoritative. Model licensing
+must be verified per model (research code is often non-commercial; train our own or use
+permissively licensed weights). Deferred to P3+ if the spike fails or is not authorized.
+
+### 5.J Measurement, benchmarking and visual validation
+
+**Established.** PSNR/SSIM are necessary but insufficient (the prompt is right); perceptual
+metrics like **FLIP** (NVIDIA's perceptual difference metric, designed for rendered-image
+comparison) and explicit **temporal-stability metrics** (e.g. mean per-pixel temporal variance
+after motion compensation, flicker index on static regions, ghosting energy in disocclusion
+masks) are the right additions. Percentile frame times (p50/p95/p99), per-pass GPU durations,
+memory accounting and thermal traces are standard performance evidence. Automated capture via
+`glReadPixels` into a debug-only readback path (already in the `GlApi` table) plus CI artifact
+upload gives repeatable image evidence without a device farm.
+
+**Applicability.** The repo already has: deterministic reference images, a CPU metric harness,
+mock-GL call pinning, null-backend full frames, and per-commit APK CI. P2.9 extends this into:
+(1) a set of **benchmark scenes** (static, pan, fast camera, moving rigid objects, high-contrast
+edges, complex shadows, high geometry, specular, foliage-like alpha-test content — transparency
+and skinned characters are added when those systems exist, and the harness must label them
+"not yet covered"); (2) a **capture harness** (debug build, fixed camera paths, fixed seeds,
+readback to PNG, CI artifacts); (3) a **metric suite** (PSNR/SSIM/FLIP + temporal stability +
+silhouette/edge preservation); (4) an **A/B protocol** (native reference vs BART spatial vs BART
+TAAU vs tiers/scales, BART off baseline); (5) a **device matrix** (A17 5G minimum, one mid-tier,
+one high-tier Android; desktop GL when available); (6) a **sustained soak** (10+ minutes, thermal
+status/headroom + quality decisions logged); (7) **golden-image regression** in CI (host-rendered
+via a software reference or captured device goldens, with perceptual tolerances, not byte-exact).
+
+**Evidence tiers (must never be conflated):** host-test evidence · CI build evidence · emulator
+evidence · physical-device evidence · visual inspection · actual GPU profiling. A successful build
+is not proof of visual correctness or performance. Every P2 stage's acceptance criteria (§7)
+state which tier each criterion belongs to.
+
+**Recommendation.** P2.9 as a continuous workstream + final integration/sign-off stage. Define the
+BART-on default-flip criteria here (currently off): device A/B shows no regression in p95 frame
+time and measurable quality improvement at equal budget on the A17 and one higher tier, with
+visual sign-off, before `bartEnabled` defaults on.
+
+### 5.K Possibilities not fully considered in the prompt
+
+Each evaluated with the nine required points (what/why/hardware-API/complexity/visual/perf/memory/
+compatibility/phase). Compact form:
+
+| Technique | What & why for BART | HW/API requirements | Complexity | Visual benefit | Perf cost/benefit | Memory | Compatibility limits | Phase |
+| --- | --- | --- | --- | --- | --- | --- | --- | --- |
+| **Variable-rate shading / foveated rendering** | Shade fewer fragments in peripheral/low-importance regions; directly serves "spend work where it's perceived" | `VK_KHR_fragment_shading_rate` (Vulkan) or `GL_QCOM_texture_foveated`/`GL_IMG_framebuffer_downsample`; **not ES 3.0 core**; Mali-G68 foveated support not guaranteed | High (RHI + pass rework) | High where supported | Potentially large fragment savings | Small (rate map) | Not on the ES 3.0 baseline; per-vendor | **Defer to P3+/Vulkan era**; track capability now |
+| **GPU-driven rendering / meshlets / visibility buffer** | Cluster culling + indirect draws reduce CPU submission and enable per-cluster LOD | Compute/indirect draw (ES 3.1+/Vulkan), mesh shaders optional; meshoptimizer builds meshlets [R12] | Very high | Indirect (enables finer LOD) | Large at scale | Meshlet buffers | No compute on ES 3.0 | **Defer**; revisit with Vulkan backend (roadmap P6) |
+| **Occlusion-aware quality (HZB)** | Depth-hierarchy occlusion tests let BART drop LOD/shadow cost for occluded objects and weight importance by visibility | ES 3.0 depth downsampling chain (fragment passes) or CPU raster of coarse depth | Medium | Neutral (quality preserved) | Fewer draws/shaded pixels | Small mip chain | Tiler readback costs; conservative tests only | **P3 candidate**; CPU coarse occlusion could ride P2.7 if cheap |
+| **Texture streaming / residency** | Stream mips by screen contribution; frees memory for reconstruction | Asset pipeline (P4), mip-tail uploads, residency tracking | High | Neutral | Bandwidth savings | Large savings | Needs cooked asset format | **P4**; BART consumes residency signals later |
+| **Per-device calibration profiles** | Offline-measured quality/cost curves keyed by GPU renderer string make the governor device-aware without runtime guessing | None (JSON profiles, deterministic) | Low–medium | Indirect (better decisions) | Better budget use | Tiny | Profiles must be versioned, fallback to analytic model | **P2.3/P2.9** (start with a manual profile for the A17) |
+| **Workload classification** | Classify frames (geometry-heavy / shading-heavy / post-heavy) from pass timings to pick the right lever | P2.1 telemetry | Low | Indirect | Avoids wrong-lever adaptation | None | Needs measurement first | **P2.3** |
+| **Adaptive shadow quality** | Cascade count/resolution/filter taps as governor levers (shadows are a top-3 GPU cost) | Already implemented (1–4 cascades, PCF) | Low (wiring) | High when tuned | Large potential savings | Shadow maps scale | Sampler budget clamp exists | **P2.3** (wire dead outputs) |
+| **Temporal supersampling / TAA-at-native** | Same TAAU pipeline at scale 1.0 = TAA; >1.0 = supersampling | P2.6 pipeline | Low (mode) | High (AA quality) | Costs more, optional | Same history | — | **P2.6** (TAA mode); supersampling later |
+| **Native-res UI compositing** | Editor overlays/HUD drawn after reconstruction at output res | Graph pass reorder | Low | High for editor crispness | Negligible | None | Overlays must depth-test against reconstructed depth (or draw without depth) | **P2.4/P2.6** (§6-N1) |
+| **Decision journal + deterministic replay** | Record telemetry→decision pairs; replay to debug/prove determinism | None | Low | Indirect | Debuggability | Tiny ring | — | **P2.1** |
+| **Neural material/texture enhancement** | AI-upscaled textures | Inference runtime + asset pipeline | High | Speculative | Unknown | Model + runtime | Licensing, offline rule | **Defer (P3+/BART-99 adjacent)** |
+| **Advanced GPU memory management (aliasing)** | True resource aliasing | Vulkan (no ES aliasing API) | High | None | Memory savings | Large | Vulkan-only | **Defer to Vulkan backend** |
+
+**Judgement.** The prompt's candidate list is sound; the additions worth pulling into P2 are the
+cheap, high-leverage ones (calibration profiles, workload classification, adaptive shadows,
+native-res UI, decision replay, TAA-at-native). The expensive ones (VRS, GPU-driven, streaming,
+aliasing) are correctly deferred — they are backend/asset-pipeline milestones, not BART P2 work,
+and forcing them in would violate "prefer measurable improvements over speculative complexity".
+
+---
+
+## 6. New ideas (not in the prompt's candidate list)
+
+Nine-point evaluations for genuinely additional techniques. These are proposals, not commitments;
+each states where it belongs.
+
+### N1 — Native-resolution overlay compositing (perceptual UI protection)
+1. **What**: move grid/axes/selection/gizmo (and any future HUD) out of the scaled scene target;
+   composite them at output resolution after `bart.reconstruct`, depth-testing against the
+   reconstructed scene depth where needed.
+2. **Why BART**: BART's mission is perceived quality; 1-px editor lines and gizmo handles are the
+   most perceptually fragile content in the frame and are currently damaged by upscaling (D9).
+   FSR1's integration guidance itself places upscaling before UI compositing [R7].
+3. **HW/API**: none beyond ES 3.0 (a depth copy or a depth-aware composite shader).
+4. **Complexity**: low–medium (graph reorder + one composite pass; overlays currently render into
+   scene colour with blending).
+5. **Visual benefit**: crisp, stable editor UI at any render scale.
+6. **Perf**: negligible (overlays are a tiny fraction of pixels); removes overlay cost from the
+   scaled pass.
+7. **Memory**: none (or one depth copy if depth-testing is required).
+8. **Compatibility**: universal; the no-BART path keeps today's order (test-pinned).
+9. **Phase**: **P2.4** (spatial) and preserved through **P2.6** (temporal).
+
+### N2 — Pre-exposure as a first-class BART signal
+1. **What**: a stable per-frame exposure estimate (from the existing exposure setting initially,
+   later a luminance histogram) used to pre-expose HDR colour before reconstruction/history and
+   reverse it afterwards.
+2. **Why**: makes sharpening/clipping/history accumulation exposure-invariant; fixes D2 properly
+   instead of just removing the clamp; matches FSR2/SGSR2 practice [R3][R5].
+3. **HW/API**: none (a 1×1 uniform or a tiny reduction pass later).
+4. **Complexity**: low now (uniform), medium later (auto-exposure).
+5. **Visual**: stable highlights, no exposure-change ghosting.
+6. **Perf**: negligible now; a small reduction pass if auto-exposure is added.
+7. **Memory**: 1×1 texture if auto-exposure.
+8. **Compatibility**: universal.
+9. **Phase**: **P2.4**, reused by **P2.6**. Auto-exposure itself is a post-chain feature — only
+   the *signal* is BART scope.
+
+### N3 — Fused depth+velocity prepass (SSAO × TAAU sharing)
+1. **What**: when SSAO and TAAU are both active, one geometry prepass writes depth *and* velocity
+   (MRT), replacing two separate prepasses.
+2. **Why**: the SSAO prepass already re-submits the visible set; velocity needs the same set.
+   Fusing halves that vertex cost.
+3. **HW/API**: ES 3.0 MRT (≥4 draw buffers; `glDrawBuffers` already in `GlApi`); additive RHI
+   multi-attachment support.
+4. **Complexity**: medium (RHI `FramebufferDesc` extension + shader outputs).
+5. **Visual**: none (identical data).
+6. **Perf**: saves one full visible-set vertex pass when both features are on.
+7. **Memory**: velocity target only (already needed).
+8. **Compatibility**: fallback to separate passes where MRT/float attachments fail (the existing
+   completeness-check pattern).
+9. **Phase**: **P2.5** (optional optimization after the separate velocity prepass works).
+
+### N4 — Offline per-device quality/cost calibration profiles
+1. **What**: versioned JSON profiles keyed by GPU renderer string, holding measured per-pass
+   cost curves and quality lever costs, produced by the P2.9 benchmark runs; the governor loads
+   them and falls back to the analytic model when absent.
+2. **Why**: makes BART device-aware without runtime guessing or internet; turns one device
+   session into reusable intelligence for every user on that GPU.
+3. **HW/API**: none.
+4. **Complexity**: low–medium (schema + loader + fallback).
+5. **Visual**: indirect (better budget allocation).
+6. **Perf**: better decisions from frame one.
+7. **Memory**: kilobytes.
+8. **Compatibility**: deterministic, offline, no paid services; unknown GPUs use the analytic model.
+9. **Phase**: **P2.3** (schema) + **P2.9** (first profiles: A17 + one higher tier).
+
+### N5 — Governor decision journal with deterministic replay
+1. **What**: a ring of the last N (telemetry snapshot → QualityPlan) pairs, exportable in
+   `stats["bart"]`, plus a host test that replays a recorded sequence and asserts identical plans.
+2. **Why**: "deterministic where required" becomes *provable*; field bugs become reproducible;
+   benchmark A/Bs become auditable.
+3. **HW/API**: none.
+4. **Complexity**: low.
+5. **Visual**: indirect.
+6. **Perf**: negligible (fixed ring).
+7. **Memory**: a few KB.
+8. **Compatibility**: universal.
+9. **Phase**: **P2.1**.
+
+### N6 — Scale-change history preservation with reprojection
+1. **What**: keep output-resolution history across render-scale changes (it never needed
+   resizing); reproject/validate it against the new scale instead of resetting (fixes D8).
+2. **Why**: an active governor changes scale often; resetting history on every change guarantees
+   visible instability and defeats TAAU.
+3. **HW/API**: none.
+4. **Complexity**: low–medium (target lifetime split + validity policy).
+5. **Visual**: stable image under adaptation.
+6. **Perf**: avoids reallocation hitches.
+7. **Memory**: avoids churn spikes.
+8. **Compatibility**: universal; reset remains for cuts/scene loads.
+9. **Phase**: **P2.6/P2.8**.
+
+### N7 — Quality floors and "protected content" contracts per tier
+1. **What**: developer-declarable floors (min scale, min cascades, min SSAO tier, AA mode lock)
+   and per-object protection flags (already partly present via `selected`/`importance`), enforced
+   by the governor even under severe pressure, with a documented severe-pressure degradation order.
+2. **Why**: predictable behaviour under pressure is a BART requirement; today only scale is
+   clamped and the degradation order is implicit.
+3. **HW/API**: none.
+4. **Complexity**: low.
+5. **Visual**: guarantees the developer's perceptual priorities.
+6. **Perf**: constrains adaptation (intentionally).
+7. **Memory**: none.
+8. **Compatibility**: additive settings, defaults preserve today's behaviour.
+9. **Phase**: **P2.3**.
+
+### N8 — Bandwidth-estimate ledger per pass (honest, labelled)
+1. **What**: per-pass estimated traffic (inputs × taps × bytes + outputs) computed from pass
+   declarations, exposed in telemetry as `estimatedBandwidthMB`, never as "measured bandwidth".
+2. **Why**: gives the governor a memory-pressure lever and makes format/resolution decisions
+   explainable, without pretending ES exposes counters.
+3. **HW/API**: none.
+4. **Complexity**: low (the graph already knows reads/writes/formats).
+5. **Visual**: indirect.
+6. **Perf**: better format/tap choices.
+7. **Memory**: none.
+8. **Compatibility**: universal; explicitly an estimate.
+9. **Phase**: **P2.8**.
+
+### N9 — BART "golden path" conformance scene
+1. **What**: a tiny deterministic scene + camera path + seed that every P2 stage must render
+   identically (host reference) and that device captures compare against perceptually.
+2. **Why**: one shared reference makes cross-stage regression detection trivial and gives the
+   owner a single artifact to judge visual progress.
+3. **HW/API**: none.
+4. **Complexity**: low.
+5. **Visual**: regression protection.
+6. **Perf**: none.
+7. **Memory**: tiny.
+8. **Compatibility**: universal.
+9. **Phase**: **P2.9** (created early, used by every stage).
+
+---
+
+## 7. Prioritized P2 roadmap — BART exclusively
+
+### 7.0 Programme rules
+
+- **Topology**: P2 implementation branches from the PR #4 head line (this branch's base), because
+  that is where BART + SSAO + four cascades live. PR #4 remains the owner's to merge; P2 does not
+  merge it. If the owner merges PR #4 to `main` first, P2 rebases onto `main` — no content change.
+- **Numbering**: this programme uses P2.1…P2.10 per the directive (P2 = BART). The ledger's
+  world-scale "P2" must be renumbered by owner decision (§1.5); until then, ledger entries should
+  be prefixed `p2-bart-*` to avoid collision. No ledger/doc renumbering is done by this report.
+- **Protected paths**: any change to `CMakeLists.txt`, `core/*.hpp`, Gradle files, `.github/**`,
+  `AGENTS.md`, `scene/serializer.*` or `docs/adr/**` needs explicit owner approval. P2 keeps logic
+  header-only where practical (the established BART/SSAO pattern) and asks approval only for:
+  meshoptimizer vendoring (P2.7), new .cpp platform adapters if headers are insufficient (P2.2),
+  and CI additions for capture artifacts (P2.9).
+- **Defaults**: `bartEnabled` stays **off** until P2.9 sign-off criteria are met. New settings are
+  additive with behaviour-preserving defaults. **No scene/project serialization format changes.**
+- **Every stage**: host tests + sanitizer-clean + GL-isolation green + ledger/checklist update +
+  an honesty box stating what is *not* verified. Device criteria are marked **[device]** and are
+  not claimed until a device session records them.
+- **Definition of done (programme level)**: at the end of P2, BART is a measured, coordinated
+  governor with a production TAAU, error-driven LOD, memory discipline and a device-validated
+  evidence package — not a collection of experiments. Stages are individually shippable.
+
+### P2.1 — GPU timing & telemetry foundation
+
+- **Objective**: give BART real, asynchronous, disjoint-safe GPU measurements and honest
+  percentile telemetry; classify GPU-bound vs CPU-bound frames.
+- **Exact technical scope**:
+  - RHI: `GpuTimer`/query abstraction (`createQuerySet`, `writeTimestamp`/`beginElapsed`,
+    `endElapsed`, `pollResults`, `disjointOccurred`, capability flag). GL ES backend via
+    `EXT_disjoint_timer_query` (probe extension string + `QUERY_COUNTER_BITS_EXT`); desktop-GL
+    shape kept compatible (core 3.3 semantics); null backend records query events for tests.
+  - `GlApi`: add the EXT entry points via the X-macro list; load through the existing
+    `eglGetProcAddress`/`dlopen` path; absent symbols ⇒ capability off, never a crash.
+  - Query ring sized for N-frame latency (e.g. 3 frames × passes), async poll at frame start,
+    `GPU_DISJOINT_EXT` checked every poll; disjoint ⇒ discard affected samples, mark confidence.
+  - Render-graph instrumentation: wrap each pass lambda with a query pair (opt-in flag), producing
+    per-pass GPU ms for sky/shadow/ssao/opaque/bloom/reconstruct/post/fxaa without editing pass bodies.
+  - `bart::FrameMeasurement`: cpu/gpu/present ms, per-pass map, p50/p95/p99 over a 120-frame ring,
+    staleness/confidence flags, GPU/CPU-bound classification (filtered GPU vs CPU vs budget).
+  - Controller input fix: replace `max(cpu,gpu,present)` with the classifier's signal selection
+    (GPU time authoritative when present; present used only as a missed-vsync fallback; CPU time
+    drives submission-side levers). Keep the old path when GPU time is unavailable.
+  - Decision journal (N5) + `stats["bart"]`/`stats["gpu"]` JSON extensions.
+- **Components/files**: `rhi/rhi.hpp` (additive query API), `rhi/gl_device.*`, new
+  `rhi/gl_query.hpp` (header-only), `rhi/null_device.*`/`null_cmd_list.hpp`,
+  `rendering/gl_api.hpp/.cpp`, `rhi/render_graph.hpp` (instrumentation hook),
+  `rendering/bart.hpp`/`bart_impl.hpp` (FrameMeasurement, classifier), `renderer.cpp` (wiring),
+  `engine.cpp` (telemetry), tests (`test_rhi.cpp`, `test_bart.cpp`, `test_renderer.cpp`).
+- **Dependencies**: none (foundation). **Architecture changes**: additive RHI query surface;
+  graph pass wrapper; no serialization change; `core/*.hpp` untouched.
+- **Expected visual benefit**: indirect but decisive — stops resolution drops on CPU-bound frames.
+- **Expected performance benefit**: correct lever selection; profiling overhead bounded (one
+  query pair per pass, async poll; measured overhead must be < 0.1 ms CPU and negligible GPU).
+- **Memory**: query objects only (kilobytes); telemetry rings fixed-size.
+- **Compatibility/fallback**: extension absent ⇒ capability off, CPU+present path with explicit
+  "gpu: unknown" telemetry; disjoint ⇒ samples discarded; zero counter bits ⇒ unsupported.
+- **Testing**: host — mock query backend (available/delayed/disjoint/unsupported cases), ring
+  wraparound, classifier truth table, determinism/replay test, graph instrumentation order
+  unchanged (40-event test extended deliberately). **[device]** — A17 + one higher tier: per-pass
+  GPU ms captured, disjoint events observed/handled, no `glFinish` stalls (frame pacing unchanged
+  with instrumentation on/off).
+- **Measurable acceptance criteria**:
+  1. Host: ≥ 12 new tests green; full suite green; sanitizers green; GL isolation green.
+  2. Host: replaying a recorded 300-frame telemetry sequence reproduces identical decisions.
+  3. **[device]**: per-pass GPU times reported for ≥ 8 passes on a timer-query-capable device;
+     instrumentation overhead ≤ 0.1 ms CPU/frame; zero pipeline stalls attributable to queries.
+  4. **[device]**: on a device without the extension, BART reports `gpu: unknown` and behaves
+     identically to today (regression capture).
+- **Risks**: driver query quirks (tiler semantics, disjoint frequency); extension probing
+  differences across OEMs; query-ring latency mis-sizing. Mitigations: capability ladder,
+  confidence flags, device matrix.
+- **Definition of done**: merged-quality host evidence + a device capture showing real per-pass
+  GPU times and correct bound classification, documented in `docs/BART.md` with the honesty box.
+
+### P2.2 — Native Android thermal intelligence
+
+- **Objective**: replace the dormant thermal contract with a real, lifecycle-safe Android adapter
+  and a proactive-but-noise-tolerant thermal policy.
+- **Exact technical scope**:
+  - `platform/android_thermal.{hpp,cpp}` implementing `bart::ThermalProvider` (+ a
+    `ThermalHeadroom` channel): `dlsym` `libandroid.so` for `AThermal_*`; API-level gates
+    (status ≥ 30, headroom ≥ 31, headroom listener ≥ 36); `android_get_device_api_level()`.
+  - Status listener (binder thread) → atomic `ThermalState`; 1 Hz headroom polling on a background
+    thread (never the render thread); NaN/unsupported ⇒ Unknown; forecast warm-up tolerated.
+  - Mapping: NONE→Nominal, LIGHT→Warm, MODERATE/SEVERE→Throttling, CRITICAL/EMERGENCY/SHUTDOWN→
+    Critical; headroom trend (filtered, e.g. EMA of `getThermalHeadroom(10)`) exposed as a
+    governor input with hysteresis (engage > 0.8 sustained ≥ 3 samples, release < 0.6).
+  - Lifecycle: acquire on init, unregister+release on shutdown; tolerate `ENOSYS`/OEM absence;
+    no polling faster than 1 Hz; no locks on the frame path.
+  - Governor thermal policy: keep existing severe/critical immediate penalties; add proactive
+    one-step budget tightening on sustained high headroom; never oscillate on noisy data.
+  - Host: a fake provider + a simulated headroom sequence drive policy tests (no Android needed).
+- **Components/files**: new `platform/android_thermal.*`, `runtime/engine.cpp` (adapter install),
+  `bart.hpp`/`bart_impl.hpp` (headroom input + policy), `CMakeLists.txt` **[owner approval if a
+  new .cpp is required]**, tests.
+- **Dependencies**: P2.1 (measurement makes thermal policy evaluable); can start in parallel.
+- **Architecture changes**: platform adapter only; BART core stays platform-free.
+- **Visual benefit**: sustained quality instead of cliff-edge throttling.
+- **Performance benefit**: pre-emptive adaptation before SEVERE throttling; measured via soak.
+- **Memory**: negligible.
+- **Compatibility/fallback**: API < 30 or absent symbols ⇒ provider reports Unknown (today's
+  behaviour); injected providers still work (tests/desktop).
+- **Testing**: host — mapping table, NaN handling, poll-rate guard, hysteresis truth table,
+  lifecycle (no leaks under ASan). **[device]** — 10-minute sustained soak on A17: log
+  status/headroom + governor decisions; verify proactive engagement before SEVERE and no
+  oscillation; verify clean shutdown (no listener leaks).
+- **Measurable acceptance criteria**:
+  1. Host: ≥ 8 new tests; suite/sanitizers/isolation green.
+  2. **[device]**: headroom sampled ≤ 1 Hz (log-verified); NaN never crashes or oscillates;
+     adapter absent on API < 30 build (emulator check acceptable, labelled emulator evidence).
+  3. **[device]**: soak shows ≥ 1 proactive adaptation before status reaches SEVERE, and p95 frame
+     time during throttling improves vs BART-thermal-off baseline (A/B in the same soak).
+- **Risks**: OEM headroom variance; binder-thread lifetime; forecast unreliability. Mitigations:
+  status is authoritative, headroom advisory; conservative hysteresis; unregister-before-release.
+- **Definition of done**: adapter + policy host-verified, device soak recorded, `docs/BART.md`
+  thermal section updated with real curves (not claims).
+
+### P2.3 — Unified cross-pass quality governor
+
+- **Objective**: one deterministic governor that coordinates every quality lever against measured
+  costs, visual importance and four budgets (GPU, CPU, memory, thermal), with floors/hysteresis.
+- **Exact technical scope**:
+  - Extract `bart::QualityGovernor` (header-only) consuming `FrameMeasurement` (P2.1) +
+    `ThermalInput` (P2.2) + scene importance; emit `bart::QualityPlan` {renderScale, aaMode,
+    reconstructionBackend, shadowCascades, shadowMapSize, shadowFilter, ssaoTier, materialTier,
+    lodBias, mipBias, postFlags}. Keep `AdaptiveController` as the resolution sub-policy.
+  - Per-lever cost model: measured per-pass costs (P2.1) cached per tier; analytic fallback
+    (pixels × taps × bytes). Per-lever value model: screen coverage, importance, silhouette/UI
+    sensitivity. Greedy marginal-benefit allocation, deterministic and explainable.
+  - **Wire every plan field to a real consumer (fix D1)**: shadow cascade count/size (runtime,
+    pooled — P2.8), SSAO tier (exists), mip bias + anisotropy (sampler state), material tier
+    (variant selection), post reduction (bloom strength/pass skip), AA mode policy (§5.C:
+    TAAU⇒FXAA off default; spatial fallback⇒FXAA available; MSAA×TAAU mutually exclusive default).
+  - Quality floors/locks per tier (N7); severe-pressure degradation order documented and tested;
+    workload classification (geometry/shading/post-heavy) from pass timings.
+  - Calibration profile schema (N4) + loader with analytic fallback; first profile authored for
+    the A17 after P2.9 runs.
+  - Developer API: additive `RenderSettings` fields (floors, locks, lever weights), defaults
+    preserve current behaviour; no serialization change.
+- **Components/files**: `bart.hpp`/`bart_impl.hpp` (governor), `renderer.cpp`/`renderer.hpp`
+  (consumers), `capability_tier.cpp` (tier policy), `shadow_map.*` (runtime size), `material.*`
+  (tiers), tests.
+- **Dependencies**: P2.1 (costs), P2.2 (thermal input); P2.8 for pooled shadow resizing (can land
+  wiring first with recreate-on-change, then pool).
+- **Architecture changes**: governor extraction (renderer keeps orchestration); no RHI change.
+- **Visual benefit**: quality preserved where it matters; no random effect disabling.
+- **Performance benefit**: correct lever per bottleneck; measured A/B vs resolution-only control.
+- **Memory**: plan-driven target sizes (with P2.8 pooling).
+- **Compatibility/fallback**: unmeasured costs ⇒ analytic model; unknown GPU ⇒ default profile;
+  every lever clamps to capability (existing clamp layer stays authoritative).
+- **Testing**: host — governor truth tables (each bottleneck class picks the right lever), floor
+  enforcement under extreme pressure, no-oscillation sequences, determinism/replay, per-lever
+  consumer tests (each plan field provably changes the frame: draw counts, target sizes, variant
+  counts, sampler state). **[device]** — A/B: resolution-only vs governor on 3 scenes; p95 frame
+  time and quality metrics (§9) at equal budget.
+- **Measurable acceptance criteria**:
+  1. Host: ≥ 15 new tests; every `QualityPlan` field has a consumer test (D1 closed — grep-verified).
+  2. Host: 1000-frame synthetic stress sequence produces zero floor violations and ≤ 1 lever
+     change per cooldown window.
+  3. **[device]**: governor A/B shows p95 frame-time improvement ≥ 10% over resolution-only at
+     equal-or-better quality metric on ≥ 2 of 3 scenes (or a documented honest negative result
+     with analysis — a negative result is acceptable evidence, a fabricated one is not).
+- **Risks**: cost-model misprediction; lever interaction (e.g. mip bias vs reconstruction);
+  over-aggressive adaptation. Mitigations: confidence-weighted costs, cooldowns, floors, replay.
+- **Definition of done**: all levers wired and tested, governor host-verified, device A/B recorded.
+
+### P2.4 — HDR-correct spatial reconstruction
+
+- **Objective**: fix the HDR clamp bug and upgrade the spatial path to a controlled,
+  edge-adaptive, HDR-safe reconstruction ladder.
+- **Exact technical scope**:
+  - Remove `[0,1]` clamping; introduce pre-exposure (N2) with a stable exposure signal; reconstruct
+    in pre-exposed linear space; restore exposure for post.
+  - Upgrade filter: EASU-style edge-adaptive directional reconstruction (gradient-driven tap
+    weighting) replacing plain Catmull-Rom; keep a fast bilinear/Lanczos-lite mode for low tiers.
+  - RCAS-style sharpening: local-contrast solve with a sharpness ceiling and noise guard; expose
+    `sharpness` setting; luma-only chroma preservation retained.
+  - Ringing/halo suppression: neighbourhood clamp in pre-exposed space; validate on high-contrast
+    edge patterns.
+  - Native-res overlay compositing (N1): grid/axes/selection/gizmo after reconstruction.
+  - CPU reference extended to float HDR so D2-class bugs are host-testable; deterministic.
+  - Bloom placement experiment (render-res vs post-upscale) measured; governor-selectable later.
+- **Components/files**: `bart_spatial.frag`, new `bart_rcas.frag` (optional separate pass),
+  `bart_impl.hpp` (CPU reference + metrics), `renderer.cpp` (pass + overlay reorder),
+  `render_graph.hpp` (pass declarations), tests.
+- **Dependencies**: none hard (can start immediately, parallel with P2.1); N2 reused by P2.6.
+- **Architecture changes**: reconstruction pass internals + overlay pass placement; no RHI change.
+- **Visual benefit**: correct HDR highlights; sharper, cleaner upscales; crisp editor UI.
+- **Performance benefit**: comparable or lower cost than today (tap counts bounded; measured).
+- **Memory**: none added (optional RCAS reuses output target ping-pong).
+- **Compatibility/fallback**: shader failure ⇒ native path (existing); low tier ⇒ fast mode;
+  sharpness 0 ⇒ pure reconstruction.
+- **Testing**: host — HDR preservation test (values > 1 survive), CPU/GPU reference parity on
+  test patterns, determinism, halo/ringing pattern tests, overlay-order test, 40-event sequence
+  updated deliberately. **[device]** — captures at scales 0.5/0.67/0.75/1.0 vs native reference;
+  PSNR/SSIM/FLIP + measured GPU ms per mode on A17 + one higher tier.
+- **Measurable acceptance criteria**:
+  1. Host: HDR test proves reconstructed values > 1.0 are preserved (D2 closed); ≥ 10 new tests.
+  2. Host: CPU reference matches GPU shader within tolerance on the reference pattern set
+     (shader-source property tests + CPU determinism).
+  3. **[device]**: at scale 0.67, PSNR/SSIM/FLIP improve vs the current spatial shader on ≥ 3 of 4
+     benchmark scenes; no halo regression on the edge pattern; GPU cost ≤ current + 0.2 ms.
+  4. **[device]**: editor overlays pixel-crisp at scale 0.5 (capture comparison).
+- **Risks**: edge-adaptive filter cost on low-end GPUs; sharpening noise amplification.
+  Mitigations: tiered modes, sharpness ceiling, measured budgets.
+- **Definition of done**: HDR bug closed with a test, spatial ladder host-verified, device
+  captures + metrics recorded in `docs/BART.md`.
+
+### P2.5 — Motion vectors, jitter & camera-cut infrastructure
+
+- **Objective**: build the temporal inputs a production TAAU needs, without touching serialization.
+- **Exact technical scope**:
+  - Per-entity previous model matrix (runtime-only, updated after render); `ObjectBlock` extended
+    with `prevModel` (std140, additive); velocity shader computes current→previous screen-space
+    pixel motion (unjittered), rigid transforms only.
+  - Velocity target: RG16F at render res. **Path A (recommended first)**: a dedicated velocity
+    prepass reusing the SSAO-prepass pattern (visible set, same LODs), zero changes to the opaque
+    pass. **Path B (optional optimization)**: MRT velocity attachment in the opaque pass (additive
+    RHI multi-colour `FramebufferDesc`; all scene-writing shaders declare the second output) or
+    fused depth+velocity prepass (N3) when SSAO is on. Path B gated on measured cost.
+  - Camera/background motion via `clipToPrevClip` (SGSR2-style) — no per-pixel velocity needed for
+    static geometry; velocity dilation (closest-depth 3×3) in the TAAU convert pass.
+  - Jitter: Halton(2,3) sequence, phase count `ceil(8/scale²)` capped at 32; applied to the
+    projection for scene passes; unjittered matrices retained for velocity/reprojection;
+    deterministic phase reset on history reset; jitter off when temporal is off.
+  - Camera-cut detection: view-proj delta threshold, position teleport, FOV/projection change,
+    viewport resize, scene load ⇒ `resetBartHistory()` automatically; manual reset retained.
+  - Velocity conventions documented (pixel space, current→previous, render res, unjittered);
+    skinned velocity explicitly deferred (no animation system) with the interface designed for it.
+- **Components/files**: `renderer.cpp/.hpp`, `camera.*`, `pbr.vert` (or new `velocity.vert/frag`),
+  `rhi/rhi.hpp` + `gl_device.cpp` (Path B only), `scene/entity.*` (runtime prev transform — no
+  serializer change), `bart.hpp` (jitter util), `render_graph.hpp`, tests.
+- **Dependencies**: P2.4 (pre-exposure conventions); feeds P2.6.
+- **Architecture changes**: velocity pass + jittered projection plumbing; optional additive RHI MRT.
+- **Visual benefit**: enables ghost-free temporal reconstruction of moving objects.
+- **Performance benefit**: Path A costs one extra visible-set vertex pass (measured); Path B/fusion
+  removes it when MRT is available.
+- **Memory**: velocity RG16F render-res (≈ 4.5 MB at 0.67 scale on A17).
+- **Compatibility/fallback**: no float render target ⇒ velocity encoded RGBA8 or camera-only
+  reprojection (static-velocity-zero) mode; MRT unavailable ⇒ Path A; jitter unsupported path ⇒
+  temporal disabled, spatial fallback.
+- **Testing**: host — velocity correctness against a CPU reference for synthetic rigid motion
+  (translation/rotation/scale), jitter sequence determinism + non-null vectors, cut-detection
+  truth table (teleport/resize/FOV/scene-load), prev-transform lifecycle (no stale reads after
+  entity delete), serialization round-trip unchanged. **[device]** — velocity visualization
+  capture; moving-object ghosting comparison vs camera-only reprojection.
+- **Measurable acceptance criteria**:
+  1. Host: ≥ 12 new tests; velocity error vs CPU reference < 0.5 px on the synthetic motion set;
+     scene save/load byte-identical to pre-change (format unchanged).
+  2. Host: cut detection fires on all five transition classes; no false positives on a 300-frame
+     smooth-motion sequence.
+  3. **[device]**: velocity pass GPU cost measured; moving-object ghosting visibly reduced vs the
+     experimental path (capture pair).
+- **Risks**: velocity precision at large motion; jitter/velocity sign conventions; MRT integration
+  surface. Mitigations: explicit convention tests, RG16F range check, Path A first.
+- **Definition of done**: velocity+jitter+cuts host-verified with a CPU reference, device captures
+  recorded, conventions documented for the future skinned-velocity extension.
+
+### P2.6 — Production TAAU (temporal reconstruction & upscaling)
+
+- **Objective**: replace the experimental temporal shader with a mobile-first, two-pass
+  fragment TAAU that is stable, HDR-safe and governor-integrated.
+- **Exact technical scope**:
+  - SGSR2-inspired 2-pass design [R5]: **Convert** (render res): depth clip from current +
+    reprojected previous depth, luma/edge/highlight derivation, velocity dilation; **Upscale/
+    accumulate** (output res): reconstruction-filtered current sample + reprojected history,
+    YCoCg variance clipping (γ-adjustable), history-confidence weighting, pre-exposure, reactive-
+    mask hook (optional input; unused-but-tested until transparency exists).
+  - History: output-res ping-pong (existing targets), **preserved across scale changes** (N6);
+    previous-depth copy or SGSR2 depth-clip formulation; reset on cuts (P2.5) and backend switches.
+  - Jitter integration (P2.5); TAA mode at scale 1.0; FXAA/MSAA policy per governor (P2.3).
+  - History confidence: per-pixel accumulation counter capped (e.g. 32), reset on disocclusion;
+    confidence drives blend weight (fast convergence on new content, stable accumulation on static).
+  - Optional light RCAS at output res (from P2.4) with sharpness ceiling.
+  - Fallbacks: any missing input ⇒ spatial (existing resolver); history invalid ⇒ current-only
+    first frame; temporal toggle off ⇒ jitter off, spatial/native path byte-stable.
+  - The experimental `bart_temporal.frag` is retired (replaced, not kept as a second path) once the
+    new path passes its tests; `ReconstructionBackend::Temporal` semantics unchanged.
+- **Components/files**: new `bart_temporal_convert.frag` + `bart_temporal_resolve.frag` (replace
+  `bart_temporal.frag`), `renderer.cpp` (passes, history lifetime), `bart.hpp`/`bart_impl.hpp`
+  (confidence/settings), `render_graph.hpp`, tests.
+- **Dependencies**: P2.4 (HDR/pre-exposure), P2.5 (velocity/jitter/cuts), P2.3 (AA mode policy);
+  P2.8 pooling strongly recommended before device runs.
+- **Architecture changes**: two temporal passes + history lifetime rules; no RHI change beyond
+  P2.5's optional MRT.
+- **Visual benefit**: the flagship BART capability — stable, sharp, upscaled temporal image;
+  replaces MSAA/FXAA on capable tiers.
+- **Performance benefit**: enables lower render scales at equal perceived quality (the core BART
+  bargain); measured per-pass cost must fit the governor budget.
+- **Memory**: ≈ 50 MB at A17 native with RGBA16F history (≈ 30 MB with R11G11B10F history option,
+  P2.8); render-res intermediates ≈ 10 MB at 0.67 scale. Budget enforced by governor.
+- **Compatibility/fallback**: ES 3.0 fragment-only (no compute); float-target failure ⇒ spatial;
+  memory pressure ⇒ governor disables temporal or drops history format; devices without velocity
+  inputs ⇒ camera-only mode (labelled reduced quality).
+- **Testing**: host — CPU reference for the accumulate math (variance clip, confidence, reset),
+  history ping-pong/reset/scale-change tests, jitter-on/off stability, backend-switch no-stale-
+  history test, graph order tests, shader-source honesty tests. **[device]** — the §9 temporal
+  suite: static shimmer, slow/fast pan, moving objects, disocclusion ghosting, specular stability,
+  exposure-change stability; PSNR/SSIM/FLIP vs native + temporal-stability metrics; per-pass GPU
+  ms; memory snapshot.
+- **Measurable acceptance criteria**:
+  1. Host: ≥ 15 new tests; experimental shader retired; suite/sanitizers/isolation green.
+  2. **[device]**: temporal-stability metric improves ≥ 30% vs spatial at scale 0.67 on the pan
+     scene; ghosting energy in the disocclusion mask bounded (≤ spatial + tolerance, target
+     < 5% of mask pixels above threshold); static-scene shimmer ≤ native MSAA reference.
+  3. **[device]**: TAAU total GPU cost ≤ 2.5 ms at 1080×2340 output on the A17 (budget to be
+     calibrated by measurement; if unachievable, the honest result is recorded and the governor
+     restricts TAAU to higher tiers — the criterion is a *decision gate*, not a promise).
+  4. **[device]**: no history leak across cuts/resizes/backend switches (capture-verified).
+- **Risks**: ghosting on thin geometry/foliage; variance-clip tuning; history memory on 4 GB;
+  tiler bandwidth. Mitigations: dilation, confidence, reactive hook, R11G11B10F option, measured
+  budgets, tier gating.
+- **Definition of done**: production TAAU host-verified + device temporal suite recorded; governor
+  selects it by policy; `docs/BART.md` temporal section rewritten from "experimental" to measured
+  status with the honesty box intact.
+
+### P2.7 — Error-driven perceptual geometry (LOD 2.0)
+
+- **Objective**: replace heuristic LOD selection with screen-space-error-driven selection over
+  high-quality, seam-preserving LOD chains, generated without render-thread hitches.
+- **Exact technical scope**:
+  - **Adopt meshoptimizer (MIT)** [R12] in `third_party/` **[owner approval: new dependency +
+    protected CMakeLists]**; amalgamated build to minimize build-system surface. Fallback if
+    approval withheld: keep clustering and implement error estimation only (reduced scope,
+    honestly labelled).
+  - LOD chain generation: `meshopt_simplifyWithAttributes` (normal weights; UV weights where
+    density warrants), per-LOD normalized error stored; `meshopt_SimplifyPermissive` + vertex
+    locks for faceted meshes; vertex-cache/fetch optimization per LOD (mobile vertex-range
+    efficiency).
+  - Generation timing: at import (preferred) or async on first request via `core/jobs`; the render
+    thread never simplifies synchronously (fixes the hitch); cache keyed as today, with a byte
+    budget and LRU eviction.
+  - Selection: projected screen-space error (meshoptimizer formula) × importance weight, with a
+    hysteresis band (engage/release thresholds) to stop per-frame popping; selection/importance
+    protection retained; shadow passes bias coarser via the shared decision.
+  - Clustering retained as the zero-dependency fallback and for tiny meshes; `generateLod` API
+    unchanged so existing tests keep passing.
+  - Silhouette awareness: error threshold tightened for high-importance/close objects (existing
+    inputs); geometric error ≠ perceptual error documented.
+- **Components/files**: `third_party/meshoptimizer/**` (new), `bart_mesh.hpp` (selection +
+  wrappers), `asset_database.cpp` (chain generation/caching), `renderer.cpp` (error-based
+  selection), `CMakeLists.txt` **[approval]**, tests.
+- **Dependencies**: P2.1 (cost data for calibration, optional); independent of P2.4–P2.6 (parallel).
+- **Architecture changes**: simplifier swap behind the existing seam; async generation; no
+  serialization change (LOD cache is runtime).
+- **Visual benefit**: seam-preserving, error-bounded LODs; no popping; silhouettes protected.
+- **Performance benefit**: fewer triangles at equal perceived quality; no first-sight hitch;
+  vertex-cache optimization helps mobile transform throughput.
+- **Memory**: LOD chains (bounded by cache budget); meshoptimizer build is small.
+- **Compatibility/fallback**: dependency refused ⇒ clustering + error estimation; tiny/faceted
+  meshes ⇒ permissive mode or clustering; skinned meshes deferred with animation (P5.3).
+- **Testing**: host — seam preservation on a UV-seamed test mesh, error monotonicity across the
+  chain, screen-error selection truth table + hysteresis (no flip within the band), async
+  generation (no render-thread work), cache eviction, clustering fallback parity, existing LOD
+  tests unchanged. **[device]** — triangle counts + frame time vs clustering at equal selection;
+  visual captures of seam/silhouette quality.
+- **Measurable acceptance criteria**:
+  1. Host: ≥ 12 new tests; UV-seam vertices preserved (count-asserted) on the seam test mesh;
+     LOD selection stable across a 300-frame approach sequence (≤ 1 transition per hysteresis band).
+  2. Host: zero synchronous simplification on the render thread (job-system assertion).
+  3. **[device]**: at equal screen-error target, QEM chains show ≥ 20% fewer triangles than
+     clustering at equal-or-better visual metric on ≥ 2 test meshes (or an honest negative result).
+  4. **[device]**: first-sight hitch eliminated (frame-time spike capture before/after).
+- **Risks**: dependency approval; faceted-mesh simplification stalls; attribute-weight tuning;
+  cache memory. Mitigations: permissive mode, locks, measured weights, byte budget.
+- **Definition of done**: error-driven LOD host-verified, dependency approved and vendored with
+  license recorded, device comparison recorded, clustering fallback intact.
+
+### P2.8 — Memory, bandwidth & render-target intelligence
+
+- **Objective**: make BART's memory behaviour disciplined and measurable: pooling, history
+  persistence, format intelligence, real budget tiering, honest bandwidth estimates.
+- **Exact technical scope**:
+  - Render-target pool keyed by (format, extent) with a byte budget + LRU; scale changes acquire/
+    release instead of destroy/recreate (fixes churn); graph-owned transients finished (the
+    design the graph header already states) with lifetime analysis from read/write declarations.
+  - History persistence across scale changes (N6, with P2.6); previous-depth copy managed by the
+    pool.
+  - Format intelligence: R11G11B10F option for scene colour/history where renderable (probe via
+    completeness, like HDR today) with RGBA16F fallback; pre-exposure required for the 10-bit
+    format; quality/banding measured.
+  - Real memory budget: populate `HardwareProfile::memoryBudgetBytes` (Android memory class /
+    `MemoryInfo` via a platform adapter, or a conservative tier constant, labelled); feed
+    `classify()` (fixes D7).
+  - `DeviceStats`-based memory telemetry + per-pass **estimated** bandwidth ledger (N8), explicitly
+    labelled estimates; governor memory budget consumes both.
+  - Sampler policy: mip bias (FSR2 formula when upscaling; deliberate +bias only under measured
+    bandwidth pressure), anisotropy clamp per tier.
+  - ETC2/ASTC capability probing recorded for the future asset pipeline (awareness only; no
+    compressor in P2).
+- **Components/files**: `rhi/render_graph.hpp` (transients/lifetimes), `rhi/rhi.hpp` +
+  `gl_device.cpp` (formats, pool), `renderer.cpp` (target acquisition), `bart.hpp` (budget),
+  `capability_tier.cpp`, `engine.cpp` (memory profile), platform adapter (memory query), tests.
+- **Dependencies**: P2.1 (telemetry), P2.6 (history rules); can start pooling in parallel early.
+- **Architecture changes**: graph resource ownership grows (additive); no serialization change.
+- **Visual benefit**: stable quality under adaptation (no churn resets); format option measured.
+- **Performance benefit**: no reallocation hitches; lower peak memory; bandwidth-aware choices.
+- **Memory**: pool budget caps peak; R11G11B10F halves history/scene colour where safe.
+- **Compatibility/fallback**: format unsupported ⇒ RGBA16F; pool exhausted ⇒ evict or fail-safe
+  to native; memory query absent ⇒ conservative constant.
+- **Testing**: host — pool reuse/eviction/budget tests, scale-change no-realloc assertion, history
+  persistence, format fallback, memory-tier classification with real budget, estimate-ledger
+  arithmetic tests, graph lifetime correctness (no use-after-release in null backend).
+  **[device]** — memory snapshot across a 20-step scale sweep (peak vs steady), R11G11B10F
+  banding/quality capture, hitch-free scale changes (frame-time capture).
+- **Measurable acceptance criteria**:
+  1. Host: ≥ 12 new tests; scale sweep performs zero texture allocations after warm-up (pool hit
+     rate asserted); history survives scale changes (handle-identity test).
+  2. Host: memory telemetry matches computed resource sizes exactly (accounting test).
+  3. **[device]**: peak memory during a scale sweep ≤ steady-state + 10%; no frame-time spike
+     > 2× median during scale changes; R11G11B10F path shows no visible banding on the gradient
+     test scene (or is disabled by policy with the result recorded).
+- **Risks**: pool fragmentation; format banding; lifetime bugs. Mitigations: byte budget + LRU,
+  measured format gate, null-backend lifetime tests + sanitizers.
+- **Definition of done**: pooling + persistence + format intelligence host-verified, device
+  memory/hitch evidence recorded, estimates clearly labelled.
+
+### P2.9 — Validation, benchmarking & device evidence (integration + sign-off)
+
+- **Objective**: prove BART improves the result; produce the evidence package that lets the owner
+  flip `bartEnabled` on by default and close P2 with a meaningful upgrade.
+- **Exact technical scope**:
+  - Golden-path conformance scene (N9) + benchmark scene set (§9.2): static, pan, fast camera,
+    moving rigid objects, high-contrast edges, complex shadows, high geometry, specular,
+    alpha-test/foliage-like content. (Transparency/skinned scenarios labelled "not covered until
+    those systems exist".)
+  - Capture harness: debug-only `glReadPixels` readback of fixed camera paths/seeds → PNG →
+    CI artifacts; host CPU-reference renders for metric regression.
+  - Metric suite: PSNR, SSIM, FLIP (or a documented perceptual alternative), temporal-stability
+    metrics (motion-compensated temporal variance, static-region flicker, disocclusion ghosting
+    energy), silhouette/edge preservation; percentile frame times (p50/p95/p99), per-pass GPU ms,
+    memory accounting, estimated bandwidth, thermal status/headroom, governor decision journal.
+  - A/B protocol: native reference vs BART-off vs spatial vs TAAU × scales {0.5, 0.67, 0.75, 1.0}
+    × tiers; equal-budget comparisons; BART-on vs off soak.
+  - Device matrix: Galaxy A17 5G (minimum), one mid-tier, one high-tier Android; desktop GL when
+    available (labelled). Emulator runs labelled emulator evidence.
+  - Sustained soak: ≥ 10 minutes, thermal + decisions + percentiles logged.
+  - Golden-image regression in CI (perceptual tolerance, not byte-exact) **[workflow change —
+    owner approval]**.
+  - First calibration profiles (N4) for tested devices; ledger/checklist/docs updated; honesty
+    boxes everywhere; `docs/BART.md` rewritten to measured status.
+  - **Default-flip gate**: `bartEnabled` defaults on only if device A/B shows no p95 regression and
+    measurable quality improvement at equal budget on the A17 + one higher tier, with visual
+    sign-off. Otherwise it stays off and the gap is documented.
+- **Components/files**: new `tests/benchmark/` scenes + harness (host), `scripts/` capture tools,
+  `renderer.cpp` (debug readback hook), `.github/workflows/**` **[approval]**, docs, ledger.
+- **Dependencies**: all stages (continuous workstream; final integration at the end).
+- **Architecture changes**: debug-only capture path; no runtime behaviour change.
+- **Visual benefit**: regression protection; the owner gets one artifact to judge progress.
+- **Performance benefit**: the evidence itself; no runtime cost (debug-only).
+- **Memory**: capture buffers only in debug builds.
+- **Compatibility/fallback**: readback unavailable ⇒ metrics from host reference only (labelled).
+- **Testing**: the harness is the test; metric arithmetic unit-tested; determinism (same seed ⇒
+  same captures on host reference).
+- **Measurable acceptance criteria**:
+  1. Host: metric suite unit-tested; golden scene deterministic; CI artifacts uploaded.
+  2. **[device]**: complete A/B matrix recorded on ≥ 2 device tiers with captures, percentiles,
+     per-pass GPU times, memory and thermal traces; every number traceable to a run.
+  3. **[device]**: soak recorded; governor decisions auditable via the journal.
+  4. Sign-off report: explicit pass/fail per stage criterion, explicit list of what remains
+     unverified, default-flip decision recorded.
+- **Risks**: device access; metric gaming; capture cost. Mitigations: evidence tiers, pre-registered
+  criteria (this document), debug-only capture, honest negative results.
+- **Definition of done**: the evidence package exists, the owner can reproduce it, and P2 closes
+  with a measured, coordinated BART — or with an honest, documented gap list (never with claims
+  beyond evidence).
+
+### P2.10 — Optional, owner-gated: local AI reconstruction feasibility spike
+
+- **Objective**: produce a measured go/no-go on AI-assisted reconstruction *without* creating any
+  production dependency. **Not required for P2 completion.**
+- **Exact technical scope**: time-boxed (≤ 2 weeks): tiny ESPCN/FSRCNN-class model [R13][R14],
+  INT8/FP16, ncnn (CPU + Vulkan) [R15] and/or LiteRT bundled runtime [R16][R17]; measure
+  end-to-end latency **including readback**, memory, thermal delta, PSNR/SSIM/FLIP vs P2.6 TAAU at
+  equal render scale on the A17 + one higher tier; investigate AHardwareBuffer/EGLImage interop
+  feasibility [R18] honestly (sync costs included). Write the go/no-go report.
+- **Components/files**: an isolated spike branch/directory (e.g. `experiments/bart-ai-spike/`),
+  never wired into the production renderer; the P2.9 harness for measurement; no changes to
+  `bart.hpp`'s `LocalAi` gate (it already resolves honestly to conventional backends).
+- **Dependencies**: P2.6 (the comparison baseline), P2.9 (measurement harness), owner approval A8.
+- **Architecture changes**: **none in the engine** — the spike is out-of-tree; a production
+  backend would be a later, separately approved programme.
+- **Expected visual benefit**: unknown — that is the question being measured (canonical gains
+  over bicubic are +0.15–0.4 dB class [R13][R14]; TAAU is the bar to beat).
+- **Expected performance benefit**: none assumed; the spike measures whether inference can fit
+  a ≤ 2 ms budget at 1080p output including transfer/readback.
+- **Memory**: model (hundreds of KB) + runtime (MBs) + intermediate tensors; measured, not estimated.
+- **Compatibility/fallback**: the spike never ships; `resolveBackend` fallback stays authoritative;
+  normal rendering never blocks on inference; no internet dependency; Play-services LiteRT
+  runtime excluded (GMS conflicts with the offline rule) — bundled runtime only.
+- **Testing**: spike-local benchmarks only (latency incl. readback, memory, thermal delta,
+  quality metrics vs TAAU); no production tests change; no fake/placeholder inference anywhere.
+- **Measurable acceptance criteria (kill criteria)**: latency > 2 ms at 1080p output; quality
+  ≤ TAAU; unacceptable thermal delta; zero-copy interop infeasible without a Vulkan backend;
+  licensing unclear. Any kill ⇒ defer to P3+ with the report as evidence. A "go" requires
+  beating TAAU on quality at equal-or-lower end-to-end cost on ≥ 2 device tiers.
+- **Risks**: scope creep into production; fake-inference pressure; licensing ambiguity; thermal
+  competition with rendering. Mitigations: out-of-tree isolation, time box, own trained weights,
+  honest gate unchanged, owner gating.
+- **Definition of done**: a report with numbers and a recommendation — not a shipped feature.
+
+### 7.1 Explicitly NOT in P2
+
+- World-scale/ECS/binary-scene work (the old roadmap P2 — renumbered by owner decision).
+- Skinning/animation and skinned motion vectors (P5.3; interfaces designed for it).
+- Transparent-object sorting and real reactive/transparency masks (hooks only).
+- Texture compression/streaming pipeline (P4; capability awareness only in P2.8).
+- VRS/foveated, GPU-driven/meshlets/visibility-buffer, true resource aliasing (Vulkan era).
+- Vulkan backend itself (roadmap P6) — P2 keeps the RHI backend-agnostic so it plugs in later.
+- Any PR merge, release, protected-branch change, or serialization format change.
+
+---
+
+## 8. Implementation order and parallelism
+
+### 8.1 Dependency graph
+
+```
+P2.1 GPU timing ─────────────► P2.3 Governor ─────────────► P2.6 TAAU (AA policy)
+P2.2 Thermal ────────────────►      ▲                          ▲
+                                    │                          │
+P2.4 Spatial HDR (independent) ─────┼──────────────────────────┤ (pre-exposure, RCAS)
+P2.5 Velocity/jitter/cuts ──────────┼──────────────────────────┘
+P2.7 Geometry (independent) ────────┘ (cost calibration, optional)
+P2.8 Memory/pooling (early start) ──────────────────────────► P2.6 (history persistence)
+P2.9 Validation (continuous) ─────────────────────────────► final sign-off
+P2.10 AI spike (optional, last) ◄── P2.6 + P2.9
+```
+
+### 8.2 Recommended sequence
+
+1. **P2.1 first** (measurement). Everything downstream tunes against its numbers; building the
+   governor or TAAU before real GPU timing would tune against the wrong signal (§1.2). P2.4 can
+   start **in parallel immediately** — it is a correctness fix with no dependency on timing.
+2. **P2.2 + P2.8 early-parallel**: thermal adapter and target pooling are independent of the
+   reconstruction work and de-risk the later device runs (memory churn would otherwise pollute
+   every TAAU measurement).
+3. **P2.3 after P2.1/P2.2**: the governor needs costs and thermal input. Wire the dead outputs
+   (D1) here — this alone is a large, cheap win.
+4. **P2.5 → P2.6**: velocity/jitter/cuts before the TAAU; P2.4's pre-exposure conventions feed
+   both. P2.6 is the flagship; it lands only when its inputs and memory discipline exist.
+5. **P2.7 in parallel** from mid-P2 (different files, different seam); its device comparison uses
+   the P2.9 harness.
+6. **P2.9 continuous, final integration last**: every stage contributes captures/metrics as it
+   lands; the final stage assembles the evidence package and the default-flip decision.
+7. **P2.10 optional, last, owner-gated**: only if the owner wants the data; never blocks P2.
+
+### 8.3 Why this order beats the alternatives
+
+- **TAAU-first** (tempting, it is the flagship): would build on the broken signal path, the HDR
+  clamp, and churning targets — every measurement would be confounded and every stability test
+  polluted by history resets. Measurement and correctness first is cheaper overall.
+- **Governor-first**: without per-pass costs it would be another heuristic tuned on CPU time —
+  repeating the current mistake with more levers.
+- **Geometry-first**: valuable but independent; doing it first delays the signal fix that every
+  other stage needs. Parallel is strictly better.
+- **AI-first**: contradicted by the evidence (§5.I); it would add integration risk before the
+  conventional baseline it must beat even exists.
+- **Big-bang integration**: rejected; each stage is individually shippable and testable, which is
+  the directive's incremental-delivery requirement.
+
+### 8.4 What can be developed independently (parallel tracks)
+
+- Track A (measurement/control): P2.1 → P2.2 → P2.3.
+- Track B (reconstruction): P2.4 → P2.5 → P2.6.
+- Track C (geometry): P2.7.
+- Track D (memory): P2.8 (pooling early, format/budget later).
+- Track E (validation): P2.9 (continuous).
+Tracks A and B synchronize at P2.3↔P2.6 (AA mode policy) and P2.8↔P2.6 (history). With one
+engineer, run A→B with C/D interleaved at natural boundaries; with two, A+C and B+D pair well.
+
+---
+
+## 9. Performance & quality validation plan
+
+### 9.1 Evidence classes — never conflated
+
+| Class | What it proves | What it can NEVER prove |
+|---|---|---|
+| **Host/CI** (unit tests, CPU reference, mock/null GL, sanitizers, policy gates) | Logic, determinism, API contracts, memory safety, format arithmetic | GPU performance, real-driver behaviour, visual quality on device, thermal behaviour |
+| **Emulator** (labelled explicitly) | API-level gating (e.g. thermal adapter absent below API 30), lifecycle | Anything performance- or driver-related |
+| **Device** (the only source of GPU/thermal/visual truth) | Per-pass GPU ms, frame percentiles, thermal curves, memory behaviour, visual sign-off | — (but each number is specific to that device/driver/thermal state) |
+
+Every device result records: device model, SoC/GPU, Android/API level, `GL_RENDERER` string,
+commit SHA, settings snapshot, thermal state at run start/end, run ID. A number without this
+provenance is not evidence.
+
+### 9.2 Benchmark scenes (fixed cameras, fixed seeds)
+
+| ID | Scene | Stresses |
+|---|---|---|
+| S1 | Static complex scene | Shimmer baseline, convergence |
+| S2 | Slow pan | Temporal accumulation, sub-pixel stability |
+| S3 | Fast pan/rotation | History rejection, motion blur trade-offs |
+| S4 | Moving rigid objects (translate + rotate) | Velocity correctness, ghosting |
+| S5 | High-contrast edges + thin geometry (fence/wire-like) | Ringing, halo, thin-feature loss |
+| S6 | Shadow-heavy (4 cascades) | Shadow lever, temporal shadow stability |
+| S7 | Geometry-heavy | LOD selection, hysteresis, vertex cost |
+| S8 | Specular/highlight stress | HDR preservation, fireflies, pre-exposure |
+| S9 | Alpha-test foliage-like | Masked geometry in velocity/depth, dither stability |
+| S10 | Editor overlays (grid/gizmo/selection) | Native-res UI compositing (N1) |
+| G | Golden path (N9): tiny deterministic scene + camera script | Cross-stage regression, host reference parity |
+
+**Explicitly not covered until those systems exist**: transparency sorting, skinned animation.
+Scenes S4/S9 use rigid transforms and alpha-test only; the gap is labelled in every report.
+
+### 9.3 Metrics
+
+**Image quality** (vs output-res native reference; both an MSAA×4 reference where supported and
+a no-AA reference; fixed camera, reference rendered without jitter):
+- **PSNR** — reported twice: pre-exposed linear HDR *and* post-tonemap LDR (HDR PSNR alone is
+  highlight-dominated and misleading).
+- **SSIM** — luma, post-tonemap.
+- **FLIP** — perceptual difference; the tool is BSD-3-Clause (license text verified [R22]).
+- **Edge/silhouette preservation** — gradient-magnitude correlation over an edge mask.
+
+**Temporal stability** (the metrics TAAU lives or dies by; PSNR alone is insufficient):
+- **Static-region flicker**: per-pixel temporal variance in zero-motion regions over N frames
+  (lower better; target ≤ native reference).
+- **Motion-compensated temporal difference**: reproject frame t−1 into t via the velocity
+  buffer; residual energy in non-disoccluded regions (lower = more stable).
+- **Disocclusion ghosting energy**: residual inside the disocclusion mask (current depth vs
+  reprojected previous depth mismatch); report the fraction of mask pixels above threshold.
+- **Convergence time**: frames until static-region variance drops below threshold after a cut.
+
+**Performance**: frame-time p50/p95/p99 (CPU submission, GPU total, per-pass, present) over
+≥ 600 frames after ≥ 60-frame warm-up; draw-call and triangle counts; query disjoint counts.
+
+**Memory**: exact RHI resource accounting (host-testable) + device PSS snapshots
+(`Debug.MemoryInfo`); peak vs steady-state during scale sweeps.
+
+**Thermal**: status transitions + headroom trace + governor decision journal during soaks.
+
+**Bandwidth**: **estimated only** (N8 ledger), always labelled "estimated"; ES exposes no
+counter, and this report never claims measured bandwidth.
+
+### 9.4 A/B protocol
+
+Matrix: {native, BART-off, spatial-fast, spatial-quality, TAAU} × scale {0.5, 0.67, 0.75, 1.0}
+× {A17, mid-tier, high-tier}. Two run families:
+1. **Locked-plan runs** (governor frozen): quality/cost attributable to the reconstruction
+   backend alone. This is where PSNR/SSIM/FLIP/temporal metrics are compared.
+2. **Governor-on runs**: adaptation behaviour, oscillation, floor enforcement, thermal response,
+   decision-journal audit.
+
+Rules: ≥ 3 runs per cell, median + spread reported; device cooled to thermal NONE between cells
+(or the cell is discarded and labelled); fixed brightness/refresh rate; airplane mode; same
+commit; captures at fixed frame indices; fixed seeds. **Equal-budget comparison** (the core
+BART bargain): tune render scale until GPU ms matches a target budget, then compare quality
+metrics at that budget — "BART at 0.67 scale must look better than native-with-cheaper-effects
+at the same cost".
+
+### 9.5 Measurement hygiene
+
+- No `glFinish`/blocking readback in production paths; capture readback is debug-build-only.
+- Query instrumentation overhead itself measured (P2.1 acceptance criterion).
+- Vsync on for pacing/percentile tests; raw GPU cost from queries (not wall clock).
+- Never compare across thermal states; never average across devices.
+- Host CPU-reference renders are deterministic (same seed ⇒ same pixels) and gate metric
+  regressions in CI; device captures are compared perceptually, not byte-exact.
+
+### 9.6 Stage gates
+
+Each stage's measurable acceptance criteria are defined in §7 (host criteria are merge gates;
+**[device]** criteria are sign-off gates). Summary of the decisive gate per stage:
+
+| Stage | Decisive gate |
+|---|---|
+| P2.1 | Real per-pass GPU ms on device; disjoint handled; ≤ 0.1 ms CPU overhead |
+| P2.2 | Soak: proactive adaptation before SEVERE; no oscillation; clean lifecycle |
+| P2.3 | Every plan field has a consumer test; device A/B vs resolution-only |
+| P2.4 | HDR > 1.0 preserved (host); device metrics improve at 0.67 scale |
+| P2.5 | Velocity < 0.5 px error vs CPU reference; cuts fire on all 5 classes |
+| P2.6 | Temporal-stability + ghosting metrics on device; cost budget or honest tier-gate |
+| P2.7 | Seam preservation + hysteresis (host); triangle/quality comparison on device |
+| P2.8 | Zero realloc after warm-up (host); peak ≤ steady + 10% (device) |
+| P2.9 | Complete evidence package; default-flip decision recorded |
+| P2.10 | Go/no-go report with numbers (optional) |
+
+### 9.7 CI integration & artifacts
+
+- Host: metric-suite unit tests + golden-path determinism + CPU-reference metric regression
+  (perceptual tolerance) on every push — extends the existing `android-build` host-test step.
+- Device: captures + telemetry JSON + decision journals uploaded as workflow artifacts
+  **[workflow change — owner approval A5]**; artifact naming carries device/commit/run ID.
+- Sanitizers: currently advisory; recommend making them merge-required (owner decision, §12).
+- No test removal, no tolerance loosening to pass a gate; a failing gate is a result, not an
+  obstacle to route around.
+
+### 9.8 Honesty rules
+
+Every results table carries an evidence-class column. Negative results are recorded verbatim
+with analysis. No interpolation/extrapolation of device numbers across devices. "Not measured"
+is a valid cell value. Documentation updates never count as implementation progress.
+
+---
+
+## 10. Risk register
+
+Likelihood/impact: L/M/H. "Exit" = the condition that retires the risk.
+
+| ID | Risk | L | I | Mitigation | Exit | Stage |
+|---|---|---|---|---|---|---|
+| K01 | Timer-query extension absent/unreliable on target GPUs (disjoint storms, 0 counter bits) | M | H | Capability ladder; confidence flags; CPU+present fallback labelled "gpu: unknown"; device matrix early | A17 + 2 tiers produce trustworthy per-pass times | P2.1 |
+| K02 | OEM thermal-headroom variance / NaN / forecast noise | M | M | Status authoritative, headroom advisory; hysteresis; ≤ 1 Hz polling; soak validation | Soak shows stable policy on A17 | P2.2 |
+| K03 | Governor oscillation or wrong-lever selection | M | H | Cooldowns, deadbands, floors, deterministic replay tests, cost-confidence weighting | 1000-frame stress test + device A/B clean | P2.3 |
+| K04 | TAAU ghosting on thin geometry / alpha-test | M | H | Depth clip, velocity dilation, variance clamp, confidence, reactive-mask hook; S5/S9 scenes | Ghosting metric within bound on device | P2.6 |
+| K05 | History memory pressure on 4 GB A17 | M | H | R11G11B10F option, governor memory budget, tier gating, pooling | Peak ≤ steady + 10% in scale sweep | P2.6/P2.8 |
+| K06 | R11G11B10F banding / renderability variance | M | M | Completeness probe + RGBA16F fallback; gradient scene gate; policy disable if banding | Format decision recorded from captures | P2.8 |
+| K07 | Velocity/jitter sign-convention errors (silent, visual) | M | H | Written conventions + CPU-reference tests (< 0.5 px); velocity visualization capture | Convention tests + device capture pass | P2.5 |
+| K08 | meshoptimizer vendoring approval withheld | L | M | Reduced-scope fallback: clustering + error estimation, honestly labelled | Owner decision A3 | P2.7 |
+| K09 | LOD generation hitches / cache bloat | M | M | Async jobs, byte budget + LRU, import-time generation preferred | No render-thread simplification (host assertion) | P2.7 |
+| K10 | Protected-path approvals stall stages | M | M | Header-only patterns first; batch approval asks (§12); no protected edits without approval | Approvals A3–A5 resolved | All |
+| K11 | Device access unavailable → evidence gap | M | H | Ask A6 early; emulator evidence labelled; host gates still merge; sign-off blocked honestly | ≥ 2 device tiers available | P2.9 |
+| K12 | Metric overfitting / benchmark gaming | M | M | Pre-registered criteria (this doc); temporal metrics alongside PSNR; owner visual review | Sign-off includes human visual review | P2.9 |
+| K13 | PR #4 topology drift (base line unmerged; main lacks BART/SSAO) | M | M | P2 branches from PR #4 head line; rebase if owner merges; no merge by programme | Owner decision A2 | All |
+| K14 | P2 numbering collision (ledger P2 = world-scale) | H | L | `p2-bart-*` packet prefix; owner renumber decision A1 before first packet | Renumber decision recorded | All |
+| K15 | AI scope creep / fake-inference pressure | M | M | P2.10 optional, time-boxed, kill criteria; `LocalAi` gate stays honest; editor ai/ layer untouched | Spike report or explicit deferral | P2.10 |
+| K16 | Sanitizers advisory → memory/thread regressions slip | M | M | Local sanitizer runs per stage; recommend required status (A5) | Sanitizers required or local-run discipline recorded | All |
+| K17 | FXAA×TAA / MSAA×TAA double-filtering regressions | M | M | Explicit AA-mode policy + resolver tests; default exclusivity; override documented | Policy tests green; captures clean | P2.3/P2.6 |
+| K18 | Tiler bandwidth surprises (history resolve cost invisible in ALU estimates) | M | M | Per-pass GPU timing (not estimates) drives budgets; bandwidth ledger labelled estimate | Device per-pass costs calibrated | P2.6/P2.8 |
+| K19 | Jitter breaks picking/raycast/editor math | M | M | Unjittered matrices retained for all non-render queries; picking tests | Picking parity tests green | P2.5 |
+| K20 | Scale-change history preservation introduces stale-content artifacts | M | M | Reprojection + validation on scale change; reset on any failed validation; capture tests | Scale-sweep captures clean | P2.6/P2.8 |
+
+---
+
+## 11. Resource, dependency & licensing analysis
+
+**Rule: no paid services, no cloud APIs, no mandatory internet.** Everything below is free,
+offline-capable and CI-compatible. Existing vendored deps live in `third_party/` (verified:
+`glm`, `khronos`, `lua`, `nlohmann`, `stb` — with license files present); P2 follows that
+convention.
+
+### 11.1 Dependencies
+
+| Dependency | License (verified) | Use | New? | Approval |
+|---|---|---|---|---|
+| meshoptimizer | MIT [R12] | QEM simplification + vertex optimization (P2.7) | **Yes** — vendor into `third_party/meshoptimizer/` | **A3** (dep + protected CMakeLists) |
+| FLIP (NVlabs) | **BSD-3-Clause** — LICENSE text read directly [R22]; GitHub's "NOASSERTION" label is a detector artifact of the SPDX trailer | Perceptual metric (P2.9, host-side tool) | Yes — host/test tooling only, never in the app | Standard review |
+| stb_image_write | MIT/public-domain (already vendored, `third_party/stb/`) | PNG capture output (P2.9) | **No** | None |
+| stb_image, glm, lua, nlohmann, Khronos headers | Existing vendored licenses | Unchanged | No | None |
+| FSR1 (`ffx_fsr1.h`) | MIT — license.txt read directly [R7] | **Reference** for EASU/RCAS math; GLSL-portable header exists. If any code is adapted, retain the MIT notice; preferred: clean implementation of the published algorithm with attribution | Only if adapted | Standard review |
+| FSR2 | MIT [R3][R4] | **Reference only** — compute-only HLSL, not portable to ES 3.0; algorithmic ideas (jitter, depth clip, YCoCg clamp, reactive mask, mip bias) | No | None |
+| Snapdragon GSR/SGSR2 | BSD-3-Clause [R5][R6] | **Reference** for the 2-pass fragment TAAU design; if code adapted, retain notice | Only if adapted | Standard review |
+| ncnn | BSD-3-Clause [R15] | **Optional spike only** (P2.10) | Only if spike approved | **A8** |
+| LiteRT | Apache-2.0 [R16][R17] | **Optional spike only**; bundled runtime (no GMS/Play-services dependency) | Only if spike approved | **A8** |
+| AI model weights | Must be verified | Spike: train a tiny own model on permissively-licensed data → own weights (cleanest); no downloaded weights of unclear license | Only if spike approved | **A8** |
+
+**Licensing discipline**: every vendored/adapted component keeps its license file; attribution
+recorded in `docs/` alongside the component; no GPL/AGPL anywhere; no runtime download of models
+or code; the app remains fully functional offline with AI absent.
+
+### 11.2 Hardware & access
+
+- **Samsung Galaxy A17 5G** (Exynos 1330, Mali-G68 MP2, 1080×2340@90 Hz, 4/6/8 GB) — the
+  compatibility floor and primary tuning target [R19][R21]. **Access is an owner ask (A6)**;
+  without it, all **[device]** criteria remain unverified and P2 cannot sign off.
+- One **mid-tier** (e.g. Snapdragon 7-series / Dimensity 8000-class) and one **high-tier**
+  (8-series / Dimensity 9000-class) Android device — capability-tier validation.
+- Desktop GL (any existing dev machine) — labelled desktop evidence, not a substitute for mobile.
+- Emulator — API-gating checks only, labelled.
+
+### 11.3 People & time (planning estimates, not commitments)
+
+| Stage | Estimate (engineer-weeks) |
+|---|---|
+| P2.1 | 1–1.5 |
+| P2.2 | 0.5–1 |
+| P2.3 | 1.5–2 |
+| P2.4 | 1–1.5 |
+| P2.5 | 1.5–2 |
+| P2.6 | 2–3 |
+| P2.7 | 1–1.5 |
+| P2.8 | 1–1.5 |
+| P2.9 | 1–2 (continuous) + final integration |
+| **Core programme** | **≈ 10–15** |
+| P2.10 (optional) | ≤ 2, time-boxed |
+
+One engineer can run the sequence in §8; two engineers pair tracks A+C and B+D. No new
+toolchain requirements: NDK 27.0.12077973, CMake 3.22.1, JDK 17 (CI), host g++ 12.2 (verified
+this session). CI minutes: existing GitHub Actions; capture artifacts add storage, not minutes.
+
+---
+
+## 12. Final recommendation
+
+### 12.1 Verdict
+
+**Approve the P2 programme as scoped.** The verified evidence (§2) shows BART P1 is a real,
+tested skeleton with the right architectural seams — RHI, render graph, capability tiers,
+backend resolver, CPU reference — but its intelligence is currently blind (no GPU timing, no
+thermal input), its quality levers are mostly dead (D1), its spatial path corrupts HDR (D2),
+and its temporal path is experimental (D3). None of these are reasons to redesign; all are
+reasons to execute the incremental programme in §7, which converts BART into a *measured,
+coordinated, production-quality* adaptive system without touching the working architecture,
+the serialization format, or P1 behaviour.
+
+The three decisions that most determine P2's success:
+1. **Measurement before intelligence** (P2.1 first) — every later tuning decision depends on it.
+2. **Conventional TAAU before AI** (P2.6 flagship; P2.10 optional spike) — the evidence (§5.I)
+   says a 2-pass fragment TAAU beats a tiny CNN on latency/power/risk on this device class.
+3. **Evidence before defaults** (P2.9 gate) — `bartEnabled` flips on only against recorded
+   device A/B results and visual sign-off, never against documentation.
+
+### 12.2 Approval asks (owner decisions required)
+
+| # | Ask | Blocks |
+|---|---|---|
+| **A1** | Resolve the P2 numbering collision: directive P2 = BART vs ledger/roadmap P2 = world-scale. Renumber world-scale (e.g. P3) or adopt `p2-bart-*` packet prefixes. | First P2 ledger packet |
+| **A2** | PR #4 topology: confirm P2 branches from the PR #4 head line (BART+SSAO exist there, not on `main`); owner decides if/when PR #4 merges. **This programme does not merge it.** | Branch base certainty |
+| **A3** | Approve meshoptimizer (MIT) vendoring into `third_party/` + the protected `CMakeLists.txt` edit. | P2.7 full scope |
+| **A4** | Approve a platform adapter `.cpp` (+ CMake) for thermal/memory if header-only is insufficient. | P2.2/P2.8 implementation shape |
+| **A5** | Approve CI workflow edits: capture/telemetry artifacts + golden-image host job; consider making sanitizers merge-required. | P2.9 CI integration |
+| **A6** | Provide device access: A17 5G + one mid-tier + one high-tier. | All **[device]** criteria and final sign-off |
+| **A7** | Confirm the default-flip gate: `bartEnabled` stays off until P2.9 sign-off passes. | Expectation alignment |
+| **A8** | Optional: authorize the time-boxed P2.10 AI feasibility spike (kill criteria in §7). | P2.10 only; never blocks P2 |
+
+### 12.3 What P2 delivers — and deliberately does not
+
+**Delivers**: real GPU telemetry and bound classification; native thermal intelligence; a
+deterministic cross-pass governor with every lever wired; HDR-correct edge-adaptive spatial
+reconstruction with native-res UI; velocity/jitter/cut infrastructure; a production mobile-first
+TAAU; error-driven seam-preserving LOD; pooled, format-intelligent memory behaviour; and a
+device-validated evidence package with an auditable default-flip decision.
+
+**Does not deliver** (§7.1): world-scale/ECS work, skinning/animation, transparency sorting,
+texture compression/streaming, VRS/foveation, GPU-driven rendering, a Vulkan backend, any PR
+merge/release, any serialization change, or any AI production dependency.
+
+### 12.4 Immediate next steps (on approval)
+
+1. Record A1/A2 decisions; create the `p2-bart-gpu-timing` ledger packet (P2.1) and
+   `p2-bart-spatial-hdr` (P2.4) — the two independent starting stages.
+2. Request A6 device access in parallel (longest lead time).
+3. Implement P2.1 + P2.4 on a branch from the PR #4 head line; host gates green; first device
+   capture session as soon as A6 lands.
+4. Proceed per §8.2; every stage updates `docs/BART.md` + ledger + honesty boxes; P2.9 assembles
+   the final evidence package and the owner makes the default-flip decision.
+
+**Closing statement.** P2 succeeds when BART demonstrably renders a better image at the same
+cost — or the same image at lower cost — on real devices, with every claim traceable to a
+recorded run, and with graceful, tested fallbacks everywhere. Anything less is progress
+reported honestly, not success claimed prematurely.
+
+---
+
+## Appendix A — Sources
+
+All sources below were consulted for this report. "Read" = content fetched and read in this
+session (or, for R17, read from the repo). "Indirect" = listed on a read page but not itself
+re-read; claims relying on it are softened in the body. URLs are the exact locations consulted.
+
+| Ref | Source | URL / location | Status | Supports |
+|---|---|---|---|---|
+| R1 | Khronos `EXT_disjoint_timer_query` extension spec | https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/main/extensions/EXT/EXT_disjoint_timer_query.txt | Read (chunks 0–1) | §5.A: query API, ns units, async poll, GPU_DISJOINT invalidation, counter bits, one-active-query rule, tiler caveat |
+| R2 | Android NDK thermal reference (`AThermal_*`) | https://developer.android.com/ndk/reference/group/thermal | Read (all chunks) | §5.B: API levels 30/31/36, status enum, headroom semantics/NaN/1 Hz, listener threading |
+| R3 | AMD FSR2 README (2.2.1) | https://raw.githubusercontent.com/GPUOpen-Effects/FidelityFX-FSR2/master/README.md | Read (multiple chunks) | §5.D/E: jitter, inputs, depth clip, YCoCg clamp, reactive mask, reset, mip bias, FP16/FP32, memory figures, pass order, RCAS details |
+| R4 | AMD FSR2 repository | https://github.com/GPUOpen-Effects/FidelityFX-FSR2 | Read (via README/repo) | §5.D: MIT license, compute-only HLSL CS_6_2, DX12/Vulkan only |
+| R5 | Snapdragon GSR — SGSR v2 README | https://raw.githubusercontent.com/SnapdragonStudios/snapdragon-gsr/main/sgsr/v2/README.md | Read | §5.D: 2-pass fragment variant for mobile, Convert/Upscale, clipToPrevClip, zero static velocity, bSameCamera, reset, MotionDepthClip formats |
+| R6 | Snapdragon GSR repository README | https://raw.githubusercontent.com/SnapdragonStudios/snapdragon-gsr/main/README.md | Read | §5.E: BSD-3, SGSR1 single-pass 12-tap Lanczos-like + adaptive sharpen, native-res UI guidance |
+| R7 | AMD FSR1 repository + `ffx_fsr1.h` + `license.txt` | https://github.com/GPUOpen-Effects/FidelityFX-FSR (header/license read via codeload tarball of `master`) | Read (repo page + header + license text) | §5.E: MIT; EASU 12-tap adaptive radial Lanczos-2, 2×2 neighbourhood clamp, 1×–4× area; RCAS max-sharpness solve, noise limiting, stops-based sharpness; post-tonemap LDR design + "before UI composite" guidance |
+| R8 | Garland & Heckbert, *Surface Simplification Using Quadric Error Metrics*, SIGGRAPH 97 | https://mgarland.org/files/papers/quadrics.pdf | Read (chunks 0–3) | §5.F: pair contraction, 10-float quadrics, aggregation/non-manifold, clustering critique (§2 quote), discontinuity constraint quadrics (§6), timings |
+| R9 | Garland quadrics project page | https://mgarland.org/research/quadrics.html | Read | §5.F: authoritative listing of the paper, Vis 98 follow-up and thesis |
+| R10 | Garland & Heckbert, *Simplifying Surfaces with Color and Texture using Quadric Error Metrics*, Vis 98 | https://mgarland.org/files/papers/quadric2.pdf | **Indirect** (listed on R9; not re-read) | §5.F: attribute-quadrics extension (claim softened; meshoptimizer is the practical embodiment relied on) |
+| R11 | Garland, PhD thesis CMU-CS-99-105 | https://mgarland.org/files/papers/thesis.pdf (as listed on R9) | **Indirect** (not re-read) | §5.F: full treatment reference only |
+| R12 | meshoptimizer README | https://raw.githubusercontent.com/zeux/meshoptimizer/master/README.md | Read (multiple chunks) | §5.F/P2.7: MIT, simplify/withAttributes/Permissive/Sloppy, vertex locks, normalized error + screen-space rule, vertex-cache/fetch optimization, meshlets |
+| R13 | Shi et al., *Real-Time Single Image and Video Super-Resolution Using an Efficient Sub-Pixel Convolutional Neural Network* (ESPCN), CVPR 2016 | https://arxiv.org/abs/1609.05158 | Read | §5.I: LR-space features + sub-pixel conv, real-time 1080p, +0.15 dB image/+0.39 dB video |
+| R14 | Dong et al., *Accelerating the Super-Resolution Convolutional Neural Network* (FSRCNN), ECCV 2016 | https://arxiv.org/abs/1608.00367 | Read | §5.I: compact hourglass, deconv last, >40× vs SRCNN, real-time generic CPU |
+| R15 | ncnn README | https://raw.githubusercontent.com/Tencent/ncnn/master/README.md | Read | §5.I: BSD-3, no third-party deps, CPU+Vulkan, pnnx, Android prebuilts |
+| R16 | LiteRT GPU delegate (Android) | https://ai.google.dev/edge/litert/android/gpu | Read | §5.I: GPU delegate ES/OpenCL backends, bundled vs Play-services runtime |
+| R17 | Repo-local verified skill: LiteRT runtime operations | `.agents/skills/litert-runtime/SKILL.md` (this repository) | Read (local file) | §5.I: single-thread confinement, buffer reuse, async GPU enqueue ⇒ readback-inclusive timing, warm-up, GPU→CPU fallback |
+| R18 | Android NDK `AHardwareBuffer` reference | https://developer.android.com/ndk/reference/group/a-hardware-buffer | Read (chunk 0) | §5.I: zero-copy sharing, EGL/Vulkan import paths, format/usage probing; sharing ≠ synchronization |
+| R19 | GSMArena — Samsung Galaxy A17 5G | https://www.gsmarena.com/samsung_galaxy_a17_5g-14041.php | Read | §2/§5: Exynos 1330, 1080×2340 90 Hz, RAM variants (device baseline, not ceiling) |
+| R20 | Khronos wiki — `glBlitFramebuffer` | https://www.khronos.org/opengl/wiki/GlBlitFramebuffer | Read | §2.6: multisample blit rules (identical rects, NEAREST depth, matching formats, non-MSAA draw FB) |
+| R21 | NanoReview — Samsung Galaxy A17 5G | https://nanoreview.net/en/phone/samsung-galaxy-a17-5g | Read | §5: Mali-G68 MP2 @949 MHz, 64 units, ~121.5 GFLOPS (corroborates R19) |
+| R22 | NVlabs FLIP — LICENSE file | https://github.com/NVlabs/flip (LICENSE read via GitHub API) | Read (license text) | §9/§11: FLIP is BSD-3-Clause (SPDX trailer causes GitHub's NOASSERTION label) |
+
+**Source policy note.** Recommendations rest on primary sources (Khronos registry/specs, Android
+NDK reference, vendor algorithm repositories, original papers). Device specs come from two
+independent listings and are treated as approximate until probed on hardware. No blog/marketing
+source is load-bearing for any recommendation. Where a cited work was not directly read
+(R10, R11), the body says so and relies on the directly-read embodiment instead.
+
+---
+
+*End of report. Research and planning only — no source files were modified, no commits, pushes,
+PRs or merges were made, and no device performance is claimed. All repository gates re-verified
+green this session: 205 host test cases / 0 failures, GL-isolation check, agent-policy check,
+ledger validation (25 packets: 19 done, 5 proposed, 0 in progress).*
