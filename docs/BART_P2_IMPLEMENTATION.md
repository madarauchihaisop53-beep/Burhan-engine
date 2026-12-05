# BART P2 implementation record

Living record of the BART P2 programme (adaptive rendering, reconstruction, perceptual quality). The
research basis is `docs/BART_P2_RESEARCH.md`. Where this record and that report disagree, the code
and the measured results here win.

Packet IDs use the `P2-BART-*` namespace. The older world-scale P2 roadmap in
`docs/M3_MASTER_CHECKLIST.md` is not renumbered or overwritten.

## Branch and PR topology

- P2-BART-2.1 PR: #8 (`arena/7d296173-burhan-engine` → `main`), open for review. Not merged.
- Working branch: `arena/7d296173-burhan-engine`, branched from `03eca489` (PR #4 head, branch
  `arena/13766739-burhan-engine`). PR #4 itself is not merged, closed, or modified.
- Stacking: this branch's PR targets `arena/13766739-burhan-engine`, so the diff shows only the BART
  P2 change. When PR #4 is merged, the base can be retargeted to `main` with no content change.
- P2-BART-2.2 is committed to the same branch, so it is also in PR #8 (head `3144845`, base `main`).
- Nothing is merged by the agent. Owner review and merge are required.

## Phase status

| Phase | Status |
| --- | --- |
| 1. Repository audit | Done (git state, PRs, docs, source, tests, CI) |
| 2. Verify research report against code | In progress. Verified items listed below. Unverified items listed as open |
| 3. Baseline report | Host baseline recorded (below). Full report pending remaining verification |
| 4. Packet plan | P2-BART-2.4 executed first, then P2-BART-2.1 and P2-BART-2.2. Next: P2-BART-2.3 (not started) |
| 5. Implementation | P2-BART-2.4 done. P2-BART-2.1 implemented, host-tested and lifecycle-audited. P2-BART-2.2 implemented and host-tested (sections below); device evidence pending for both |
| 6. Validation | Host, native gate, proxy shader check done. Device and GPU validation not possible here |
| 7. Delivery | P2-BART-2.4 committed (`60953b7`) and open as PR #6, stacked on PR #4 (`arena/13766739-burhan-engine`). Not merged. CI pending |

## Host baseline

- Commit `03eca48` (pre-change), via `./scripts/build-host-tests.sh --run`: **205 cases, 0 failures**
  (g++ 12.2, `-O2`, 2 cores). Reproduced on a clean HEAD build.
- `main` at `3089ce6` (P2-BART-2.4 merged): **209 cases, 0 failures**, re-run before P2-BART-2.1.
- With P2-BART-2.1: **234 cases, 0 failures**. After the lifecycle audit: **244 cases, 0 failures** on
  the plain, ASan+UBSan and TSan host builds, and `./scripts/verify-native.sh` exit 0 (see P2-BART-2.1).
- With P2-BART-2.2: **265 cases, 0 failures** on the plain, ASan+UBSan and TSan host builds, and
  `./scripts/verify-native.sh` exit 0 (see P2-BART-2.2). CI on `3144845` green.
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
- D5: `engine.cpp` reported thermal `Unknown` on device, because nothing set a provider. Resolved in
  code by P2-BART-2.2, which attaches the NDK adapter. Device behaviour is unverified.
- D7: `memoryBudgetBytes` has no setter outside BART.
- Report §4–§9 claims, and the 5 proposed ledger packets (not BART).

## P2-BART-2.1: GPU timing and telemetry (ledger `p2-bart-2-1-gpu-timing`)

Problem. BART's controller had no GPU signal. The CPU time around `render()` measures command
submission, not GPU execution. The controller also took `max(cpu, gpu, present)`, so the vsync
interval and CPU-only hitches could drive resolution down.

### What was built

| Piece | Location | Notes |
| --- | --- | --- |
| Backend-neutral timer core | `rhi/gpu_timing.hpp` (header-only, no GL symbols) | `GpuFrameTimer`, `GpuQueryBackend` port, `GpuTimingStatus`, `GpuTimingCapability`, `hasExtensionToken` |
| Optional GL timer table | `rendering/gl_api.hpp/.cpp`: `BURHAN_GL_TIMER_QUERY_FUNCTION_LIST`, `GlTimerQueryApi`, `loadGlTimerQueryApi` | Outside `BURHAN_GL_FUNCTION_LIST`. Resolved under `EXT`-suffixed names. Never part of `GlApi::complete()` |
| GL tokens | `rendering/gl_types.hpp` | `GL_EXTENSIONS` (in vendored header), and the EXT tokens from the Khronos spec (not in vendored header), each with a comment |
| Capability probe and adapter | `rhi/gl_device.cpp`: `GlDevice::initGpuTiming()`, `GlTimerBackend` | Probe order below. Every GL call goes through `GlApi` |
| Device surface | `rhi/rhi.hpp`: `Device::gpuFrameTimer()` (pure virtual), `Capabilities::gpuTiming` | Implemented by `GlDevice` (owns the timer) and `NullDevice` (returns null) |
| Frame bracket and telemetry | `rendering/renderer.cpp` `render()` | Poll, derive state, begin before the frame graph, end after it |
| Validity model | `rendering/bart.hpp`: `GpuSampleState`, `FrameTelemetry::gpuState`, `gpuSampleFrame`, `kGpuSampleMaxAgeFrames = 8` | `gpuFrameMs` is set only for a fresh `Valid` sample |
| Controller input | `rendering/bart_impl.hpp` `AdaptiveController::update()` | Valid GPU sample, else CPU submission. `presentMs` excluded. `QualityDecision::frameTimeSource` reports which |
| Stats | `RenderStats::gpuFrameMs`, `gpuTimingState`, `gpuTimingReason`; `stats["bart"]` in `engine.cpp` | `frameTimeSource` is also reported |
| Injection removed | `runtime/engine.hpp`: `setGpuFrameTime` | Now a documented no-op. The value was unverified, and nothing else may write `gpuFrameMs` |

### Probe order (GL)

Each step can fail. Failure leaves timing off, records the specific reason, and never blocks startup:

1. `GetString(GL_EXTENSIONS)` contains the exact token `GL_EXT_disjoint_timer_query`
   (`hasExtensionToken` rejects substrings such as `..._webgl2`).
2. Every optional entry point resolved.
3. `GetQueryiv(TIME_ELAPSED_EXT, QUERY_COUNTER_BITS_EXT) > 0`. A zero means no usable timing.
4. Query objects can be created (`GenQueriesEXT`). Partial failure deletes what was created.

Reasons are reported verbatim in `gpuTimingReason`, for example `GL_EXT_disjoint_timer_query not advertised`.

### Ring, disjoint handling and validity

- A ring of `kGpuTimerSlots = 4` query objects (maximum 8). One `TIME_ELAPSED` query is active at a time.
- `begin()` and `end()` never wait. A frame with no free slot, or a frame begun while another is open, is
  counted in `framesUntimed` and is not waited for.
- `poll()` harvests a finished query only when `QUERY_RESULT_AVAILABLE` is true. Reading a result
  before that forces a GPU wait, so the timer never does it.
- A read result is provisional. It becomes `Valid` only when the **next** `GPU_DISJOINT` check is clean.
  This two-phase confirmation covers the whole window from `begin` to confirmation.
- `GPU_DISJOINT` is read-and-clear. A disjoint seen while queries are in flight invalidates every
  in-flight sample without reading it. A disjoint seen while nothing is in flight is consumed at
  the next `begin()` so it is not attributed to a new query.
- Durations of 0 ns, or above `kMaxPlausibleGpuNanoseconds` (10 s), are `Invalid`.
- The newest frame wins, even if completions arrive out of order.

Telemetry states (`GpuSampleState`), derived each frame from the newest sample:

| State | Meaning | Controller |
| --- | --- | --- |
| `unsupported` | No timer (null backend, or the probe failed) | CPU fallback |
| `missing` | Supported, but no sample has completed | CPU fallback |
| `valid` | Completed, confirmed clean, age ≤ 8 frames | **GPU input** |
| `disjoint` | A disjoint event invalidated the sample | CPU fallback |
| `invalid` | Zero or implausible duration | CPU fallback |
| `stale` | Valid, but older than 8 frames | CPU fallback |

### Decisions (routine; recorded for review)

- **Controller input.** A valid GPU sample replaces `max(cpu, gpu, present)`. Reasoning: resolution
  scale only relieves GPU work, so a CPU-bound frame should not lower it. Consequence: a CPU spike
  with valid GPU timing does not change scale. This is deliberate, and it is visible in `frameTimeSource`.
- **`presentMs` is telemetry only.** It is the display interval, not a cost.
- **`setGpuFrameTime` is a no-op.** Injection let an unverified number reach the controller. The
  method stays so existing callers still compile.
- **Timed region.** `frameGraph_->execute()` is bracketed. `GlCmdList` issues GL calls as it records,
  so this covers scene, shadow and post passes. Excluded: target creation, the swap and presentation.
  Per-pass timing is an extension point only, not implemented.
- **Frame index.** The renderer's own `gpuFrameIndex_`, advanced on every `render()`. It is independent
  of `bartFrameIndex_`, which only advances while BART is enabled.

### Evidence by category

| Category | Status | Evidence |
| --- | --- | --- |
| Implemented | Yes | Files and symbols in the table above |
| Compiled | Yes | `build-host-tests.sh` (g++ 12.2) and `verify-native.sh` (CMake 4.5.1): no new warnings |
| Host-tested | Yes | **244 cases, 0 failures** on the plain build, and the same on ASan+UBSan and TSan (209 before; +25 in the initial packet, +10 from the lifecycle audit). See the lists below |
| Lifecycle regression | Yes | The audit test fails on a mutant with the single-init guard removed (4 assertions: second ring created, nothing deleted). Restored byte-identical. Before the fix, ASan+UBSan crashed on the same test |
| Mutation-checked | Yes | (1) Removing the disjoint confirmation fails `gpu_timer_disjoint_after_a_read_invalidates_the_provisional_result` at both assertions. (2) Ignoring the validity state in the controller fails `bart_controller_falls_back_to_cpu_for_every_unusable_gpu_state` at each fallback assertion. Both reverted and re-verified |
| Shader-validated | Not applicable | No shader changed in this packet |
| CI-tested | Yes, on `22be6dd` and `8e3dc1c` | On `8e3dc1c` (lifecycle audit): `android-build` success (Gradle APK, JVM tests, APK content check, native tests; prerelease `debug-8e3dc1c` with `app-debug.apk`); `sanitizers` success (owner policy, ASan+UBSan, TSan). PR #8 checks all SUCCESS |
| Android build-validated | Yes, by CI on `8e3dc1c` | The APK was built by GitHub Actions. It was not built locally: the sandbox has no Android SDK, and the SDK host is not reachable from it. `verify-native.sh` runs the Android source type-check through a host API shim |
| Device-tested | **No** | No Mali-G68 or other device has run this path |
| Visually validated | **No** | Not applicable to timing |
| Performance-measured | **No** | No GPU time has been measured. The overhead is a count of GL calls, not a time (below) |

New host tests (25), by file:

- `test_rhi.cpp`: timer core (16): unsupported without a backend; partial creation failure; valid only
  after confirmation; no read before availability; zero and implausible durations; disjoint while pending;
  disjoint after a read; ring exhaustion without blocking; nested begin; newest-frame-wins; disjoint before
  the first frame; shutdown with an open frame; `markUnsupported` reason; exact extension token match;
  GL probe over four precondition failures and success; optional table never changes the required result.
- `test_bart.cpp`: controller (4): valid GPU sample is the input; every unusable state falls back to CPU;
  the vsync interval is never a cost; telemetry defaults and state names.
- `test_renderer.cpp`: real frame path (5): bracket order and a valid sample through BART; unsupported
  issues no timer calls and reports why; disjoint marks the frame and recovers; staleness, with a bounded
  ring when results stop; null backend reports no timer.

Note on the list: the packet names 15 required cases, but the enumeration itself was not preserved in the
session record. The 25 tests above cover the validity states and lifecycle cases that the packet names. Treat
the list as the suite's own coverage map, not a verified transcription of the original 15.

### Overhead (GL calls, not time)

Per frame with timing on: one `BeginQueryEXT`/`EndQueryEXT` pair, one `GetIntegerv(GPU_DISJOINT_EXT)` per
poll while any query is in flight, and one `GetQueryObjectivEXT` per in-flight query. A result read adds a
`GetQueryObjectui64vEXT`. With timing off, the frame makes no timer calls. The cost in microseconds is
unmeasured.

### Limitations

- The EXT path has not run on any real driver. Mali and Adreno behaviour is unverified.
- The sample lags about two frames. It excludes the swap and presentation.
- A valid sample ignores CPU time, so a CPU hitch does not change scale. This is intended, but it has not
  been checked against a real CPU-bound scene.
- Staleness (8 frames) and the EMA constants are reasoned defaults. They are not tuned.
- Per-pass GPU timing, and any use of GPU time by the P2-BART-2.3 governor, are out of scope.

### Lifecycle audit: repeated init and teardown

Question. Can `GlDevice::initGpuTiming()` replace `timerBackend_` while `GpuFrameTimer` still points at
the previous backend, so that a later shutdown uses a dangling pointer?

Finding: **confirmed. Reachable through the public API, not from production code.**
`GlDevice::initialize()` had no single-init guard. A second call ran `initGpuTiming()`, which destroyed
the old backend (`unique_ptr` move-assignment) before `GpuFrameTimer::initialize()` called `shutdown()`
on it. The renderer never re-initializes a device it owns: each surface creation builds a new
`GlDevice`, so the defect was latent.

Reproduction, before the fix. The ASan+UBSan build, running only
`gl_device_repeated_initialize_is_rejected_and_keeps_the_timer_intact` against the unfixed code, stopped
with `SEGV` in `burhan::rhi::GpuFrameTimer::shutdown()`, reached through
`GlDevice::initialize` -> `initGpuTiming` -> `GpuFrameTimer::initialize`. The test was written before the fix.

Fix (minimal; no change to the architecture):

- `GlDevice::initialize()` returns an error on a second call, before any GL call. The single-init
  contract is enforced, not only documented.
- `initGpuTiming()` shuts the timer down and resets the backend first, so every probe starts from
  "no timer, no backend".
- `releaseAll()` releases the timer backend after the timer has shut down.
- `Renderer::initialize()` (both overloads) calls `shutdown()` first. Before, a repeated call replaced
  `ownedDevice_` while renderer resources still referred to the old device.
- `Engine::initializeGraphics()` calls `shutdownGraphics()` first, so a surface created twice does not
  leave asset GPU resources on the old device.
- Removed the unused `<string_view>` include from `gl_device.cpp`.

Partial initialization and teardown, reviewed and tested:

- A failure before the timer probe leaves the device retryable.
- A partial query creation is rolled back, and each created object is deleted exactly once.
- Destruction after a failed probe touches no timer object.
- Destruction with a pending or open query ends the open query, then deletes each ring object once.
- Replacing the backend of a live `GpuFrameTimer` ends and deletes the old backend's queries before the
  new backend is used.

Rest of the timer path, reviewed. No change was needed:

- Polling issues no GL call when nothing is in flight. A result is read only after
  `QUERY_RESULT_AVAILABLE`, and it is published only after the next poll's disjoint check is clean.
- `GetQueryObjectuivEXT` is deliberately absent from the table. The code reads only the 64-bit result
  (`GetQueryObjectui64vEXT`).
- `GPU_DISJOINT_EXT` is read with core `GetIntegerv` and the extension token. It is read only while a
  query is in flight.
- The render bracket has no early return between `begin` and `end` (checked). A future early return
  would leave a query open, and `begin` would then refuse every later frame. This is a hazard to keep
  in mind, not a current defect.
- A supported timer with no completed sample reports `missing`, not `unsupported` (tested).

Limits of this audit:

- Single-init is a contract on `GlDevice`, enforced by an error. The ordering in `initGpuTiming` is
  defence in depth. No public path reaches it with a live backend once the guard is in place.
- The renderer and engine re-initialization tests check timer-ring accounting and that frames still
  render. They do not observe the release of individual asset or shader GL objects.
- The GL mock is not a driver. Nothing here shows that a real Mali or Adreno driver deletes queries or
  reports disjoint events the way the mock models them.

New host tests (10, from the audit):

- `test_rhi.cpp` (8): repeated `initialize()` is rejected and the timer stays intact; destruction with a
  pending query deletes each ring object once; destruction with an open query ends it first; partial
  query creation is rolled back; destruction after a failed probe touches no timer object; a failed
  initialize can be retried; backend replacement ends and releases the previous backend first; shutdown
  with several pending queries releases each once.
- `test_renderer.cpp` (1): repeated `Renderer::initialize` tears down the previous device and its timer
  ring, and the new device renders.
- `test_native_bridge.cpp` (1): surface re-creation, including a second creation with no destroy in
  between, releases every timer ring, and rendering still works.

### Device procedure (required before any performance claim)

On Galaxy A17 5G (Mali-G68), with BART on:

1. Confirm `stats["bart"]["gpuTimingState"]`. Expect `valid` within a few frames if the driver advertises
   `GL_EXT_disjoint_timer_query`. If it reports `unsupported`, record the `gpuTimingReason` verbatim.
2. Record the distribution of `gpuFrameMs` against `cpuMilliseconds` and present interval, over at least 600
   frames of a fixed scene. Record `disjoint` and `invalid` counts.
3. Confirm `frameTimeSource` switches to `cpu` when timing is unsupported, and that `valid` samples drive `gpu`.
4. Measure the frame-time delta from timer overhead (timing on vs off) with the same scene.
5. Only then cite a GPU timing or governor-stability number.

## P2-BART-2.2: Native Android thermal intelligence (ledger `p2-bart-2-2-native-thermal`)

### What was built

| Item | Where |
| --- | --- |
| Android thermal adapter (`bart::ThermalProvider`), header-only | `app/src/main/cpp/platform/android_thermal.hpp` |
| Injectable NDK function table (`NativeApi`) and runtime symbol loader | same |
| Status mapping `mapStatus` (raw `AThermalStatus` to `ThermalState`) | same |
| `ThermalHeadroom` advisory channel, with `ThermalProvider::thermalHeadroom()` defaulting to invalid | `rendering/bart.hpp` |
| Governor: cooldown-gated cut, escalation exception, floors, clearing hold, gradual recovery, guards | `rendering/bart.hpp` (`AdaptiveSettings`, `AdaptiveState`), `rendering/bart_impl.hpp` |
| Engine owns and attaches the adapter, polls it once per frame, and reports thermal fields in `stats["bart"]` | `runtime/engine.hpp`, `runtime/engine.cpp` |
| Host tests (21 new) | `tests/test_bart.cpp` |

No Kotlin, JNI, CMake, renderer, workflow or `AGENTS.md` change. The adapter is header-only, so the
protected `CMakeLists.txt` stays untouched. No listener is registered, so no callback can run after
the engine is destroyed.

### Decisions (routine; recorded for review)

- Polling, not listeners. The NDK says the headroom listener cannot replace polling, and listener
  callbacks would need lifetime guards. Status is polled every 0.5 s, and headroom every 1.5 s, which
  respects the NDK's "about once per second" limit.
- Symbol presence is the API gate. `dlsym` returns null on OS levels that lack a symbol, so no
  `android_get_device_api_level` call is needed.
- SEVERE maps to Critical, because the NDK describes SEVERE as "UX largely impacted". This is the
  least certain mapping and needs device data.
- Headroom is advisory. A forecast at or above 1.0 blocks recovery and never cuts. The adapter
  reads only the forecast, because the NDK limits how often headroom can be polled, and that limit
  cannot be spent on two calls.
- Governor floors: Throttling 0.70, Critical `minScale` (0.50), clearing hold 90 frames. These are
  reasoned defaults, not tuned values.
- A cut that is already below the floor is held, not raised. Otherwise a Throttling state after a
  Critical episode would lift the scale.

### Governor behaviour

| Condition | Result |
| --- | --- |
| Critical or Throttling, first pressure or escalation | Cut at once, to at most `max(floor, scale - max(penalty, step))` |
| Throttling or Critical, cooldown running | Hold |
| Throttling or Critical | Frame-budget decreases suspended |
| Warm, or forecast at or above 1.0 | Guard: recovery blocked, no cut |
| No guard for fewer than 90 frames | Recovery held |
| No guard for 90 frames, cooldown elapsed | One `scaleStep` up |
| Thermal cut without a valid GPU sample | Applied, with reason `cpu-bound: relief limited` |

### Telemetry model

- `thermal`: the `ThermalState` the controller actually reads from its provider. It replaces the
  earlier per-frame field, which always showed `Unknown`.
- `thermalSource`: `android-ndk` when the status path resolved, otherwise `unsupported`.
- `thermalStatusRaw`: the raw `AThermalStatus`, or null until a successful poll. It is never
  reported as 0 (NONE) by default.
- `thermalStatusErrors`: polls that returned ERROR (-1).
- `thermalHeadroom`: a dimensionless value, or null when invalid. Never a temperature.
- `thermalHeadroomForecastSeconds`: the horizon requested (10).

### Outputs consumed and not consumed

| Output | Consumed by the renderer? |
| --- | --- |
| `renderScale` | Yes (scene target scale) |
| `reducedSsao` (SSAO tier) | Yes |
| `lodBias` | Yes |
| `reducedPost`, `reducedShadows` | **No.** Computed by the controller, read by no renderer path. Not a thermal control |
| `shadowResolutionScale`, `textureMipBias` | **No.** Same. Not a thermal control |

### Evidence by category

| Category | Status | Evidence |
| --- | --- | --- |
| Implemented | Yes | Files and symbols in the table above |
| Compiled | Yes | `build-host-tests.sh` (g++ 12.2) with no new warnings. `verify-native.sh` (CMake 4.5.1) with `BURHAN_ANDROID_COMPILE_CHECK=ON`, which type-checks the `__ANDROID__` branch of the adapter through `jni_bridge.cpp`. The one warning in `renderer.cpp:1484` predates this change |
| Host-tested | Yes | **265 cases, 0 failures** on the plain, ASan+UBSan and TSan builds (244 before; +21 here). See the list below |
| Lifecycle | Yes | The destructor releases the manager once, and never releases one that was never acquired. No listener exists, so no callback can run after destruction |
| Mutation-checked | Yes | Reverting the cooldown gate and the clearing hold makes 12 governor assertions fail. The file was restored byte-for-byte and verified with `cmp` |
| Shader-validated | Not applicable | No shader changed |
| CI-tested | Yes, on `3144845` | `sanitizers` success (ASan+UBSan, TSan, owner policy). `android-build` success: native tests, APK build and JVM tests, APK content check, upload, and prerelease `debug-3144845` with `app-debug.apk`. PR #8 checks all SUCCESS |
| Android build-validated | Yes, by CI on `3144845` | APK built by GitHub Actions, not locally: the sandbox has no Android SDK. The `__ANDROID__` branch is type-checked through `verify-native.sh` |
| Device-tested | **No** | No Android device has run the NDK thermal path |
| Visually validated | **No** | Not applicable |
| Performance-measured | **No** | No frame time or thermal reading has been captured |

New host tests (21), in `test_bart.cpp`:

- Governor (9): cooldown gating after the first escalation; floor for Throttling and lower floor for
  Critical; escalation inside cooldown; a cut never raises a scale below its floor; recovery held for
  the clearing window, then gradual; Warm guard blocks recovery and never cuts; headroom forecast
  guards and is never a cut, and invalid headroom is not severe; reason names limited relief without
  a GPU sample; no source leaves the governor unchanged.
- Adapter (12): status mapping; unsupported OS makes no native call; missing headroom symbol keeps
  status; ERROR status counted and recovers; NaN and infinite headroom are "no forecast"; negative
  headroom is clamped, with the forecast horizon reported; poll rate limits; acquire failure retries
  on a backoff; destructor releases once; destructor does not release an unacquired manager;
  end-to-end adapter to governor; host loader yields an empty table.

The fakes replace the NDK. They test the adapter's logic and its schedule. They do not test the NDK.

### Limitations

- No device has run the NDK path. Mapping, headroom meaning and the poll rates are unverified on hardware.
- API 26 to 29 get no thermal signal. Headroom is available only from API 31.
- Thermal status is throttling state. It must not be shown or logged as a temperature.
- Headroom is advisory and cannot cut. Whether it is useful at all is an open question.
- The governor's floors and clearing hold are not tuned.

### Device procedure (required before any thermal claim)

On a Galaxy A17 5G (minimum reference), and on at least one API 31+ device: run a sustained scene with
BART on for about 15 minutes, and record `stats["bart"]` over time. Check that:

1. Status transitions match the mapping table in `docs/BART.md` §3a.
2. `thermalHeadroom` is a finite value, and not NaN, on API 31+.
3. The status poll cadence matches the 0.5 s schedule.
4. Cuts stop at 0.70 for Throttling, and at 0.50 for Critical.
5. Recovery is gradual and is held for 90 clear frames.
6. Teardown is clean when the surface is destroyed.

Until this is done, every thermal claim in this record stays at "host-tested".

## Limitations and device-test requirements

- No device has been used. Frame time, GPU time, thermal, visual quality, and memory or bandwidth
  behaviour are all unmeasured.
- Required on Galaxy A17 5G (Mali-G68): BART on/off frame-time A/B; GPU timing (P2-BART-2.1 procedure above);
  HDR highlight capture before and after P2-BART-2.4; thermal behaviour over a sustained run.
