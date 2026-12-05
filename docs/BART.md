# BART — BURHAN ADAPTIVE REALITY TECHNOLOGY

Status: **P1.9 implementation landed, host-verified**. Physical-device measurements and visual
sign-off are still required. This document describes what exists in the tree, not what is planned.

BART is the engine's adaptive graphics system. It is **not Bloom** (a post effect) and it is **not
BART-99** (the separate extreme asset compression/reconstruction R&D programme). BART decides how
much rendering work to do each frame so that perceived quality survives contact with real hardware.
The Galaxy A17 5G is a compatibility/test target; nothing in BART is capped by its specification.

## 1. What is implemented

| Subsystem | Real implementation | Where |
| --- | --- | --- |
| Hardware detection/profiles | `HardwareProfile` built from RHI capabilities, memory budget and CPU count; score-based `CapabilityTier` (`unknown/low/medium/high/ultra`) from measured capabilities, not device names | `rendering/bart.hpp`, `Engine::initializeGraphics()` |
| Adaptive rendering | Frame-time-filtered controller with deadband, cooldown, asymmetric response, thermal penalties, resolution/shadow/texture/mip/post decisions | `bart::AdaptiveController` |
| Perceptual detail | Screen-space triangle/pixel tests, distance falloff, selection/importance protection, real LOD selection and shadow-cost decisions | `bart::perceptualDetail`, `Renderer::computePerceptualDecisions()` |
| Spatial reconstruction | Edge-aware Catmull-Rom upscaler with local-contrast restoration and chroma preservation; GPU shader + deterministic CPU reference. HDR-safe: no upper clamp before exposure/ACES (P2-BART-2.4) | `shaders/bart_spatial.frag`, `bart::upscaleSpatial()` (8-bit), `bart::upscaleSpatialLinear()` (linear float HDR) |
| Temporal reconstruction | **Experimental** depth-reprojected history, 3×3 neighbourhood clamp, disocclusion rejection, explicit history reset | `shaders/bart_temporal.frag` |
| Local AI | Optional backend contract. No runtime or model ships. Requests resolve to spatial with an explicit reason; AI is never simulated | `bart::resolveBackend()` |
| Texture/material enhancement | Role-aware sRGB vs linear uploads, mipmaps, separate cache entries per role, real counters; fixes normal/metallic-roughness data corruption | `AssetDatabase::texture(device, id, role)`, `materialTextures()` |
| Mesh LOD generation | Deterministic vertex-clustering decimation, degenerate removal, normal rebuild, honest "not generated" result | `rendering/bart_mesh.hpp`, `AssetDatabase::meshLod()` |
| Hardware-aware optimisation | Capability-clamped MSAA, shadow resolution, reduced shadow/post decisions, texture mip bias, memory-aware tiering | `bart::QualityDecision`, `capability_tier.cpp` |
| Renderer integration | Scaled HDR scene target, MSAA resolve, separate `bart.reconstruct` graph pass, native-resolution ping-pong history, post reads reconstructed image | `renderer.cpp` |
| Telemetry | `RenderStats::bart*`, `stats["bart"]` JSON, engine thermal provider (on Android, the NDK thermal adapter, P2-BART-2.2). GPU frame time is measured by the renderer through `GL_EXT_disjoint_timer_query` with explicit validity states (P2-BART-2.1); `engine.setGpuFrameTime` is a deprecated no-op | `renderer.hpp`, `renderer.cpp`, `rhi/gpu_timing.hpp`, `rhi/gl_device.cpp` |

### What BART does not claim

- No GPU frame-time, bandwidth or thermal improvement has been measured on a physical device.
- No AI model is shipped and no local inference is executed. The AI path is a gated contract with a
  fully functional conventional fallback, not a claim that AI works.
- Temporal reconstruction is experimental and off by default. It needs two native-resolution HDR
  targets plus depth and history; it is not a replacement for a future motion-vector TAA.
- Vertex-clustering LOD is a real but bounded simplification method. It does not preserve UV seams
  or silhouette error guarantees like a dedicated meshoptimizer; those are future improvements.
- BART-99-style neural asset compression is not part of this milestone.

## 2. Architecture

```
RHI capabilities ──► HardwareProfile ──► CapabilityTier
                                            │
Engine frame timer ─► FrameTelemetry ─► AdaptiveController ──► QualityDecision
ThermalProvider (optional, injected) ───────┘                     │
                                                                  ├─ renderScale
                                                                  ├─ lodBias / shadow / mip / post
                                                                  └─ thermal + budget reasons
                                                                            │
Renderer: scene (scaled, optional MSAA) ─► resolve ─► bart.reconstruct ─► post (native)
                     ▲                                     │
              PerceptualDetail ◄── camera, bounds, selection/importance
                     │
               AssetDatabase.meshLod / texture(role)
```

- The RHI is the only GPU surface. BART headers do not include GL, Vulkan or Metal.
- Every technique has an independent toggle in `bart::TechniqueToggles`; the master switch is
  `RenderSettings::bartEnabled` (default **off**, preserving pre-BART rendering).
- Unsupported paths fall back: no MSAA → single-sample target; no HDR → LDR direct path; no spatial
  shader → native target; no temporal history → spatial; no local AI → spatial with reason.
- The implementation is header-only because `CMakeLists.txt` and `tests/CMakeLists.txt` are
  protected paths. This avoids a silent build-system change and works with both the Android list and
  the host compile script.

## 3. Adaptive algorithm

1. Measure the frame's cost. The controller input is a **valid GPU sample** when one exists
   (`GL_EXT_disjoint_timer_query`, P2-BART-2.1). Otherwise it is CPU submission time
   (`RenderStats::cpuMilliseconds`). The present interval (`FrameTimer::rawDeltaSeconds`) is
   telemetry only and is never a cost. The thermal state comes from the platform through `ThermalProvider` (on Android, see §3a).
2. Filter with an asymmetric EMA: fast attack on slow frames, slow release, so a single hitch cannot
   oscillate the resolution.
3. Thermal pressure (`Throttling` or `Critical`) cuts scale by the thermal penalty. The cut waits for
   the cooldown, except for a first or escalating pressure, which is answered at once. Floors and
   hysteresis apply (§3a). `Warm` tightens the budget by 5%.
4. Otherwise change at most one `scaleStep` when the filtered frame time is outside the deadband and
   the cooldown has elapsed. Severe overload bypasses the cooldown to protect the experience.
5. Clamp to `[bartMinScale, bartMaxScale]`. Derive LOD bias, shadow-resolution scale, texture mip
   bias, reduced shadow/post flags and temporal-history validity.

`bartTargetFrameMs` defaults to 16.67 ms and is user/platform configurable (a 30 fps mode can set
33.3 ms). Decisions are deterministic for the same inputs.

## 3a. Thermal intelligence (P2-BART-2.2)

Ledger `p2-bart-2-2-native-thermal`. Host-tested only. No Android device has run this path.

**Provider.** `platform/android_thermal.hpp` is header-only, so the protected `CMakeLists.txt` is
unchanged. It implements `bart::ThermalProvider` over the NDK thermal API. `libandroid.so` is opened
with `dlopen`, and each `AThermal_*` symbol is resolved with `dlsym`. A missing symbol means
"not supported on this OS". `minSdk` stays at 26.

| NDK call | API | Use |
| --- | --- | --- |
| `AThermal_acquireManager`, `AThermal_releaseManager` | 30 | Manager lifetime. Released once, in the destructor |
| `AThermal_getCurrentThermalStatus` | 30 | Throttling state, polled every 0.5 s |
| `AThermal_getThermalHeadroom(manager, 10)` | 31 | Advisory forecast, polled every 1.5 s. The NDK returns NaN when polled more often than about once per second |

No thermal listeners are registered. Listener callbacks run on platform threads, and the NDK says
the headroom listener does not replace polling. Polling avoids a callback-lifetime hazard.

**Status mapping** (`mapStatus`). This is a design choice that needs device validation.

| `AThermalStatus` | Value | BART `ThermalState` |
| --- | --- | --- |
| ERROR | -1 | Unknown (counted in `statusErrors`) |
| NONE | 0 | Nominal |
| LIGHT | 1 | Warm |
| MODERATE | 2 | Throttling |
| SEVERE, CRITICAL, EMERGENCY, SHUTDOWN | 3 to 6 | Critical |
| any other value | | Unknown |

Thermal status is platform throttling state. It is not battery temperature, GPU temperature or SoC
temperature, and it is never converted to degrees. Headroom is dimensionless. 1.0 is the platform's
SEVERE threshold, values can exceed 1.0, and negative values are clamped to 0. NaN or a non-finite
value means "no forecast", not zero.

**Telemetry model.** Two channels, kept apart. Status (`ThermalState`) drives the governor.
Headroom (`ThermalHeadroom { valid, value, forecastSeconds }`) is advisory. `stats["bart"]` reports
`thermal` (the state the controller reads), `thermalSource` (`android-ndk` or `unsupported`),
`thermalStatusRaw` (null until a successful poll), `thermalStatusErrors`, `thermalHeadroom` (null
when invalid) and `thermalHeadroomForecastSeconds`.

**Governor** (`AdaptiveController::update`).

1. Pressure levels: Critical is 2 and Throttling is 1. Warm, and a headroom forecast of at least
   1.0, are **guards**. A guard blocks recovery. It never cuts by itself.
2. Cut: under pressure, scale falls by `max(thermalScalePenalty, scaleStep)`. This happens only when
   the cooldown has elapsed, or when the pressure level has risen above the level already answered in
   this episode. So a first or escalating pressure is answered at once.
3. Floors: Throttling stops at `thermalFloorScale` (0.70). Critical may go down to `minScale` (0.50).
   A cut never raises a scale that is already below its floor.
4. While Throttling or Critical, frame-budget decreases are suspended, and the thermal rule owns the
   decision. Warm keeps its existing 5% budget tightening.
5. Hysteresis and recovery: recovery steps need `thermalClearFrames` (90, about 1.5 s at 60 fps) with
   no guard active. After that, scale rises by one `scaleStep` per cooldown. It never jumps to 1.0.
6. CPU and GPU reasoning: resolution relieves only GPU-bound work. A thermal cut without a valid GPU
   sample still applies, because throttling lowers CPU and GPU clocks alike. The reason then reads
   `cpu-bound: relief limited`.

**Outputs.** The renderer consumes `renderScale`, the SSAO tier (`reducedSsao`) and `lodBias`.
`reducedPost`, `reducedShadows`, `shadowResolutionScale` and `textureMipBias` are computed but
**not consumed** by any renderer path. They are not thermal controls, and must not be reported as
such until they are wired and measured.

**Limitations.**

- No device has run the NDK thermal path. Behaviour is unverified.
- The SEVERE to Critical mapping is a design choice pending device data.
- API 26 to 29 have no thermal symbols and therefore no signal. Headroom needs API 31.
- Headroom is advisory and unvalidated.
- The engine never fabricates a value. An unsupported OS reports `Unknown`, which applies no thermal
  pressure.

**Device validation required** (not performed). On a Galaxy A17 5G (minimum reference) and at least
one API 31+ device: run a sustained load with BART on for about 15 minutes, and record
`stats["bart"]` over time. Check that status transitions match the mapping, that headroom is a
finite value rather than NaN, that the polling cadence holds, that cuts stop at the floors, and that
recovery is gradual. Also check that teardown is clean when the surface is destroyed.

## 4. Evidence

### Host (this change)

- `./scripts/build-host-tests.sh --run`: **209/209, 0 failures** after P2-BART-2.4 (205 at the
  pre-change base `03eca48`, measured on this host with g++ 12.2; the older "188" figure is stale).
- `python3 scripts/check-gl-isolation.py`: **gl isolation ok**.
- Sanitizers: see `docs/agents/INTEGRATION_LOG.md` for the exact commands and results.
- Deterministic CPU benchmark (synthetic 128×128 RGBA, same image at each scale, no GPU timers):

| Mode | Source | Modelled GPU work | PSNR vs original | MSE |
| --- | --- | --- | --- | --- |
| original | 128×128 | 1.0000 | 99.000 dB | 0.000 |
| BART spatial 0.75 | 96×96 | 0.5625 | 21.960 dB | 414.102 |
| BART spatial 0.50 | 64×64 | 0.2500 | 22.014 dB | 408.959 |
| BART spatial 0.35 | 45×45 | 0.1236 | 19.581 dB | 716.042 |

"Modelled GPU work" is `sourcePixels / outputPixels`; it is **not** a GPU timing. PSNR/MSE are real
measurements of the CPU reference upscaler against the original image. The numbers show the expected
quality/work trade-off, not a claim of superior visual quality.

Real mesh LOD reduction (uvSphere 64×48, 6144 source triangles, same algorithm the asset database
uses):

| LOD | Triangles | Ratio | Vertices |
| --- | --- | --- | --- |
| 1 | 2970 | 48.3% | 1487 |
| 2 | 1056 | 17.2% | 530 |
| 3 | 482 | 7.8% | 243 |
| 4 | 350 | 5.7% | 177 |

### Automated

- 39 BART cases in `tests/test_bart.cpp`, 21 of them added by P2-BART-2.2 (9 governor, 12 adapter).
  Topics: tiers, adaptive deadband/cooldown/thermal, toggles/fallbacks, perceptual
  protection, deterministic upscaler, benchmark separation, role transfer functions, real LOD
  generation, scaled renderer targets, MSAA+BART coexistence, temporal history, engine JSON.
- The renderer's 40-event GL call-order test still passes unchanged with BART disabled (default).

### Physical device

- Not run. Required next: Galaxy A17 5G frame-time/thermal captures, BART on/off A/B, memory and
  bandwidth counters where the platform exposes them, and visual captures for spatial/temporal
  reconstruction. Results must be recorded here before any quality or performance claim.

## 5. Controls and diagnostics

```cpp
RenderSettings settings = renderer.settings();
settings.bartEnabled = true;          // master switch
settings.bartTargetFrameMs = 16.67f;  // 33.3 for a 30 fps mode
settings.bartMinScale = 0.5f;
settings.bartMaxScale = 1.0f;
renderer.setSettings(settings);

auto& toggles = renderer.bart().toggles();
toggles.adaptiveResolution = true;
toggles.perceptualDetail = true;
toggles.spatialReconstruction = true;
toggles.temporalReconstruction = false;  // experimental
toggles.assetEnhancement = true;
toggles.hardwareOptimization = true;
toggles.aiReconstruction = false;        // no model/runtime ships

engine.setThermalProvider(&platformThermal);  // optional; the engine attaches the Android adapter by default
// GPU frame time is measured by the renderer (P2-BART-2.1); there is no injection call.
```

`stats["bart"]` reports enablement, tier, render scale, scene/output extents, backend, reason,
perceptual reductions, adaptations, thermal throttles, thermal source and headroom (`thermalSource`, `thermalStatusRaw`, `thermalHeadroom`), GPU timing (`gpuFrameMs`, `gpuTimingState`,
`gpuTimingReason`, `frameTimeSource`), present interval and sRGB/linear/mipmap texture counts.

## 6. P1.9 subphase record (dependency order)

1. **Research/feasibility** — RHI surface, frame target/resolve flow and asset roles inspected;
   conventional fallbacks selected.
2. **Architecture/interfaces** — `bart.hpp` toggles, controller, backend resolver, telemetry.
3. **Hardware detection/profiles** — capability-derived tiers + engine hardware profile.
4. **Adaptive rendering** — frame-time/thermal controller and scaled HDR targets.
5. **Perceptual detail** — real LOD generation/caching, selection/importance protection, shadow
   culling.
6. **Reconstruction/upscaling** — spatial GPU path + CPU reference; experimental temporal path;
   optional local-AI gate with honest fallback.
7. **Asset enhancement** — role-aware sRGB/linear uploads, mipmaps, real counters.
8. **Renderer integration** — graph pass, MSAA resolve before reconstruction, native post.
9. **Automated tests** — 188 host cases; MSAA tests included in the same milestone evidence.
10. **Benchmarks** — deterministic original-vs-BART quality and modelled work, real mesh LOD
    reductions; physical-device benchmark procedure defined above.

## 6a. P2-BART-2.4 record: HDR-correct spatial reconstruction

Scope: report defect D2. `bart_spatial.frag` clamped its sharpened output to `[0,1]` before
`post.frag` applied exposure and ACES, so highlights above 1.0 were lost on BART frames.

Change: the upper clamp became `max(sharpened, vec3(0.0))`. The reconstruction target keeps its
existing format. The HDR path is `Rgba16f`. When HDR is inactive, the scene target is `Rgba8Unorm`,
so the clamp had no visible effect there. The fix matters only on HDR-capable devices.

Evidence, by category (no claim beyond these):

| Category | Result |
| --- | --- |
| Implemented | Shader clamp replaced; `upscaleSpatialLinear()` float CPU reference added |
| Compiled | Host build (g++ 12.2, `-Wall -Wextra -Wpedantic`), 209 cases, 0 failures |
| Host-tested | 4 new tests: highlights above 1.0 survive; overshoot bounded (`4·(1+0.6·sharpness)`); flat-field identity; determinism; invalid-argument rejection; shader contract grep |
| Shader-validated (proxy) | All 16 shaders pass a glslang SPIR-V compile after mechanical GLSL ES 3.10 adaptation (see P2 implementation record). This is **not** a GLES 3.00 driver compile |
| CI-tested | Pending the PR's Android APK build and sanitizer jobs |
| Device-tested | **Not run.** No Galaxy A17 5G capture |
| Visually validated | **Not run** |
| Performance-measured | **Not run.** Removing the clamp has no measured GPU cost |

The sharpen term can exceed the brightest source texel by up to `amount · (color − blur)`. This is
intended and bounded; it is not a clip.

## 7. Relationship to older P1.9 MSAA/sRGB packet

The earlier P1.9 "MSAA + sRGB-correct pipeline" packet was folded into this milestone rather than
lost:

- RHI multisample framebuffers and `resolveFramebuffer` (colour linear, depth nearest in separate
  blits), GL + null implementations, capability clamp, renderer MSAA companion target and resolve
  before post, sRGB EOTF⁻¹ output.
- Regression tests: null resolve, GL multisample renderbuffers/resolve, renderer MSAA fallback,
  capability clamp, MSAA+BART together.
- sRGB texture correctness was completed as part of BART asset enhancement, because a "sRGB-correct
  pipeline" cannot upload normal/metallic-roughness data maps as sRGB colour textures.

See `docs/M3_MASTER_CHECKLIST.md`, `docs/M3_ROADMAP.md` and `docs/agents/backlog.json` for the
current packet state.
