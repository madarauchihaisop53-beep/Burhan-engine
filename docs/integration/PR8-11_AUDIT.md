# PR #8–#11 integration audit

Status: **read-only audit, no code changed.** Written before any integration edit, as the
integration mission requires. Every fact below was read from git objects or `gh` output in this
session. Nothing here is a test result unless it is labelled as a CI run.

Snapshot taken 2026-12-04 (session clock). Remote heads at audit time:

| Ref | Head | Notes |
| --- | --- | --- |
| `main` | `3089ce6` | Merge of PR #7 |
| `arena/7d296173-burhan-engine` (PR #8) | `0e3c3da` | P2-BART-2.1 + P2-BART-2.2 + Core Task 1 |
| `arena/58330837-burhan-engine` (PR #9) | `ee7e169` | ModuleHost |
| `arena/a158c979-burhan-engine` (PR #10) | `43eb540` | Reflection + runtime config |
| `arena/1cd998f6-burhan-engine` (PR #11) | `ed1fcdd` | Events + errors + reflection |

## 1. Branch and workspace state

- The local checkout was at a stale `03eca48` with 37 status entries. I backed up the full tree
  (`/tmp/backup-integration-*`) and compared it with `origin/arena/7d296173-burhan-engine`. The
  working tree matched `0e3c3da` exactly; the only difference was the local ref. I moved the ref
  with `git reset --mixed` to `0e3c3da`. No file contents changed. Working tree is clean.
- The branch note says "branched from 03eca489 of arena/13766739". `03eca48` is the stale local
  commit that the checkout was sitting on. It is not the PR #8 base. The PR #8 base is `main`
  (`3089ce6`). The remote branch `0e3c3da` is the authoritative head. I did not verify the
  `arena/13766739` branch named in the note; it is not in this clone.
- `docs/integration/` is not ignored by git.

## 2. Branch relationships (the most important finding)

PR metadata and actual git ancestry disagree with the mission's assumed shape:

| PR | Declared base | Commits of its own | Contains `0e3c3da`? | Merge-base with `main` |
| --- | --- | --- | --- | --- |
| #8 | `main` | BART 2.1, 2.2, Task 1 | (is the head itself) | `3089ce6` |
| #9 | `arena/7d296173` | `ee7e169` (1 commit) | **no** (based on `08b67a4`) | `3089ce6` |
| #10 | `arena/7d296173` | `43eb540` (1 commit) | **no** (based on `08b67a4`) | `3089ce6` |
| #11 | `main` | 6 BART commits duplicated from #8 + 2 event/error commits | no | `3089ce6` |

Consequences:

1. **PR #9 and PR #10 were branched from `08b67a4`, before my Task 1 lifecycle commits
   (`106a167`, `0e3c3da`).** Their PR base is now `0e3c3da`, so GitHub shows their diff against
   Task 1 as well, but the commits themselves do not contain Task 1. Each one's `Engine` changes
   were written against the pre-Task-1 engine.
2. **PR #11 contains the entire P2-BART-2.1 and P2-BART-2.2 history** (`22be6dd`…`08b67a4`) as
   ancestors. It is a superset of #8 in BART terms, but it is not Task 1, and its `Engine` does not
   have the lifecycle state machine.
3. The BART files are **byte-identical** on all four heads (`bart.hpp`, `bart_impl.hpp`,
   `gpu_timing.hpp`, `android_thermal.hpp`, `test_bart.cpp`, `renderer.cpp`, `mock_gl.hpp`). BART
   is not a merge conflict. The only divergent shared files are `runtime/engine.{hpp,cpp}`.

## 3. CI status (from `gh pr checks`, read this session)

- #8 `build`: pass (run 47522863228).
- #9: AddressSanitizer+UBSan pass, Owner policy pass, ThreadSanitizer pass, build pass.
- #10: AddressSanitizer+UBSan pass, Owner policy pass, ThreadSanitizer pass, build pass.
- #11: `build` pass only (no sanitizer or owner-policy job on this head).

These are CI results for each PR head, reported by GitHub. They are not local results.

## 4. Duplicates and conflicting interfaces

### 4.1 Reflection: two `TypeRegistry` implementations with the same file names

| | PR #10 `core/reflect.{hpp,cpp}` | PR #11 `core/reflect.{hpp,cpp}` |
| --- | --- | --- |
| Namespace | `burhan::reflect` | `burhan` |
| Class | `reflect::TypeRegistry` (`instance()` singleton plus standalone) | `burhan::TypeRegistry` (`global()` plus instances) |
| Type identity | FNV-1a 64-bit `TypeId`, canonical names | `std::type_index` plus name |
| Error model | `Expected`/`Status` (existing) | `Result<T>`/`ErrorReporter` (PR #11 `error.hpp`) |
| Objects | RAII `ReflectedObject`, `ReflectedRef` | Type-erased getters/setters, no owning handle |
| Thread safety | `shared_mutex`, immutable `shared_ptr<const TypeInfo>` snapshots | One registry mutex |
| Serialization | JSON schema and instance (`toJson`, `fromJsonForType`) | `diagnostics()` text only |
| Registration | `registerModule(name, fn)` with conflict detection | `TypeBuilder` fluent builder |
| Lifetime of lookups | Snapshot (safe across mutation) | Raw pointer valid until unregister (documented caveat) |

Both `core/reflect.hpp` files have the same path. **Git cannot hold both.** A merge of #10 and
#11 would conflict on every line, and the two are not API-compatible. This is a hard blocker for
combining those two PRs as they stand. The canonical choice requires a decision (section 9).

### 4.2 Events and errors: only PR #11

`core/event.{hpp,cpp}` (typed bus, sync and queued dispatch, RAII `Subscription`, stats) and
`core/error.{hpp,cpp}` (`ErrorCode`, `ErrorCategory`, `Severity`, `Error`, `Result<T>`,
`ErrorReporter`, handlers) exist only in #11. Nothing else in the repo has them. `Result<T>` is a
second result type next to `main`'s `Expected<T>`/`Status`, which all existing code uses. #11 bridges
the two (`toStatus`, `toResult`, `toError`).

### 4.3 Config: only PR #10

`core/config.{hpp,cpp}`, `core/config_reflect.{hpp,cpp}`, `scene/scene_reflection.{hpp,cpp}`.
`scene_reflection` is written against PR #10's `reflect::` API, so it is bound to the #10 reflection
choice.

### 4.4 Module host: only PR #9

`module/module_{graph,host,registry}.hpp`. These are a dependency-aware, all-or-nothing
initializer, and they are the closest existing equivalent to the `InitGraph` I wrote in Task 1.

### 4.5 Lifecycle: only Task 1 (PR #8)

`runtime/engine_lifecycle.hpp` (`EngineLifecycle`, `AppLifecycle`, `InitGraph`, `OperationGate`)
and `editor_bridge/engine_handle_registry.hpp` (`HandleRegistry<T>`). These exist on `0e3c3da` only.

## 5. Shared-file collisions

| File | #8 (Task 1) | #9 | #10 | #11 | Severity |
| --- | --- | --- | --- | --- | --- |
| `runtime/engine.hpp` | modified | unchanged | +config/reflect members and accessors | +error/event/reflect members, `setErrorHandler` | **High** |
| `runtime/engine.cpp` | heavily modified (lifecycle) | unchanged | initialize + shutdown + statsJson | ctor, initialize, shutdown, pause, loadScene, statsJson | **High** |
| `CMakeLists.txt` (protected) | unchanged | +1 test | +6 sources | +6 sources | Medium (additive, but protected) |
| `tests/CMakeLists.txt` (protected) | unchanged | +1 test | +2 tests | +3 tests | Medium (additive, protected) |
| `core/reflect.{hpp,cpp}` | — | — | new | new (different API) | **Blocker** |
| `docs/ARCHITECTURE.md`, `docs/M3_ROADMAP.md`, `docs/agents/backlog.json` | modified | — | — | modified | Medium (text/ledger merge) |
| `docs/BART.md`, `docs/BART_P2_IMPLEMENTATION.md` | modified | — | — | modified (same BART content) | Low (identical text expected) |
| `tests/test_core.cpp`, `test_native_bridge.cpp` | modified | — | — | `test_native_bridge` +36 | Low |

`engine.{hpp,cpp}` is the real merge point. #10 and #11 both add the same kind of member and
accessor, in different places. It is additive but must be hand-resolved.

## 6. Initialization order and ownership

Current `0e3c3da` order (Task 1): `EngineLifecycle` gates `initialize`; `InitGraph` plans stages
by dependency; `OperationGate` drains work on shutdown; the JNI `HandleRegistry` owns leased IDs.

Order required by each PR:

- **#10** reflection registration (core → scene → config) happens **inside** `Engine::initialize`,
  before subsystems, then `loadOrKeepDefaults` for platform/project/user config, then
  `lockStartup`, then the job system is built from `jobs.workerCount`. This is ad hoc ordering, not
  a declared dependency graph. It also assumes config is read **before** `jobs_` exists, which means
  the job system cannot be configured by the module system.
- **#11** creates `errorReporter_`, `eventBus_`, `typeRegistry_` as **members** declared before
  `renderer_`/`jobs_`, and publishes `EngineInitializedEvent`/`EngineShutdownEvent` from `initialize`
  and `shutdown`. Its comment says the bus must be destroyed before subscribers. The ordering comment
  relies on member declaration order, which is correct C++ but fragile.
- **#9** declares modules with `dependencies` and resolves them to an order. It has no engine-state
  integration; the mission says the lifecycle drives it.

Problems this creates:

1. **Two competing ordering mechanisms.** `ModuleHost` (#9) resolves dependencies; `InitGraph` (Task 1)
   also resolves dependencies. #10 hard-codes reflection → config → jobs. These must be made one.
2. **Event publish during shutdown.** #11 publishes `EngineShutdownEvent` at the top of `shutdown()`,
   before `playing_` stop and before subsystems are torn down. A subscriber can therefore call into
   the engine during teardown. This needs an explicit rule.
3. **Config before jobs.** #10 reads `jobs.workerCount` to size the pool. That is a real ordering
   dependency that must be preserved.
4. **Destruction order.** #11's comment asserts `EventBus`/`TypeRegistry` must outlive subsystems
   that publish during teardown, and must be destroyed first. Those two statements contradict each
   other unless the publishers are torn down first. This is an open issue (Task 1 issue 3).

## 7. Thread safety, exception safety, shutdown

- **#9 ModuleHost**: a `serialize_` mutex serializes all public calls. Exceptions from `initialize`
  and `shutdown` are caught. Rollback is reverse order. A module whose rollback throws stays `Ready`
  for retry. Reviewed in the header only; I have not run its tests in this session.
- **#10**: `shared_mutex`; listeners are called outside the lock. `ScopedListener` RAII. Config
  `save` goes through `FileSystem`. Persistence failure behaviour (must not corrupt existing config)
  is claimed in the header and must be verified by its tests.
- **#11**: `EventBus` has a mutex and a queue. Unsubscribe-during-dispatch, re-entrant dispatch and
  queue ownership are all open audit points (mission section 5). Its `Subscription` is RAII.
  `Engine` owns the bus, so a `Subscription` held by a subsystem must not outlive `Engine`. The header
  says this; it is not enforced.
- **Task 1**: `EngineLifecycle` rejects invalid transitions; `OperationGate` drains on
  `closeAndDrain()`; `HandleRegistry` never reuses IDs.

No PR was reviewed for data races by running TSan against a merged tree. Only the PR heads were
run in CI.

## 8. Regressions and risks against current behaviour

- `test_editor_session.cpp` and `test_gltf.cpp` (reopen after shutdown, ~453–501) must stay green.
  Any design that forbids re-init after shutdown would break them. Whether Task 1 still passes these
  is already covered by the 293/0 host run on `106a167`; it must be re-run after any merge.
- Task 1 forbids a second `initialize` while running (returns an error). #10 and #11 each call
  `initialize` as before. Must be checked against the tests they added.
- `ScriptSystem` has no released-state query (`ready()` is `state_ != nullptr`). Still open (Task 1
  issue 9).
- `AGENTS.md` still says 152 cases. The current baseline is 293 on Task 1 (265 on P2-BART-2.2).

## 9. Decisions required before code edits (irreversible or protected)

These need owner approval under `docs/agents/protected-paths.txt` and the coordinator rules. I have
not applied any of them.

1. **Canonical reflection registry.** Proposal: **#10 (`burhan::reflect`)** is the better base:
   deterministic FNV-1a IDs, snapshot lookups safe across mutation, JSON schema and instance support,
   an RAII owning handle, module-aware registration, and it reuses the existing `Expected`/`Status`
   rather than adding a second result type. Its config and scene-reflection work already depends on
   it. #11's event bus wants reflection only for an advisory check, so it can take the #10 API.
   What #11 offers that #10 lacks, and which must be kept: its `TypeBuilder` ergonomics and
   `typesInModule`, which #10 covers via `typesInModule`. **Needs approval.** This also means #11's
   `reflect.{hpp,cpp}` is discarded, which is a replaced subsystem.
2. **Result type.** Proposal: keep `Expected`/`Status` as the canonical result type. Adopt #11's
   `Result<T>` only inside `error.hpp` as a thin adapter, or replace it with `Expected`. Replacing
   `Result<T>` with `Expected` removes a second result type. **Needs approval**, because #11's public
   error API returns `Result<T>`.
3. **InitGraph vs ModuleHost.** Proposal: adopt **ModuleHost (#9)** as the one module architecture,
   and make `EngineLifecycle` the owner of engine state while `ModuleHost` owns registration,
   dependencies, ordering, rollback and reverse shutdown. Retire `InitGraph`'s planning code. Keep
   Task 1's `EngineLifecycle` transition table and `OperationGate`. This is a fundamental architecture
   change: **needs approval**.
4. **Protected headers.** `core/*.hpp` (the new event, error, reflect, config and module headers) and
   `CMakeLists.txt` are protected. Adding them is a proposal, not a landing. **Needs owner approval.**

## 10. Plan (after approval)

Phase order, each step verified before the next:

1. Create the integration branch from `0e3c3da`. Do not touch PR branches.
2. Apply the approved reflection choice (#10 base; #11 event/error API adapted to it).
3. Land the module host (#9) on the lifecycle, retiring `InitGraph` planning.
4. Integrate config (#10) at the defined startup point, before the job system.
5. Integrate events and errors (#11), with the publish-during-shutdown rule defined.
6. Keep BART (identical on all heads); add lifecycle-interaction tests.
7. Run host suite, ASan, UBSan, TSan, Android compile check. Record real results.
8. Docs and the 13-section report. Open the integration PR to `main`. Do not merge.

## 11. Open questions for the user

- Approve decisions 9.1–9.4 above (reflection base, single result type, ModuleHost as the one module
  system, and protected-path additions).
- Task 1 PR placement (still unanswered): should Task 1 remain on PR #8, or go in a new PR?
- PR #9 and #10 target `arena/7d296173` (PR #8's branch), not `main`. Should their PR bases be
  retargeted after the merge sequence is decided? (Retargeting is a GitHub setting change; I will not
  do it without approval.)

## 12. Decisions received (owner, this session)

| Decision | Answer | Effect |
| --- | --- | --- |
| Canonical reflection | PR #10 `burhan::reflect` | #11 `reflect.{hpp,cpp}` discarded; #11 event/error code adapts to #10 |
| Result type | Keep `Expected`/`Status` | `Result<T>` removed or reduced to a thin adapter |
| Module architecture | ModuleHost (#9) + EngineLifecycle (Task 1) | `InitGraph` planning retired; state machine and `OperationGate` kept |
| Task 1 placement | Move to a new PR | **Blocked, see 13** |

## 13. Blockers found after the decisions

1. **Integration branch name.** The mission asks for a separate integration branch. The session rules
   fix work to `arena/7d296173-burhan-engine` and forbid creating or pushing other branches. The
   integration PR therefore has to be this branch's PR (PR #8), unless the owner lifts that rule.
2. **Task 1 as a new PR.** GitHub allows only one open PR per head/base pair. A second PR from this
   branch to `main` cannot exist while PR #8 is open. A new PR for Task 1 needs a new branch, which
   conflicts with item 1.
3. **Protected-path landing.** The integration changes `app/src/main/cpp/CMakeLists.txt`,
   `app/src/main/cpp/tests/CMakeLists.txt` and `app/src/main/cpp/core/*.hpp`. The approvals above
   cover the architecture, not an explicit landing of these paths. The coordinator rules require a
   separate owner approval.
4. **Audit commit.** `docs/integration/PR8-11_AUDIT.md` is committed locally (not pushed) so it does
   not change PR #8 while blocker 2 is open.
