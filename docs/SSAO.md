# SSAO — Screen-Space Ambient Occlusion (P1.10)

Status: **P1.10 implementation landed, host-verified**. Physical-device measurements and visual
sign-off are still required; nothing in this document claims a measured GPU cost or a measured
visual improvement. The Galaxy A17 5G is a compatibility/test target, not a quality ceiling.

This document describes what exists in the tree, not what is planned. The design rules are the
same as BART's: the RHI is the only GPU surface, every technique has a toggle and a conventional
fallback, and no claim is made without a measurement that can back it.

## 1. What is implemented

| Subsystem | Real implementation | Where |
| --- | --- | --- |
| Depth prepass | Depth-only draw of the same visible/LOD-filtered set the opaque pass shades, into a depth-only framebuffer that wraps the scene depth texture; no colour attachment exists, so no colour can be written | `drawSsaoPrepassPass()` in `renderer.cpp`, `ssaoDepthFramebuffer_` |
| AO generation | View-space positions reconstructed from the resolved scene depth (`uInvProjection`); view-space normals from screen-space derivatives; cosine-weighted hemisphere kernel (deterministic, fixed seed, z ≥ 0, progressive spacing); one hashed in-plane rotation per AO texel; range-weighted depth compare | `shaders/ssao.frag` |
| AO resolution | Half scene resolution (`scene/2`), `Rgba16f` with automatic `Rgba8Unorm` fallback | `createSsaoTargets()` |
| Bilateral upsample | Full scene-resolution 5×5 Gaussian × view-space depth weight; AO survives depth edges instead of bleeding across them | `shaders/ssao_blur.frag` |
| Compositing | `pbr.frag` multiplies AO into the ambient term (diffuse + specular IBL approximation) only, on sampler unit 8; direct light and emissive are never occluded | `pbr.frag`, `uAoTex`, `uAoEnabled` |
| Quality tiers | 0 = auto (resolved at draw time from the sampler budget: 9–11 units → Low, 12–15 → Medium, 16+ → High; unreported units → High), 1 = Low (8 taps), 2 = Medium (16), 3 = High (32). Tap count is a draw-time uniform — changing quality never rebuilds targets or programs | `rendering/ssao.hpp`, `resolveSsaoQuality()` |
| BART integration | `bart::QualityDecision::reducedSsao` (thermal Critical or adaptive scale < 0.65) lowers AO by exactly one tier, never below Low, never above the requested tier | `bart.hpp`, `bart_impl.hpp`, `resolveSsaoQuality()` |
| Capability gate | No depth textures, or fewer than 9 sampler units (materials 0–3 + cascades 4–7 + AO on unit 8) ⇒ SSAO disabled with a clamp note; the point-light budget is net of the AO unit; no HDR target ⇒ passes absent, frame renders exactly as before P1.10 | `capability_tier.cpp`, `ssaoFrameActive()` |
| Controls | `RenderSettings::ssaoEnabled` (default **on**), `ssaoQuality` (0=auto/1/2/3), `ssaoRadius` (0.5), `ssaoStrength` (0.6), `ssaoBias` (0.025); clamped to sane ranges by the capability tier | `renderer.hpp` |
| Telemetry | `RenderStats::ssaoApplied`, `ssaoQuality`, `ssaoQualityRequested`, `ssaoReducedByBart`; `stats["ssao"]` JSON block with radius/strength | `renderer.hpp`, `engine.cpp` |
| Graph | `ssao.prepass` → `ssao` → `ssao.blur` before `opaque`; `opaque` reads `ssao.ao`; passes are absent when SSAO is off or unavailable, restoring the pre-P1.10 graph exactly | `buildFrameGraph()` |

### What SSAO does not claim

- **No GPU cost has been measured.** The prepass re-submits every visible opaque triangle
  (vertex cost, not fragment cost), the AO pass is overdraw-free but taps 8/16/32 times per
  half-res texel, and the blur reads full-resolution depth 25 times. On paper this is cheap
  relative to a forward PBR frame; on a real GPU it is unmeasured until the device runs it.
- **No visual sign-off.** Nothing here has been rendered on a physical Galaxy A17 5G or any other
  device in this session. The AO field is mathematically conventional; whether it looks right in
  motion and whether the prepass depth agrees with the MSAA path in every corner case both need
  device eyes and captures.
- **No temporal stability claim.** The hash rotation is static per texel; camera motion will
  shimmer slightly. TAA is the proper fix and is a separate milestone (P3.2).
- **Derivative normals are not per-vertex normals.** `dFdx`/`dFdy` of view position gives flat
  normals within each screen-space quad; smooth surfaces shade AO as if faceted at that scale.
  A geometry-stage normal target (or TBN from the G-buffer that P1.2 deliberately avoided) is the
  upgrade path, at the cost of the second attachment the HDR target does not carry today.
- **The MSAA path shares nothing between the prepass depth and the MSAA depth.** They are two
  writes of the same geometry; both are deterministic and agree, but they cost two clears and
  double depth writes for opaque geometry when SSAO and MSAA are both on.
- **Half-res AO + bilateral blur is a quality trade.** Contact detail smaller than ~2 AO texels is
  lost. That is the standard mobile trade; raising AO resolution is a settings change, not a
  redesign.

## 2. Architecture

```
scene depth texture ◄── ssao.prepass (depth-only FB, same draw set as opaque)
        │
        ▼
ssao (half-res): reconstruct view pos ── depth-derived normal ── hash-rotated cosine kernel
        │           (reject background: clear depth ⇒ AO = 1)
        ▼
ssao.blur (full scene res): 5×5 Gaussian × depth bilateral weight
        │
        ▼
ssao.ao (Rgba16f/Rgba8 full scene res) ──► opaque PBR pass, sampler unit 8
                                              ambient *= AO.r   (ambient only)
```

Ordering contract in the render graph: `sky → shadow.directional → ssao.prepass → ssao →
ssao.blur → opaque → grid → overlay → [bloom] → [bart.reconstruct] → post → [fxaa]`. When SSAO is
disabled or unavailable, the three AO passes are absent and the order is byte-for-byte the
pre-P1.10 order (`sky → shadow.directional → opaque → grid → overlay → …`); the 40-event GL
sequence test is extended deliberately with the new passes and documents the mapping.

Depth provenance, stated precisely: with MSAA off the prepass overwrites the same scene depth
texture the prologue cleared (prologue clear → prepass geometry). With MSAA on the prepass owns the
single-sample scene depth texture exclusively; the MSAA depth renderbuffer resolves into that
texture again at post time with identical geometry values, which is consistent because the same
visible set and LODs were drawn both times.

## 3. Quality tiers and BART

| Request | Meaning | Effective on this device |
| --- | --- | --- |
| `ssaoQuality = 0` | auto | budget from sampler units at startup: 9–11 → Low, 12–15 → Medium, 16+ (or unreported) → High; auto never leaves the device, so stored settings remain `0` until the user picks a tier |
| `ssaoQuality = 1` | Low | 8 taps, half-res AO |
| `ssaoQuality = 2` | Medium | 16 taps, half-res AO |
| `ssaoQuality = 3` | High | 32 taps, half-res AO |

BART pressure (`reducedSsao`) subtracts exactly one tier per frame, never below Low and never
above the request; `stats.ssaoReducedByBart` reports when it actually lowered the tier. The
capability gate disables SSAO outright (with a clamp note, like other tier decisions) when there
are no depth textures or fewer than nine sampler units, and deducts the AO unit from the
point-light budget.

Interaction with other passes, explicitly:

- **MSAA**: AO uses single-sample prepass depth; works with or without MSAA; the AO cost is the
  same either way.
- **BART**: adaptive scale changes re-create scene targets; AO targets follow automatically
  (`createSsaoTargets()` runs inside `createSceneTargets()`); only `ssao.prepass/ssao/ssao.blur`
  re-emit into the new framebuffers — nothing else is rebuilt.
- **Shadows**: independent. The prepass reuses the shadow shader (a position-only transform) and
  the shared visible/LOD set, never the shadow matrices.
- **Bloom/BART/post/FXAA**: untouched; they neither read nor write AO.

## 4. Settings and fallbacks

| Knob | Default | Range / clamp | Behaviour when unsupported |
| --- | --- | --- | --- |
| `ssaoEnabled` | `true` | bool | forced `false` + clamp note when no depth textures or ≤ 8 sampler units; passes absent from graph |
| `ssaoQuality` | `0` (auto) | 0–3 | out-of-range values clamp to High at draw time (garbage degrades, never crashes) |
| `ssaoRadius` | `0.5` | 0.05–4.0 world units | clamped by capability tier; also scales the blur depth sigma |
| `ssaoStrength` | `0.6` | 0.0–1.0 | 0 ⇒ AO field ≈ 1 (no darkening); geometry still traverses the pipeline |
| `ssaoBias` | `0.025` | 0.0–0.25 world units | raises the depth bias; trades contact darkening against self-occlusion acne |

Fallbacks in order: HDR off (device rejected `Rgba16f`) → AO passes never run (no depth texture);
`Rgba16f` AO allocation fails → `Rgba8Unorm` AO targets; shaders fail to build → SSAO off with a
warning, frame renders; capability gate trips → SSAO off with a clamp note; `ssaoEnabled = false`
→ passes absent from the compiled graph, GL call sequence returns to the pre-P1.10 baseline.

## 5. Verification (host runs; nothing assumed)

| Check | Result |
| --- | --- |
| Host suite, clean build, `-Wall -Wextra -Wpedantic` | **205 cases, 0 failures** (was 193; +12 new, incl. 4 renderer-integration + 8 SSAO unit cases) |
| ThreadSanitizer | **205/205 clean** |
| AddressSanitizer + UndefinedBehaviorSanitizer | **205/205 clean** |
| GL isolation gate (`scripts/check-gl-isolation.py`) | **green** — no new `gl::` outside `rhi/`/tests; pinned counts unchanged |
| Agent policy (`scripts/verify-agent-policy.py`), skills check | **green** |
| Stable GL call sequence | deliberately extended with the 3 AO passes (`test_renderer.cpp`, commented deltas); pre-P1.10 order restored exactly when SSAO is disabled |
| Render graph introspection | 10 passes with SSAO on (`sky … ssao.prepass, ssao, ssao.blur, opaque, grid, overlay, bloom, post`); 7 when off (test-asserted) |
| Kernel table | deterministic (fixed seed), hemispheric (z ≥ 0), progressive spacing, angular quadrant coverage asserted |
| APK | built and verified by CI on the PR head; shader packaging count reported by the workflow (16 shader files: 14 existing + `ssao.frag`, `ssao_blur.frag`) |

## 6. Measured results and honesty box

There are **no measured GPU numbers** for SSAO in this session: no device was present, so there is
no AO millisecond cost, no bandwidth figure, no thermal figure, and no visual evidence. Anyone
reading this page for a device-budget decision should treat the pass list (one extra full-screen
pass at half res, one at full res, one depth-only geometry re-submit) as the cost model and ask for
a measurement before shipping on mobile. The BART telemetry fields and `stats["ssao"]` JSON block
exist so that such a measurement can be taken on-device without recompiling; they are inputs to a
device session, not evidence of one.

Known limitations, ranked by how likely they are to bite first:

1. Self-occlusion acne on grazing surfaces at large radius (mitigate via `ssaoBias`, or lower the
   radius; the AO compare is biased toward "not occluded" only by `uBias`).
2. Derivative normals ⇒ faceted AO on smooth meshes; visible on large spheres at close range.
3. Static rotation ⇒ slight shimmer in motion; TAA (P3.2) or an animated per-frame rotation with a
   temporal filter would fix it, both out of scope here.
4. MSAA + SSAO double geometry submission (prepass + MSAA pass); acceptable, but it is real.
5. Half-res AO loses sub-texel contact occlusion; expected on mobile, fixable by resolution knob
   if device budgets allow.

## 7. Galaxy A17 5G device-testing checklist (owner action; not executed in this session)

1. Build the PR APK on the A17 5G (arm64-v8a) via the workflow artifact; confirm the install and
   first-launch editor boot with `ssaoEnabled=true` (default) and MSAA=4 and BART off.
2. Confirm the starter scene renders with AO visibly darkening contact regions (under the three
   cubes and where spheres meet the plane) and **no** halo at the skyline. Record a capture.
3. Toggle `ssaoEnabled=false` at runtime; verify the frame renders identically to P1.9 and the
   `ssao*` graph passes disappear (log line / `stats["ssao"].applied == false`).
4. Cycle `ssaoQuality` 1 → 2 → 3; for each, record frame time on the A17 with the profiler zones
   (`ssao.prepass`, `ssao`, `ssao.blur`, `opaque`) visible in `stats["cpu"].zones[]`. Note the
   30-context rule: if the frame target is 33 ms, judge against that, not 60.
5. Turn BART on and drive the thermal state (or a busy scene) until `reducedSsao` engages;
   confirm `stats["ssao"].reducedByBart == true` and the tier drops by one (High → Medium).
6. Verify capability fallback on a device/emulator with ≤ 8 sampler units or depth textures
   disabled (or by forcing the tier): SSAO must be absent and the clamp note present in the log.
7. Content stress: a scene with ~5k triangles and thin/overlapping geometry at close range;
   look for halos, missing contact darkening, and self-occlusion acne at `ssaoBias=0.025` vs `0.05`.
8. Record: device name, Android version, GPU renderer string (`stats["gpu"].renderer`), mean frame
   ms and 1% low for each quality tier, with BART off. Attach captures to the PR.
9. Memory: report `stats["runtimeSnapshotBytes"]`-style footprint if relevant; AO targets are
   `(scene.w*scene.h*4B…8B) + (w/2)(h/2)*8B` — compute once and write it down, don't guess.
10. If anything fails (black AO, NaN, banding that the blur cannot fix), capture logcat and the
    shader source version; do not patch by disabling the feature silently.

## 8. Naming note (honesty)

The execution directive names this packet **P1.10**. The roadmap's own P1.10 slot is labelled
"IBL / environment map" and the checklist's P3.1 slot covers "SSAO — depth-only pass, tier toggle,
measured cost". This packet implements the directive's SSAO under the directive's number; the
roadmap's P1.10 (IBL) is untouched and P3.1's acceptance criteria are partially satisfied by this
work (implementation + tier toggle done; "measured cost" is not, pending step 4/8 of the checklist).
The checklist and backlog are updated to say exactly that instead of silently renumbering anything.
