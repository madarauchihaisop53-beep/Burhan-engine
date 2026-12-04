# BART P2 implementation record

Living record of the BART P2 programme (adaptive rendering, reconstruction, perceptual quality). The
research basis is `docs/BART_P2_RESEARCH.md`. Where this record and that report disagree, the code
and the measured results here win.

Packet IDs use the `P2-BART-*` namespace. The older world-scale P2 roadmap in
`docs/M3_MASTER_CHECKLIST.md` is not renumbered or overwritten.

## Branch and PR topology

- Working branch: `arena/7d296173-burhan-engine`, branched from `03eca489` (PR #4 head, branch
  `arena/13766739-burhan-engine`). PR #4 itself is not merged, closed, or modified.
- Stacking: this branch's PR targets `arena/13766739-burhan-engine`, so the diff shows only the BART
  P2 change. When PR #4 is merged, the base can be retargeted to `main` with no content change.
- Nothing is merged by the agent. Owner review and merge are required.

## Phase status

| Phase | Status |
| --- | --- |
| 1. Repository audit | Done (git state, PRs, docs, source, tests, CI) |
| 2. Verify research report against code | In progress. Verified items listed below. Unverified items listed as open |
| 3. Baseline report | Host baseline recorded (below). Full report pending remaining verification |
| 4. Packet plan | P2-BART-2.4 executed first. P2-BART-2.1 planned next |
| 5. Implementation | P2-BART-2.4 done. P2-BART-2.1 not started |
| 6. Validation | Host, native gate, proxy shader check done. Device and GPU validation not possible here |
| 7. Delivery | P2-BART-2.4 committed (`60953b7`) and open as PR #6, stacked on PR #4 (`arena/13766739-burhan-engine`). Not merged. CI pending |

## Host baseline

- Commit `03eca48` (pre-change), via `./scripts/build-host-tests.sh --run`: **205 cases, 0 failures**
  (g++ 12.2, `-O2`, 2 cores). Reproduced on a clean HEAD build.
- The research report's "152" and this repo's older "188" figures are stale. Do not use them.

## P2-BART-2.4: HDR-correct spatial reconstruction (ledger `p2-bart-2-4-hdr-spatial`)

**Defect D2 (confirmed in code).** `app/src/main/assets/shaders/bart_spatial.frag` clamped the
sharpened colour to `[0,1]` before `post.frag` applied exposure and ACES. Highlights above 1.0 were
lost on BART frames.

**Scope correction.** The reconstruction target is `Rgba16f` only when HDR is active. With HDR
inactive, `renderer.cpp` (around line 715 and 729) uses `Rgba8Unorm`, and the clamp is harmless
there. The defect affects HDR-capable devices only.

**Change**

- Shader: `clamp(sharpened, 0.0, 1.0)` became `max(sharpened, vec3(0.0))`, with a header contract.
- `bart.hpp` and `bart_impl.hpp`: new `upscaleSpatialLinear()`, a float CPU reference that follows
  the shader step for step (Catmull-Rom taps, cross-neighbourhood clamp, luma-preserving sharpen,
  non-negative floor, no upper clamp). The existing 8-bit `upscaleSpatial()` is unchanged.
- `test_bart.cpp`: 4 new host tests.

**Evidence by category**

| Category | Result |
| --- | --- |
| Implemented | Shader change and float CPU reference |
| Compiled | Host build with `-Wall -Wextra -Wpedantic`: no new warnings from this change |
| Host-tested | 209/209, 0 failures. The 4 new tests: highlights above 1.0 survive; bounded overshoot; flat-field identity and determinism; invalid-argument rejection. Plus a shader-contract grep |
| Native gate | `./scripts/verify-native.sh /tmp/burhan-verify-native`: configure, build (with `BURHAN_ANDROID_COMPILE_CHECK=ON`), 209 cases, 0 failures, exit 0. Shader step skipped (no `glslangValidator`) |
| Shader-validated (proxy) | 16/16 shaders pass the glslang proxy (see below). Not a GLES 3.00 driver compile |
| CI-tested | Pending the PR's Android APK and sanitizer workflows |
| Device-tested | **Not run.** No Galaxy A17 5G |
| Visually validated | **Not run** |
| Performance-measured | **Not run** |

**Overshoot, measured (host, `upscaleSpatialLinear`, 8×8 patch of HDR 4.0 on 0.5 grey, 32×32 output).**
Sharpness 0: peak 4.0000 (filter does not overshoot). Sharpness 0.25: peak 4.0328, bound
`4·(1+0.6·s)` = 4.6. Sharpness 1.0: peak 4.2335, bound 6.4. The overshoot is the intended sharpen term,
not a clip. The first version of the test asserted peak ≤ 4.0 at sharpness 0.25 and failed. The
assertion was wrong, and the test was corrected to the derived bound.

**Caveat.** The CPU reference mirrors the shader by reading, not by GPU comparison. No GPU-versus-CPU
image diff was run. This is an open item for device validation.

## Shader validation method (proxy)

No GLSL compiler is installed on the host, and PyPI has no glslang wheels. I used the
`@webgpu/glslang` npm package (glslang compiled to WebAssembly, dev-only) with the adapter in
`tools/shader-proxy/validate.mjs`. The adapter applies mechanical rewrites (ES 3.10 version,
explicit locations and bindings, std140 wrappers for loose uniforms). The method is documented in
`tools/shader-proxy/README.md`.

- Baseline: 16/16 shaders pass, including the unmodified `pbr.frag` and `ssao.frag`.
- Negative control: a deliberate `float bad = vec3` is rejected at the correct line.
- Limits: it does not model driver precision, driver-specific compile behaviour, or ES 3.00 rules
  that SPIR-V cannot express. Driver compilation is confirmed only on device.

## Verified research-report claims (against code)

| Claim | Status | Evidence |
| --- | --- | --- |
| D2 HDR clamp before post | Confirmed, now fixed | `bart_spatial.frag` (was line 79) |
| Target is Rgba16f | Partly. HDR path only; LDR path is Rgba8 | `renderer.cpp` ~715, ~729 |
| D3 temporal samples current depth at reprojected UV | Confirmed | `bart_temporal.frag:59`. Temporal is experimental, off by default |
| D8 history reset on scale change | Consistent | `createSceneTargets` destroys history, resets `bartHistoryValid_` |
| D9 overlay precedes `bart.reconstruct` | Confirmed | `buildFrameGraph` order |
| Controller uses `max(cpu, gpu, present)` | Confirmed, but GPU term never supplied | `AdaptiveController::update`; `renderer.cpp:1753` passes CPU time only |
| No GPU timing path in RHI or GL | Confirmed | `GlApi`, `Device`, `CmdList`, `RenderGraph` have no query or timer API |
| `FrameTelemetry.gpuFrameMs` default -1 | Confirmed | telemetry struct |
| `ThermalProvider` has no platform implementation | Confirmed | no platform adapter in tree |
| EXT timer tokens | Confirmed against Khronos EXT_disjoint_timer_query spec | not in vendored `gl3.h`; must go in an optional table |

## Still open (not yet verified; do not cite as fact)

- D1: governor outputs (`reducedShadows`, `reducedPost`, etc.) have consumers only in `test_bart.cpp`.
  Re-check before P2-BART-2.1 and P2-BART-2.3.
- D4: `setGpuFrameTime` has callers only in `engine.hpp` and `test_native_bridge.cpp`.
- D5: `engine.cpp` reports thermal `Unknown` on device.
- D7: `memoryBudgetBytes` has no setter outside BART.
- Report §4–§9 claims, and the 5 proposed ledger packets (not BART).

## Next packet: P2-BART-2.1 (GPU timing and telemetry), planned

Scope: an optional `GlApi` timer table (`EXT_disjoint_timer_query`), capability detection, a
disjoint-safe query ring, and `gpuFrameMs` populated only when a real query result is available. No
fake timings. No `BURHAN_GL_FUNCTION_LIST` change, so startup gating is unaffected. The null backend
reports unavailable.

Acceptance: host tests for capability gating, ring behaviour, and disjoint handling against the mock
GL. `gpuFrameMs` stays -1 when the extension is absent. No device timing claim until measured on
Galaxy A17 5G.

## Limitations and device-test requirements

- No device has been used. Frame time, GPU time, thermal, visual quality, and memory or bandwidth
  behaviour are all unmeasured.
- Required on Galaxy A17 5G (Mali-G68): BART on/off frame-time A/B; GPU timing once P2-BART-2.1 lands;
  HDR highlight capture before and after P2-BART-2.4; thermal behaviour over a sustained run.
