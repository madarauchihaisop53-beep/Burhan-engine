# BURHAN ENGINE — Module registration and dependency-aware initialization

**Status:** implemented and host-verified (2026-12-05). Not yet wired into `Engine` — that wiring is owned by
the parallel *Engine Initialization / Shutdown / Lifecycle Management* session. This document is the contract
between the two tasks. It describes the code as it actually exists; read it alongside the sources:

| File | Contents |
| --- | --- |
| `app/src/main/cpp/module/module_graph.hpp` | Dependency graph resolution (pure, self-contained) |
| `app/src/main/cpp/module/module_registry.hpp` | `ModuleRegistry`: registration, validation, lookup, lifetime tracking |
| `app/src/main/cpp/module/module_host.hpp` | `ModuleHost`: initialization, rollback, teardown, lifecycle entry points |
| `app/src/main/cpp/tests/test_module.cpp` | 55 host test cases |

The only protected-path change is a single line in `app/src/main/cpp/tests/CMakeLists.txt` registering
`test_module.cpp` (the test files are listed explicitly there; `scripts/build-host-tests.sh` already globs
`tests/*.cpp`, so it needed no change). No existing source file was modified. Owner approval for that one
line is claimed under the module-registration directive (this task), and it is recorded in the pull request
description.

All three headers are **header-only** and contain no platform-specific code, no GL references and no
allocation-heavy runtime paths. They compile on the host (x86-64) and are architecture-neutral C++20, so
Android ARM64 and future Windows/Linux builds see the same code. There is nothing macOS-specific and none is planned.

## 1. Why

The engine today constructs its subsystems by hand inside `Engine` (`jobs_`, `assets_`, `physics_`,
`scripts_`, `renderer_`, ...). That works for one binary, but it does not give us: unique module identity,
dependency declarations, deterministic bring-up order, failure isolation, reverse-order teardown, or a
stable place for future systems (Audio, Animation, Navigation, AI, Editor) to plug in without editing a
growing central list. `module/` is that place.

## 2. Registration architecture

### 2.1 Identity

A module's identity is its **name**: 1–64 characters, lowercase letters, digits, `.`, `_`, `-`, first
character alphanumeric (`rhi.gl-es_3.0` is valid; `Rhi`, `-rhi`, `rhi gl` are not). Names are unique within a
`ModuleRegistry`; a duplicate is rejected. No integer handles are exposed, so there is no stale-handle class
of bugs. `ModuleRegistry` stores records in an append-only vector of unique_ptr slots (never moved) with a
name→slot hash map for O(1) lookup; `ModuleInfo` is always returned **by value**, so no internal pointer ever
escapes the mutex.

### 2.2 Phases

The registry has two phases:

- **Open** (the default): `registerModule` / `unregisterModule` are allowed.
- **Locked**: set by the host when initialization begins. Registration and unregistration are rejected with
  `"registry is locked: initialization has begun"` for the rest of the registry's lifetime. This is a
  deliberate, documented limitation (no late registration, no hot-module plug-in yet — see §10).

### 2.3 Unregistration

`unregisterModule(name)` is legal only while (a) the registry is Open, (b) the module has state `Registered`
(it has never been initialized), and (c) no other registered module declares it as a dependency (the error
names the dependent). It is an administrative operation for tests and for aborting a bad startup sequence;
the normal teardown path is `ModuleHost::shutdownAll()`.

### 2.4 Ownership and lifetime tracking

The registry **borrows** `ModuleDescriptor::context`; the registering side owns it and must keep it alive
until the module's final `shutdown()` returns. The registry never dereferences `context`. Per module it
tracks:

| Field | Meaning |
| --- | --- |
| `state` | `Registered → Initializing → Ready | Failed | Skipped → Shutdown` |
| `lastError` | message from the last failed initialization/shutdown (empty on success) |
| `initCalls` / `shutdownCalls` | enter counts; useful for asserting exactly-once behaviour |

State names are available as `moduleStateName()` and through `operator<<` for logs.

## 3. The module descriptor

```cpp
struct ModuleDescriptor {
    std::string name;                     // required, unique, validated
    std::string displayName;              // optional; defaults to `name`
    std::string version;                  // optional, free-form ("1.0.0", "2026.12")
    std::vector<std::string> dependencies;// required modules, initialized before this one
    Status (*initialize)(void* context);  // required
    void   (*shutdown)(void* context);     // optional; call in reverse dependency order
    void*  context;                        // caller-owned, not owned by the registry
};
```

Contract of the descriptor functions:

- `initialize` returns `Status::success()` or `Status::failure(reason)`. It must **not** throw for ordinary
  failures; if it does throw, the host catches it and reports `"uncaught exception: <what>"` as the failure
  reason. **On failure it must release whatever it allocated** — the host does not call `shutdown()` for a
  module that never reached `Ready`.
- `shutdown` is optional (a module with nothing to release omits it and transitions to `Shutdown` directly).
  Throwing is caught, reported as a *cleanup failure* and treated as "not torn down" (see §7).
- `context` is handed to both functions untouched. Prefer a pointer to a per-module struct over globals; it
  keeps modules unit-testable.

Registration-time validation (all problems reported in one joined message): name format, missing
`initialize`, empty dependency entries, duplicate dependency entries, dependencies that are not valid module
names. A dependency on a *not yet registered* module is legal — registration order may differ from dependency
order; that is what graph resolution is for.

## 4. Declaring dependencies

Dependencies are **names**, listed in `ModuleDescriptor::dependencies`. Examples: the renderer depends on
`"memory"` and `"rhi"`; the asset database depends on `"core"`; the AI layer depends on the scene system.

Rules enforced at registration: non-empty, valid-name format, no duplicates.
Rules enforced at graph resolution: no self-dependencies (`"module 'x' depends on itself"`), no missing
modules (`"module 'x' depends on missing module 'y'"`), no cycles. Resolution is all-or-nothing: if any of
these fire, *nothing* is initialized, not even the valid part of the graph (see §6).

## 5. Dependency graph resolution

`module_graph.hpp` is a pure function of the registered set:

```cpp
ModuleDependencyResolution resolveModuleDependencies(const std::vector<ModuleDependencyNode>& nodes);
```

`ModuleDependencyResolution` reports: `ok`, the deterministic `order`, `declarationErrors`,
`missingDependencies`, `circularModules` and a concrete `cyclePath` witness (`"a -> b -> a"`, isolated by a
three-color iterative DFS restricted to the unplaceable subgraph). Missing and declaration problems are
collected exhaustively before any graph work is done, so one resolution call names *every* problem, not just
the first.

The algorithm is **Kahn's topological sort** over an in-degree counted adjacency list, with the ready set
held in a `std::set<std::string>`. That yields the *lexicographically smallest* ready module at each step,
which makes the resolved order:

- deterministic across runs, platforms and registration orders;
- independent of hash-map iteration order;
- O((V + E) log V).

Rationale for not using a naive DFS post-order: DFS gives no stable tie-break among independent branches and
its natural cycle diagnostics are worse; Kahn's naturally produces "dependencies first" and, when the graph
is a DAG, always terminates with every node placed. For the ~tens of modules an engine registers, the
`log V` factor is irrelevant.

`ModuleHost::resolution()` performs the same computation without initializing anything (a dry run), used by
tools and diagnostics.

## 6. Initialization ordering and semantics

`ModuleHost::initializeAll()` performs, in order:

1. If every registered module is already `Ready`, returns `{ success = true, alreadyInitialized = true }`
   without calling any `initialize` again (idempotent).
2. Locks the registry (§2.2) and resets leftover `Failed`/`Skipped`/`Shutdown` modules to `Registered`
   (call counters are kept), so a failed attempt can be cleanly retried.
3. Resolves the dependency graph. On failure: nothing is initialized, every module stays `Registered`, and
   the report's `orderError` plus `resolution` carry the full diagnostics.
4. Walks the resolved order. Before initializing a module it verifies that **every dependency of that module
   is `Ready`**; otherwise the module is marked `Skipped` with a reason naming the dependency and its current
   state (`"dependency 'bad' is not Ready (state: Failed)"`), and `initialize` is not called. This transitively
   blocks whole dependent subtrees, not just direct dependencies.
5. Each module is marked `Initializing`, its `initCalls` counter is incremented, `initialize` is called under
   a catch-all, and the module is marked `Ready` (success) or `Failed` (failure, with `lastError` set).
6. If any module failed, all modules that reached `Ready` in this call are shut down **in reverse
   dependency order**; modules that failed or were skipped are *not* shut down (a failed module owns its own
   partial cleanup; a skipped module never allocated anything). A module whose rollback teardown throws is
   left `Ready` and recorded in `cleanupFailures`; the unconditional `shutdownAll()` the lifecycle calls
   after a failed start retries it. Modules torn down by the rollback are then `Shutdown`. The report lists
   `initialized`, `rolledBack`, `skipped`, `failures` and `cleanupFailures`.

Because rollback seals the failure, after `initializeAll()` returns **no module is in a half-initialized
state**: each module is `Ready` (success) or `Registered`/`Failed`/`Skipped`/`Shutdown` (failure). A retry is
a fresh, complete attempt, not a resume of a torn-down state.

## 7. Failure propagation

| Failure | Where detected | Result |
| --- | --- | --- |
| Empty/invalid name, missing `initialize`, malformed/duplicate dependencies | `registerModule` | `Status::failure("invalid module descriptor for '<name>': ...")` |
| Duplicate module name | `registerModule` | `Status::failure("module '<name>' is already registered")` |
| Registration after initialization began | `registerModule` | `Status::failure("registry is locked: ...")` |
| Self-dependency, duplicate dependencies in input set, empty entries | `resolveModuleDependencies` | `resolution.declarationErrors` |
| Missing dependency | `resolveModuleDependencies` | `resolution.missingDependencies` → `initializeAll()` sets `orderError`, initializes nothing |
| Cycle (2-way or n-way) | `resolveModuleDependencies` | `resolution.circularModules` + `resolution.cyclePath` witness (`"a -> b -> a"`) |
| `initialize` returns `Status::failure` | `initializeAll` | module `Failed`, dependents `Skipped`, rollback of the `Ready` set |
| `initialize` throws | `initializeAll` | same as above, with `"uncaught exception: <what>"` as the reason |
| `shutdown` throws (during rollback or teardown) | `initializeAll` / `shutdownAll` | `cleanupFailures` entry; module stays `Ready` so the next `shutdownAll()` retries it; teardown continues |

`ModuleInitReport::summary()` renders a one-line human summary for an engine log line, e.g.
`module 'memory' failed to initialize (out of memory); rolled back 1 modules`.

## 8. Reverse-order shutdown

`ModuleHost::shutdownAll()` tears down every `Ready` module in the reverse of the captured initialization
order (re-resolving the graph, or falling back to reverse registration order, if called before any successful
initialization). Therefore:

- A module's teardown always runs **before** the teardown of the modules it depends on.
- Nothing that depends on a module is alive after that module is shut down.
- `Failed`, `Skipped`, `Registered` and `Shutdown` modules are never sent to `shutdown()`, so a module is
  never destroyed before it was fully constructed — and never twice (counters pin this).
- `shutdownAll()` is idempotent: after a successful teardown, a repeat call reports `nothingToDo`. After a
  failed `initializeAll()`, it reports `nothingToDo` too, because rollback already ran (it is not a second
  shutdown architecture — it is the same code path).
- `shutdownModule(name)` tears down one module, refusing with a message naming the dependents while any
  other `Ready` module declares `name` as a dependency.

`shutdownModule` does **not** alter the order used by `shutdownAll()`; mixing the two is legal but a module
torn down through `shutdownModule` is simply `Shutdown` when `shutdownAll()` runs.

## 9. Lifecycle integration contract (parallel session)

The engine lifecycle session owns Engine Initialization, Engine Shutdown and Lifecycle Management **as a
state machine**. This module hosts no state machine and must not grow one. The contract:

### 9.1 What the lifecycle manager calls

```cpp
// Engine::initialize (phase 1), after project filesystem/jobs are available:
for (every subsystem-as-module to register, in any order) {
    Status registered = host.registerModule(makeDescriptorFor(subsystem));
    if (!registered) { /* startup abort path */ }
}
burhan::ModuleInitReport report = host.initializeAll();
if (!report.success) {
    // Abort startup. Optionally surface report.summary() and report.failures in the console.
    return Status::failure(report.summary());   // Engine lifecycle then decides how to report
}
// Lifecycle proceeds to Ready.

// Engine::shutdown:
burhan::ModuleShutdownReport teardown = host.shutdownAll();
// Engine lifecycle decides how to report teardown.cleanupFailures (log, console, telemetry).
```

### 9.2 Responsibilities, split explicitly

| Concern | Owner |
| --- | --- |
| Engine lifecycle states (Uninitialized/Initializing/Ready/Failed/ShuttingDown) | lifecycle session |
| Which subsystems exist and when they register | lifecycle session (it consumes this API) |
| Registration, validation, lookup, lifetime counters | `ModuleRegistry` (this work) |
| Dependency graph, initialization order, rollback | `ModuleHost` (this work) |
| Failure to initialize a module | module author; reported through `ModuleInitReport` |
| Reacting to an initialization failure (UI message, abort, crash policy) | lifecycle session |
| Reverse-order teardown of `Ready` modules | `ModuleHost::shutdownAll()` (this work) |
| Post-shutdown engine state transitions | lifecycle session |

### 9.3 Guarantees the lifecycle session can rely on

- `initializeAll()` never throws, returns a fully populated `ModuleInitReport`, and leaves the registry in a
  consistent, queryable state on every path.
- `shutdownAll()` never throws, is idempotent and safe to call unconditionally (including after a failed
  `initializeAll()`).
- No engine internals (GL, Scene, RHI) are touched by the host; it is pure orchestration plus logging.
- After rollback in `initializeAll()`, no registered module is in a partially initialized state.
- `ModuleHost` is independently constructible, so the lifecycle session can integration-test its wiring with
  a fresh host per scenario.

### 9.4 What the lifecycle session must NOT do

- Must not add a second initialization state machine or a parallel shutdown architecture.
- Must not modify `module/` or `tests/test_module.cpp` semantics without coordinating with the owner — the
  registration/initialization API is a shared contract; extension only through new files/new modules.
- Must not register modules lazily after `initializeAll()` — the registry is locked then by design.
- Must not call `shutdown()` itself; teardown goes through `shutdownAll()` / `shutdownModule()`.

### 9.5 What is *not* wired yet (by design)

`Engine` still constructs its subsystems directly; `ModuleHost` is not instantiated anywhere yet. Wiring —
moving subsystem creation behind descriptors and calling the host from `Engine::initialize`/`shutdown` —
is the lifecycle session's change. Existing callers, the 168-case (now 320-case) suite and the CMake source
lists are untouched; the host sits beside the engine, fully tested, until it is wired.

### 9.6 Recommended integration order for the lifecycle task

1. Read this document and `module/module_host.hpp` (entry points) and `module/module_registry.hpp`.
2. Add a `std::unique_ptr<ModuleHost> moduleHost_;` (or a member) on the lifecycle side; register descriptors
   for the existing subsystems starting with dependency-leaf modules (e.g. jobs → memory → scene → ...).
   Subsystems that are not yet descriptors can simply not be registered initially — wiring is incremental.
3. Call `initializeAll()` where `Engine::initialize` currently begins subsystem setup; treat
   `report.success == false` as "abort engine initialization with `report.summary()`".
4. Call `shutdownAll()` inside `Engine::shutdown`, in place of (or alongside) the current manual teardown.
5. Surface `report`/`teardown` in `statsJson()` (e.g. `modules.initFailures`, `modules.shutdownFailures`).
6. Add integration tests using a fresh `ModuleHost` against the real subsystem descriptors.

## 10. Registering a new module (for future developers)

```cpp
// 1. Define the module's context (no globals).
struct AudioModule { /* device, mixer, buses, ... */ };

// 2. Write the entry points.
static Status audioInitialize(void* context) {
    auto* module = static_cast<AudioModule*>(context);
    // open the device; return Status::failure("audio device unavailable") on error.
    return Status::success();
}
static void audioShutdown(void* context) { auto* module = static_cast<AudioModule*>(context); /* close */ }

// 3. At startup (before initializeAll), register one descriptor. Nothing else changes.
ModuleDescriptor descriptor;
descriptor.name = "audio";
descriptor.displayName = "Audio (miniaudio)";
descriptor.version = "1.0.0";
descriptor.dependencies = {"core", "memory"};   // resolved by the host, never hand-ordered
descriptor.initialize = &audioInitialize;
descriptor.shutdown = &audioShutdown;
descriptor.context = &audioModule_;              // owned by the caller
host.registerModule(std::move(descriptor));
```

The descriptor list for a new subsystem is the *only* edit needed; no central list, no switch statement, no
new translation unit in `burhan_engine_core` (the headers are header-only and already compiled where used).
The engine catalogue of potential modules (not all of which exist or will ever need to): `core`, `memory`,
`job_system`, `platform`, `rhi`, `renderer`, `assets`, `scene`, `physics`, `animation`, `audio`, `input`,
`scripting`, `ai`, `editor`.

## 11. Known limitations and future extension points

- **Registration is one-shot.** After initialization begins, the registry is permanently locked. Late
  registration (plugins, hot-reload, DLC modules) requires an incremental graph update; not implemented —
  deliberately, until a real use case exists.
- **Initialization is single-threaded and synchronous.** Modules initialize sequentially on the caller's
  thread; parallel readiness (independent leaves initializing concurrently) is a possible optimization once
  measurements show it matters.
- **Rollback is total.** A failure shuts down every module that initialized in the attempt. There is no
  "keep the independent prefix alive" mode; it would complicate the lifecycle state machine for little gain.
- **No transactions across `shutdown`.** A teardown that throws leaves the module `Ready`; a retry is the
  only recovery, and the failure is reported every time. Modules that can fail teardown should make it
  idempotent.
- **No dependency version constraints** (`"rhi >= 2.0"`). Names only; version negotiation is a future
  extension (the `version` field is recorded and queryable today).
- **No optional/weak dependencies** (`"editor, but it is fine if missing"`). All declared dependencies are
  hard requirements. A `kind = required | optional` field would be the minimal extension.
- **Header-only by design.** The implementation is compiled at the point of use; no CMake source list changed
  except one test line. If the owner prefers compiled units, moving the three headers to `.cpp` files is a
  mechanical change touching the protected `CMakeLists.txt`.
- **ADR not yet recorded.** `docs/adr/**` is a protected path; the lifecycle session or the owner should
  approve/record *ADR 0006 — module registration and dependency-aware initialization* referencing this file.
- **Not wired into `Engine`, not device-verified.** Host-verified only; see §12. Wiring (with the lifecycle
  session) and an A17 device pass remain ahead of this task's closure.

## 12. Verification (this change)

- Host suite (via `scripts/build-host-tests.sh --run`, g++ 12.2.0, `-Wall -Wextra -Wpedantic`):
  **320 cases, 0 failures** — 265 pre-existing on the branch base plus **55 new** in `test_module.cpp`.
- ThreadSanitizer (`--sanitize=thread`): **320/320, 0 warnings**.
- AddressSanitizer + UndefinedBehaviorSanitizer (`--sanitize=address,undefined`): **320/320, 0 reports**.
- `check-gl-isolation.py`, `verify-agent-policy.py`, `verify-skills.py`: **green**.
- `scripts/verify-native.sh` could not run here (this sandbox has no `cmake`); the equivalent g++ build
  (`scripts/build-host-tests.sh`) was used and passes. CI (GitHub Actions, CMake + Ninja) builds the same
  tree with the added `test_module.cpp` line and is the authority for the Android/CI result.
- Android ARM64 (via `ziglang` 0.17.1, `zig c++ -target aarch64-linux-gnu`): all 73 engine translation
  units compile for `aarch64`, `libburhan_engine.so` links with `-Wl,--no-undefined`, and
  `scripts/arm64-check/check_jni_exports.py` reports **10/10 JNI exports, ELF64 AArch64 DYN**.
  `tests/test_module.cpp` also compiles cleanly for `aarch64` with `-Wall -Wextra -Wpedantic`.
  Note: the in-repo `scripts/verify-arm64-abi.sh` fails at *link* time on this branch for a pre-existing
  reason — its hardcoded source list predates the RHI work and omits `rhi/*.cpp`, so `rendering/renderer.cpp`
  fails to resolve `rhi::GlDevice`. That gate is protected and was not modified; the local run above used the
  same steps with `rhi/*.cpp` added (as a previous session did). CI's NDK build is unaffected.
  No physical device was used; on-device validation remains outstanding and is not claimed.
- No physical-device testing was performed, and none is claimed anywhere in this change.
