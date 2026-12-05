# Integration log

Append-only record of what was integrated into `arena/79a9944e-burhan-engine`, when, and what was
actually run to verify it. Written by `python3 scripts/agent-task.py done <id> --verified "…"`; the
entries below the line predate the ledger and were backfilled from the commit history so the record
starts from the truth rather than from an empty file.

Rules for entries:

- **What was run, on which machine, with what result.** "Tests pass" is not an entry.
- If something was verified only on the host (no device), say so.
- If a packet was discarded or redone, say why. Silent rewrites are what this log exists to prevent.

## Backfilled — M3 P0-a (runtime foundation)

- `2026-11-30` **core runtime + integration + docs** (`196ecef`, `ff73192`, `cc5707b`, `c4a408c`,
  `a40fbc9`) — host x86-64, 2 hardware threads: 114/114 cases after a clean rebuild with
  `-Wall -Wextra -Wpedantic`; ThreadSanitizer clean (0 warnings); ASan+UBSan clean (0 reports);
  3 stable runs. CI run `46463716465` succeeded (arm64 build + APK 13,517,233 B). Not verified on a
  device: no phone, NDK or GPU in this session.
  Discarded along the way: the first `JobSystem::parallelFor` completion protocol (TSan found a
  use-after-scope; rewritten, ADR 0005 §"The interesting failure").

## Log
- `2026-12-01 10:02Z` **meta-coordinator-ledger** (qa) — acceptance run on host x86-64: py_compile ok, ledger validate ok (6 packets), plan lists 4 proposed + 1 blocked and starts nothing, doc grep ok; ownership gate tested against 3 fixtures (proposed packet refuses start, overlapping leases refuse, narrow lease fails check)
- `2026-12-01 10:22Z` **p0b-rhi-resources** (rendering) — host x86-64 clean rebuild: 121/121 cases (114+7 RHI) with -Wall -Wextra -Wpedantic; TSan 0 warnings 121/121; ASan+UBSan 0 reports 121/121; CI run 46624981248 green on 72edaa1 (arm64 + APK). Protected paths touched under owner approval from the P0-P8 directive: CMakeLists (3 sources + test), docs/adr/0002 status.
- `2026-12-01 10:46Z` **rendering-shadow-caster-cull** (graphics) — host x86-64: 123/123 cases twice (121 + 2 shadow-culling tests); measured 12% casters skipped at 1k items and 23% at 4k via /tmp/bench_shadow (mock GL, submission only); frustumCulling=false restores prior behaviour (test-pinned). Device-unverified: no phone/GPU in session

## 2026-12-01 — P0.2b: command lists (commit `a2ed03a`)

- `rhi::CmdList` + `PipelineState`, `GlCmdList` (issues the calls), `NullCmdList` (counts them).
- The shadow pass states its pipeline through the command list; `gl::` state calls left that function.
- **Parity proof**: the 40-event frame sequence test was captured *before* the migration and passed
  *unchanged* after it. Two real bugs surfaced during the wiring (wrong namespace for `GlApi`, missing
  depth-compare constants) — exactly what an unchanged expectation is for.
- No state deduplication, by design and by comment: it changes the emitted sequence and needs the
  render graph plus a measurement.
- Verification: host 127/127 clean rebuild; TSan 127/127 0 warnings; ASan+UBSan 127/127 0 reports with
  `detect_leaks=1`; CI APK `46658731143`, sanitizers `46658731223`, both success on `a2ed03a`.
- Ledger: `p0b-rhi-commands` done; `p0b-rhi-migration` now the only ready packet. P1 untouched.

## 2026-12-01 — P0.2c: resource migration

- RHI: sampler/compare state on `TextureDesc`, depth `FramebufferHandle` with completeness check,
  `VertexArrayHandle` with declarative attributes, `CmdList::bindFramebuffer/bindTexture/drawIndexed`.
- `GpuTexture`, `GpuMesh`, `ShadowMap` migrated; `destroy()` is argument-free (the handle knows its owner).
- Gate landed: `scripts/check-gl-isolation.py`, wired into the sanitizer workflow. Shader programs are a
  pinned, documented exception until P1.1.
- Bugs found by the migration: null backend accepted a colour texture as a depth attachment; two tests
  gave the asset database a device that did not outlive the engine.
- Verification: 130/130 host, TSan 130/130 (0 warnings), ASan+UBSan 130/130 with `detect_leaks=1`,
  40-event parity test unchanged, gate green.
- CI on `0050a79`: `46671213248` (android-build, arm64 + APK) and `46671213392` (sanitizers, including the
  new isolation gate) — both success.

## 2026-12-01 — P0.6 capability tiers

- `rendering/capability_tier.{hpp,cpp}`: capabilities -> render settings, clamp-down only, every change logged.
- Wired into `Renderer::initialize`; a capable device is provably untouched (test-pinned).
- Verification: 134/134 host, TSan 134/134, ASan+UBSan 134/134 with leak detection, isolation gate green; CI `46863570587` (APK) and `46863570520` (sanitizers) success on `1027947`.

## 2026-12-01 — P0.5 allocation counters

- `memoryStats()` / `resetMemoryPeaks()` in `core/memory.*`; atomics updated by the allocator, CAS peak.
- 3 tests; the aggregate test asserts monotonic totals because absolute live bytes raced with worker threads.
- Verification: 137/137 host, TSan 137/137 (0 warnings), ASan+UBSan 137/137 with leak detection.

## 2026-12-01 — P0.2d shader programs and pipeline objects

- RHI: `ShaderProgramDesc` + `ShaderHandle`, tagged `UniformValue`, `PipelineDesc`/`PipelineHandle`,
  `CmdList::bindPipeline`; GL backend compiles/links with per-program location cache and applies state
  before `UseProgram`; null backend validates instead of compiling.
- `Shader` is now a handle over the device; renderer call sites changed mechanically.
- Gate: `shader.*` removed from `PINNED`; verified green with them absent.
- Verification: 140/140 host, TSan 140/140 (0 warnings), ASan+UBSan 140/140 with leak detection.
- `2026-12-02 16:06Z` **p0-headless-renderer-tests** (qa) — host x86-64 (2 hardware threads), clean rebuild via scripts/build-host-tests.sh: 147/147 cases, 0 failures, -Wall -Wextra -Wpedantic. TSan 147/147 0 warnings; ASan+UBSan 147/147 0 reports with detect_leaks=1 (build logs in /tmp/tsan.log, /tmp/asan.log, both EXIT=0). check-gl-isolation.py green and proven to fail on a planted reference. 40-event GL call-sequence test passes unchanged, so the GL backend is call-for-call identical. 4 headless renderer tests run whole frames over rhi::NullDevice with no GL context. AGENTS.md touched only for the factual suite count (123 -> 147); verify-agent-policy.py passes. Device-unverified: no phone/GPU in this session; the shadow-sampler unit fix changes on-device rendering and needs a device check.
- `2026-12-02 16:29Z` **p1-render-graph** (rendering) — Host x86-64 clean rebuild 152/152; TSan 152/152 (1 benign JobSystem lock race in pre-existing jobs.cpp under forced 16-thread oversubscription, reported not modified); ASan+UBSan detect_leaks=1 152/152; GL isolation gate green; ARM64 cross-compile/link via temp-corrected source list, ELF AArch64, 10/10 JNI exports. No device test.
- `2026-12-02 16:46Z` **p1-hdr-pipeline** (rendering) — Host x86-64 clean rebuild 156/156; TSan 156/156 rerun after known timing flake (no TSan warning); ASan+UBSan+LSan 156/156; GL isolation gate green; RHI color/depth framebuffer tests and HDR/LDR renderer tests pass. No device test.
- `2026-12-02 16:57Z` **p1-post-chain** (rendering) — Host x86-64 clean rebuild 158/158; TSan 158/158 rerun after known timing flake (no TSan warning); ASan+UBSan+LSan 158/158; bloom toggle draw-count test; GL isolation gate green. No device test.
- `2026-12-02 17:10Z` **p1-cascaded-shadows** (rendering) — Host x86-64 clean rebuild 161/161; TSan 161/161; ASan+UBSan+LSan 161/161; two-cascade and single-cascade renderer tests; GL isolation gate green. No device test.
- `2026-12-03 10:00Z` **p1-spot-lights** (rendering) — Host x86-64 clean rebuild 164/164; PBR shader cone + staging tests; GL isolation gate green; TSan/ASan final combined run. No device test.
- `2026-12-03 10:25Z` **p1-uniform-blocks** (rendering) — Host x86-64, clean builds via scripts/build-host-tests.sh. Normal: 168/168, 0 failures. TSan: first run 167/168 with the known pre-existing jobs_parallel_for_beats_serial_on_multiple_cores timing benchmark failing and zero TSan warnings; rerun 168/168, 0 failures, 0 warnings. ASan+UBSan with detect_leaks=1: 168/168, 0 reports. GL isolation gate green. RHI UBO tests plus renderer block-upload tests. No device test.
- `2026-12-03 17:30Z` **p1-bart** (rendering) — Host x86-64, clean builds via `scripts/build-host-tests.sh`. Normal: 188/188, 0 failures. TSan: 188/188, 0 warnings. ASan+UBSan with `detect_leaks=1`: 188/188, 0 reports. `check-gl-isolation.py` green. P1.9 is now BART: adaptive frame-time/thermal controller with capability tiers, real perceptual vertex-clustering LOD generation and role-aware sRGB/linear/mipmapped asset uploads, conventional spatial reconstruction plus experimental depth-reprojected temporal reconstruction with honest non-AI fallbacks, scaled HDR scene targets, and MSAA resolve before a native-resolution reconstruction pass. Engine JSON exposes BART decisions and asset counters; thermal and GPU timing are injected, never fabricated. 14 BART-focused tests plus MSAA regression tests. Deterministic CPU benchmark: original 99 dB; spatial 0.75/0.50/0.35 = 21.960/22.014/19.581 dB with modelled GPU work 0.5625/0.2500/0.1236 (explicitly not GPU timings). Real uvSphere 6144 triangles -> LOD1/2/3/4 = 2970/1056/482/350. The former p1-msaa-srgb packet was completed as the rendering-foundation subphase and remains separately evidenced. No physical-device test, no measured GPU time, bandwidth, thermals or visual sign-off.
- `2026-12-04 10:45Z` **p1-cascaded-shadows** (rendering, increment) — Host x86-64, clean builds via `scripts/build-host-tests.sh`. Normal: 193/193, 0 failures. TSan: 193/193, 0 warnings. ASan+UBSan with detect_leaks=1: 193/193, 0 reports. `check-gl-isolation.py` green; `verify-agent-policy.py` green; `agent-task.py validate` green (24 packets, 18 done). Four cascades (3–4 cascades use a 75% log / 25% uniform split; the 2-cascade practical linear split is preserved), light-view texel snapping at shadow-map resolution, capability-tier cascade clamp via the sampler budget (6 units → 2 cascades / 0 point lights, 16 units → 4 cascades / 8 point lights) and point-light budget net of active shadow samplers. `stats.shadowCascades` reported. Still no device test: acne/peter-panning and shimmer are unverified on hardware; texel snapping quantises the view translation only.
- `2026-12-02 20:15Z` **p1-ssao** (rendering) — Host x86-64, clean builds via `scripts/build-host-tests.sh`. Normal: 205/205, 0 failures (193 baseline + 12 new). TSan: 205/205, 0 warnings. ASan+UBSan with detect_leaks=1: 205/205, 0 reports. `check-gl-isolation.py` green, `verify-agent-policy.py` green, `verify-skills.py` 36/36. Landed on `arena/13766739-burhan-engine` (PR #4's head branch) as `c908718` — the session branch note directs all work there, so no separate p1-ssao branch or PR #5 exists; CI on `c908718`: android-build success (native tests green, APK built and verified, immutable `debug-c908718` release published) + sanitizers success (owner policy, ThreadSanitizer, AddressSanitizer+UBSan). `debug-pr-4-latest` still points at `bb7816d` because PR rolling tags update only on PR opened/reopened events. Raw CI logs could not be downloaded from this sandbox (results-receiver host EOF-blocked, same class of block as Azure APK downloads); step-level results and the published release were verified via the GitHub API instead. P1.10 (directive; screen-space AO) landed: depth-only `ssao.prepass` over the scene depth texture (same visible/LOD set as opaque, no colour attachment), `ssao.frag` view-space AO from resolved depth (derivative normals, deterministic cosine hemisphere kernel, hash rotation, range-weighted compare) at half resolution, `ssao_blur.frag` full-res bilateral upsample, ambient-only multiply in `pbr.frag` on sampler unit 8. Quality tiers Low/Medium/High (8/16/32 taps) with capability auto (9–11 units → Low, 12–15 → Medium, 16+ → High, unreported → High); BART `reducedSsao` drops one tier under critical thermal / scale<0.65; devices without depth textures or nine sampler units get SSAO disabled with a clamp note and the AO unit is netted from the point-light budget. Toggle via `RenderSettings::ssaoEnabled` (default on); `stats["ssao"]` reports applied/quality/requested/reducedByBart. The stable GL call sequence was deliberately extended with the three AO passes (commented) and the graph is test-asserted at 10 passes with SSAO on and 7 when off. 12 new tests: 8 unit (kernel determinism/hemisphere/spacing/quadrants, tier→tap mapping, BART reduction, capability disable/budget rules, tuning-float clamps, shader-source honesty) + 4 renderer integration (default on + order, toggle unwind, explicit quality + BART critical reduction, no-depth-textures fallback). NO device test, NO measured GPU cost, NO visual sign-off; the cost model and A17 5G checklist live in docs/SSAO.md. Naming note recorded there: the roadmap's own P1.10 slot (IBL) remains unstarted and P3.1 moved to ◐; nothing renumbered.
- `2026-12-04 15:05Z` **p2-bart-2-4-hdr-spatial** (rendering) — host: build-host-tests.sh --run 209/209 (baseline 205 at 03eca48), g++ 12.2 on sandbox; verify-native.sh (cmake 4.5.1 via venv) configure+build+209/209, exit 0, shader step skipped (no glslangValidator); proxy shader check 16/16 OK incl. negative control (@webgpu/glslang 0.0.15, mechanical ES3.10 adapter, NOT a GLES driver compile); check-gl-isolation ok; verify-agent-policy ok; ledger ok. NOT run: device, visual, performance, CI workflow (pending PR).
- `2026-12-04 15:44Z` **p2-bart-2-1-gpu-timing** (rendering) — host 234/234 (0 failures); verify-native exit 0; check exit 0; isolation, policy, ledger gates ok; mutation checks caught by tests; no device evidence
- `2026-12-05 13:14Z` **core-event-error-reflection** (engine) — host x86-64 (gcc, -Wall -Wextra -Wpedantic): agent-task.py check --run green — build-host-tests 312/312 cases 0 failures (265 before), verify-native.sh configure+build+tests 312/312 (Android compile check on; no NDK, no device), ASan+UBSan 312/312 0 reports with detect_leaks=1, TSan 312/312 0 warnings, GL isolation + agent policy + ledger validate green. Device/arm64/Gradle APK not verified: no SDK/NDK/GPU in session.
- `2026-12-05 13:15Z` **core-event-error-reflection** (engine) — PR #11 opened (not merged; protected paths under owner approval from the Task 4 brief). CI on `c2c9bcc`: `android-build` success (arm64 + APK job) and `sanitizers` success — AddressSanitizer + UBSan, ThreadSanitizer, owner-policy job all pass. Host evidence as in the entry above (312/312 normal, ASan/UBSan, TSan, verify-native). Still NOT device-tested and no arm64 emulator run: the CI build proves compilation/packaging, not runtime behaviour on a phone.
