# ADR 0003 — World storage, entity identity, and scene serialization

- **Status:** proposed (needs approval; nothing implemented yet)
- **Context:** M3 assessment, findings R4 and §3.1–3.2 (scene scaling, JSON load times)

## Problem

`Scene` stores entities in `std::unordered_map<EntityId, Entity>` where `Entity` holds
`std::optional<Component>` members, and both `allEntities()` and `worldMatrix()` allocate per call —
the first a vector (plus a `std::set` in a fallback path), the second a `std::vector` per entity to
walk the parent chain. `Engine::renderFrame` calls both for every entity, every frame.

Measured (host, x86-64):

| Symptom | Measurement |
| --- | --- |
| Scene build is super-linear | 1k: 0.41 ms · 5k: 3.11 ms · 20k: 62.33 ms |
| JSON scene load | 5k: 232 ms · 20k: **3.39 s** (5.89 MB) |
| Per-frame allocations | ~2 per entity per frame on the render path |

There is no transform cache, no archetype/SoA layout, no generation-stamped ids, no preflabs/prefabs,
no subscenes or streaming. This caps project size long before the GPU does.

## Decision

1. **Introduce a `World` layer behind the existing `Scene` façade.** `Scene` keeps its current
   public methods (`createEntity`, `find`, `setParent`, `worldMatrix`, `worldBounds`, materials,
   selection, revision) so `EditorSession`, undo commands, the serializer and 102 tests keep
   compiling. Internals delegate to `World`.
2. **Storage: flecs**, evaluated behind a spike with an explicit gate.
   - Gate: undo/editor integration friction acceptable; binary size delta < 1 MB; deterministic
     iteration order available (sorted queries or stable ids) for tests/serialisation; no perf
     regression on the 102 tests; round-trip of existing scenes byte-identical in content.
   - Fallback if the gate fails: **in-house sparse-set storage** with the same `World` interface
     (the façade makes this a swap, not a rewrite).
3. **Entity identity becomes a handle** `{index:40, generation:24}` exposed as the existing 64-bit
   `EntityId`. Destroyed ids are never reused within a session; the generation is serialised so a
   stale reference is detectable instead of silently aliasing a new entity.
4. **Cached transforms.** A per-frame jobbed pass walks dirty subtrees, writes world matrices into a
   dense array indexed by entity slot, and consumers (culling, submission, bounds) read the cache.
   `Scene::worldMatrix()` returns the cache when the frame is in sync and falls back to the chain
   walk otherwise (editor correctness first).
5. **Scene format v2: binary, chunked, versioned.**
   - Header: magic, version, engine version, string table, chunk table.
   - Chunks: entities (id, generation, parent, name ref, flags), transforms (dense arrays),
     components (typed arrays per component), materials, environment, editor state.
   - JSON v1 remains **readable forever** (import path) and JSON **export** remains for debugging,
     diffs and AI context.
   - Loads validate ranges, remap names through the string table, and recover dangling parents the
     same way the current loader does (tested).
6. **Prefabs** land in P3 on top of `World` (prefab asset + instantiate command with composite
   undo).

## Consequences

**Good**

- 100k+ entity worlds become feasible; per-frame allocation on the render path goes to zero.
- Scene load at 20k entities drops from ~3.4 s to a target ≤ 150 ms.
- Prefabs, subscenes and streaming become design options rather than rewrites.
- Generation-stamped ids fix a latent class of bug (stale ids after undo/restart).

**Cost / risks**

- A large third-party dependency (flecs, MIT) enters the core. Mitigation: façade + spike gate +
  licence audit.
- Undo currently operates on `Entity` snapshots via commands; it must keep working across the
  storage change. Mitigation: keep commands' public behaviour, add tests that delete/recreate
  entities and verify undo identity.
- Two storage implementations during migration (old map + new world) is the riskiest window; the
  plan is one phase (P2) with a parity test that runs both and compares serialised output.

## Alternatives considered

| Alternative | Why rejected (for now) |
| --- | --- |
| Keep `unordered_map` + `optional`, add a transform cache only | Fixes per-frame cost, not load time, query performance, prefabs, or archetype iteration for simulation |
| EnTT (header-only, MIT) | Good archetype storage but no prefab/relationship/systems layer; we would build the rest. Viable fallback. |
| Full custom ECS now | Highest control, highest cost; the engine's own tests and editor would carry the debugging burden during the riskiest phase |
| FlatBuffers / protobuf for scenes | Schema toolchain + generated code for a format only we read; hand-rolled chunks are smaller and faster to load |

## Migration plan

1. P2-a: `World` interface + adapter over the current map (no behaviour change), tests green.
2. P2-b: flecs spike behind a compile-time flag, parity test with the adapter, gate review.
3. P2-c: switch default, delete the adapter after a full phase of green CI.
4. P2-d: binary v2 writer/reader; keep JSON read path; round-trip and fuzz tests.
5. P3: prefabs and paged queries consume `World` directly.

## Acceptance

- 20k-entity scene loads in ≤ 150 ms (host) from v2; existing JSON scenes still load.
- Zero per-frame heap allocations at steady state for a static 5k scene.
- Undo/redo tests for create/delete/reparent still pass; stale-id behaviour covered by a new test.
- All 102 existing cases green before the old storage is deleted.
