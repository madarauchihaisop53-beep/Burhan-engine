# ADR 0005 — Core runtime foundation: frame arenas, a job pool, and frame zones

- **Status:** accepted and implemented (P0-a, 2026-11-30)
- **Context:** [M3 roadmap](../M3_ROADMAP.md) P0, [M3 assessment](../M3_ASSESSMENT.md) §4.2 (CPU
  cost), [ADR 0002](0002-render-hardware-interface.md) (RHI, deliberately *not* part of this step)
- **Supersedes:** nothing. **Refines:** the P0 scope, which the owner narrowed to these three
  systems before the RHI is discussed again.

## Decision

The first M3 code lands three small, complete runtime systems under `core/` — no RHI, no render-graph,
no scene changes:

1. **`core/memory` — `Arena`**: a frame-scoped bump allocator with power-of-two alignment,
   high-water tracking, overflow accounting, and `reset()` that retains storage.
2. **`core/jobs` — `JobSystem`**: a fixed worker pool with a deterministic `parallelFor(count, grain,
   fn)`, inline execution for nested dispatches, and cumulative dispatch/chunk statistics.
3. **`core/profile` — `Profiler`**: per-thread-free zone recording keyed by static string pointer,
   merged at `endFrame()` and published as a sorted `Sample` list plus frame milliseconds.

The renderer consumes (2) for frustum culling and (3) for its pass timings; the engine reports both
through the existing `status` command. Nothing else in the engine changes behaviour.

## Why these three, in this order

- Measured on the host (assessment §4.2 and this slice's benchmarks): a 4000-draw frame spends
  ~2.1 ms of CPU, of which draw-list collection is ~1.0 ms, the opaque pass ~1.1 ms, the shadow pass
  ~0.15 ms and culling ~0.12 ms. The *profiler* is what makes that breakdown visible at all, and it
  immediately showed that culling is 5% of the frame while traversal is half. Instrument first, then
  optimise the thing the numbers point at.
- A pool is the cheapest way to find out how much of the per-frame work actually parallelises on the
  target device, and it is required by every later phase (culling jobs in P2, async import in P4,
  animation in P5).
- The arena is a precondition for "no per-frame allocations": the draw list and per-frame transient
  data need somewhere to live that is not the heap.

## Contract details that later code may rely on

| Concern | `Arena` | `JobSystem` | `Profiler` |
| --- | --- | --- | --- |
| Thread safety | **not** thread-safe (single-owner per frame) | fully thread-safe | thread-safe; one storage per thread |
| Lifetime | value type; `reset()` reuses storage | owns joined threads; pool may be created/destroyed freely | process-wide singleton; leaked by design |
| Failure mode | `allocate()` returns `nullptr` **and** counts an overflow; bad alignment likewise | thread-creation failure degrades to fewer workers and logs; work still completes | disabled ⇒ no recording; `samples()` is empty |
| Determinism | n/a | ranges are fixed by `(count, grain)`; results are identical run to run if callers only write inside their range | merged by name pointer; order is by descending time |
| Cost | ~1 pointer bump per allocation | one mutex round-trip per dispatch (not per chunk); chunks claim with one atomic | two clock reads per zone; one mutex per thread transition |

Deliberate non-goals for this slice, to keep it a single reviewable step:

- no work stealing, no dependency graph, no fibers/coroutines (P2/P5 will need dependencies; the
  `Dispatch` protocol is small enough to grow into one);
- no tagged budgets / allocation counters (needs the RHI and asset pipeline to have something to
  tag);
- no Tracy bridge (a few hundred lines of build glue that only pays off with a desktop transport);
- no reflection/serialization helpers (P3, driven by the inspector).

## The interesting failure

The first implementation let `parallelFor` return as soon as the chunk counter reached zero. A worker
that had not yet claimed a chunk could still read a `Dispatch` living on the caller's stack *after* the
caller returned — a use-after-scope that TSan reported as a race on `jobs.hpp` (`Dispatch::Dispatch`)
and that manifested as a `glm` "race" inside a recycled stack frame. It only appeared under load,
i.e. exactly the way it would appear in a shipped game.

Fix, now the documented protocol: every thread that enters a dispatch increments `participants` **while
holding the pool mutex**; the dispatcher clears `active_` and destroys the dispatch only after
`participants == 0` **and** `remaining == 0`, checked while holding the same mutex. Workers therefore
cannot join a dispatch that is about to disappear, and the pool-mutex ordering makes that a proof, not
a hope. `tests/test_core.cpp` keeps a nested-dispatch test, and the repository's sanitizer run
(TSan, ASan+UBSan) is expected to stay clean.

## Consequences

- Later phases get `parallelFor` instead of ad-hoc threads; adding a dependency-aware `parallelFor`
  variant is additive.
- Frames are no longer allowed to justify "it needs the allocator": new per-frame containers have to
  go through the arena or be pre-sized.
- `Engine::statsJson()` now carries `cpu.frameMs`, `cpu.zones[]` and `jobs.{workers,dispatches,chunks,
  inlineRuns}`; the editor profiler panel (P7) has its data source, and CI can assert budgets on
  zones without a GPU.
- `Arena` has one production user in this slice (per-frame point-light staging in `Engine`); the draw
  list and culling mask still use reused vectors, so "no per-frame allocations" is not yet claimed.
- The RHI (P0-b) remains **unapproved**. `Renderer` still calls `GlApi` directly; the pass structure
  and the zone names were chosen so they map onto render-graph passes later.
