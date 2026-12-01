# M3 progress — P0-a: runtime foundation (landed)

Living record of what M3 has actually shipped, with the numbers that were measured and the things
that are *not* done. The plan lives in [M3_ROADMAP.md](M3_ROADMAP.md); the reasoning behind this
slice is [ADR 0005](adr/0005-core-runtime-foundation.md).

Last updated: 2026-12-01. P0-a (runtime foundation) and P0.2a (RHI resource layer) are landed.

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

- **No RHI.** `Renderer` still calls `GlApi` directly; `rhi/` does not exist. P0-b requires its own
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
`72edaa1` (arm64 build + APK). Not in this slice: command lists, passes/pipelines, mip generation, and the renderer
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
