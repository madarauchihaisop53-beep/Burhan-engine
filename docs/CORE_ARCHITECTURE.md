# Core architecture: events, errors, reflection

`docs/ARCHITECTURE.md` describes the engine's layers; `docs/M3_TARGET_ARCHITECTURE.md` the milestone
plan; `docs/adr/0005-core-runtime-foundation.md` the Runtime/Arena/JobSystem/Profiler contracts. This
document covers the three cross-cutting systems the rest of the engine talks through:

| System | Header | Owner in the runtime |
| --- | --- | --- |
| Event/message bus | `core/event.hpp` | `Engine::eventBus()` |
| Centralized errors | `core/error.hpp` | `Engine::errorReporter()` |
| Reflection / type registry | `core/reflect.hpp` | `Engine::typeRegistry()` |

The three are **independent**: `core/error.hpp` includes only `core/log.hpp` + `core/result.hpp`,
`core/reflect.hpp` includes only `core/error.hpp` + `core/result.hpp`, and `core/event.hpp` includes
only `core/error.hpp` + `core/result.hpp`. `core/event.cpp` includes `core/reflect.hpp` for one
optional bridge function — the headers form no cycle, so each system is usable and testable alone
(`tests/test_error.cpp`, `tests/test_event.cpp`, `tests/test_reflect.cpp` each link only what they
need).

This document describes the implementation as it exists on this branch. Where something is *not*
implemented, it says so (§14).

---

## 1. Scope, non-goals and relationship to existing code

Deliberately **not** implemented here, because another subsystem owns it:

- **No lifecycle manager.** `Engine::initialize()/shutdown()` stay the lifecycle. This layer only makes
  failures *observable* (`ErrorReporter::hasCritical()`) and lifecycle *facts* subscribable
  (`EngineInitialized`, `EngineShutdown`).
- **No module registry.** `TypeRegistry::registerModule()` runs a registration callback and tags types
  with a module name; it does not order, load or resolve modules.
- **No second logging/diagnostics stack.** Errors go through the existing `core/log.hpp` `Logger`;
  `Engine::statsJson()` remains the aggregation point and gains `events`, `reflection` and `errors`
  objects.
- **No replacement for `Status`/`Expected`.** `core/result.hpp` is untouched; `core/error.hpp` adds the
  structured layer and adapters (`toStatus`, `toError`, `toResult`, `toExpected`).

---

## 2. Event/message architecture

Communication rule: **subsystems publish facts and subscribe to facts; they never hold pointers to
each other.** The bus is instance-owned (`Engine` owns exactly one); there is no singleton, so tests
and tools can create their own and nothing leaks between them.

```
publisher ──publish(Event)──▶ EventBus ──▶ Subscriber A (priority 10)
(any thread)                  │            Subscriber B (priority 0, filter)
                              ├─▶ queued FIFO (enqueue / dispatchQueued)
                              └─▶ ErrorReporter (registration + dispatch failures)
```

Core types:

- `EventId` (`uint64_t`, `kInvalidEventId = 0`) — the numeric identity of an event *type*.
- `EventDescriptor { id, name, category, kind }` — the registered identity of an event type.
- `Event` — abstract base with `eventId()`, `eventName()`, plus `sequence()`/`timestamp()` stamped by
  the bus at dispatch. Payloads are ordinary fields on the derived struct.
- `EventBus` — registration, subscription, dispatch, queue, statistics.
- `Subscription` — move-only RAII token; destroying it unsubscribes.

### Events vs. commands vs. requests

An event is a **notification**: fire-and-forget, no return value, no guarantee that anyone listened.
This is why the engine keeps three distinct mechanisms and does not route everything through the bus:

| Intent | Mechanism | Why |
| --- | --- | --- |
| Notification ("scene loaded", "asset imported") | `EventBus::publish` | Many unknown subscribers, no reply |
| State change that must be undoable | `scene/commands.hpp` command + `UndoStack` | Needs inverse operation and ordering |
| Asking for data / an operation that can fail | Direct call returning `Result<T>`/`Status` | Caller must see the failure; a bus reply would be indirection |

`EventKind { Notification, Command, Request }` exists so the distinction is visible in diagnostics and
review; the bus dispatches all three identically. Turning the bus into a command or RPC channel is
discouraged — use the mechanisms in the table.

---

## 3. Event declaration and registration

Registration is **explicit and validated**. Publishing an unregistered type is an error that is
reported, never a silent drop — a typo must not silently disable a feature.

Three registration forms:

```cpp
// 1. Typed (preferred): the event type declares its own stable id/name.
struct MyEvent : Event {
    static constexpr EventId kId = 5001;
    EventId eventId() const override { return kId; }
    std::string eventName() const override { return "MyEvent"; }
    int payload = 0;
};
bus.registerEventType<MyEvent>("my-module");      // category

// 2. Explicit id: identities that live outside C++ (scripting, C bindings).
bus.registerEventType(5002, "ScriptEvent", "scripting");

// 3. Auto-assigned id: dynamically declared events; keep the returned id.
Result<EventId> id = bus.registerEventType("DynamicEvent", "tools");
```

Validation (all failures are reported through `ErrorReporter` and returned as `Result<EventId>`):

- empty name → `ErrorCode::InvalidArgument`
- duplicate name or duplicate id → `ErrorCode::AlreadyExists`

Built-in engine events use fixed ids `1001…1013` (`EngineInitialized`, `EngineShutdown`,
`ModuleRegistered`, `ModuleInitialized`, `ModuleInitializationFailed`, `SceneLoaded`, `SceneUnloaded`,
`AssetImported`, `AssetLoadingFailed`, `ConfigurationChanged`, `ResourceDestroyed`,
`ApplicationPaused`, `ApplicationResumed`) and are installed by `EventBus::registerBuiltinEvents()`,
which is idempotent. `Engine` calls it in its constructor, so subscribers can bind before
`initialize()`. Register built-ins before creating auto-id event types: the auto counter is pushed
past `1013` so dynamic ids never collide with the built-in range.

**Pointer stability:** `findEventType()`/`findEventTypeByName()` return pointers owned by the bus.
Descriptors are stored behind `std::unique_ptr`, so a pointer stays valid for the bus's lifetime even
while other threads register further types. The bus never unregisters an event type.

---

## 4. Subscription and unsubscription

```cpp
Subscription sub = bus.subscribeByName("SceneLoaded", [](const Event& e) {
    const auto& scene = static_cast<const SceneLoadedEvent&>(e);
    return Status::success();          // or Status::failure("why it failed")
});
```

- `subscribe(EventId, EventHandler, SubscriptionOptions)` — by id.
- `subscribeByName(name, handler, options)` — convenience; returns an invalid token and reports
  `NotFound` when the name is unknown.
- `SubscriptionOptions { priority, once, filter }` — see §5.
- `unsubscribe(token)` / `Subscription::unsubscribe()` / `~Subscription()` — all idempotent.
- `subscriberCount(id)`, `totalSubscribers()` — diagnostics.

**Lifetime rules.** The token owns the subscription, not the handler's captures — a subscriber that
captures `this` must keep its token as a member so the capture dies first (standard RAII ordering,
same as the existing `IdGenerator`/`Profiler` usage). The bus must outlive the tokens: `Engine`
declares the bus before the systems that subscribe to it and clears subscribers in `~EventBus()`, so a
late unsubscribe after bus destruction is a no-op rather than a crash.

Subscriptions added or removed *during* dispatch take effect on the next dispatch: dispatch works on a
snapshot (§5), which is also what makes "destroy the token from inside its own handler" safe.

---

## 5. Dispatch, queueing and ordering

Two dispatch modes, both explicit — the bus never spawns threads:

**Synchronous (`publish`)**

1. Validate: shut down → `InvalidState` (fails, increments `dropped`); unregistered id → `NotFound`
   (fails, increments `dropped`).
2. Stamp `sequence` + `timestamp`, increment `published`.
3. Snapshot the subscriber list for that id under the lock, release the lock.
4. Sort the snapshot by `priority` (higher first), then subscription order.
5. Invoke each handler outside the lock; a `false` filter result skips that subscriber;
   `once` unsubscribes after a successful invocation.
6. Handler failure (non-ok `Status` or a thrown exception) is caught, counted in `failed`, and reported
   through `ErrorReporter`; the remaining subscribers still run and `publish` still succeeds.
7. Increment `dispatched`.

`publish` therefore fails only for *bus-level* problems (shutdown, unregistered type), not for
subscriber problems. That is the intended separation: a failing observer must not break the publisher.

**Queued (`enqueue` → `dispatchQueued`)**

- `enqueue(std::shared_ptr<const Event>)` validates the same way, then pushes onto a FIFO. Ownership
  moves to the queue (by `shared_ptr`), so the caller's object may die immediately while deferred
  events keep their payload alive.
- `dispatchQueued()` drains the queue in FIFO order and dispatches each event synchronously on the
  calling thread; returns the number dispatched. A second call on an empty queue returns `0`.
- `queuedCount()`, `clearQueue()`.
- Deferring is the caller's decision (typically: end of frame on the main thread). The bus has no
  dispatcher thread; that keeps ordering deterministic and the test story simple.

Ordering guarantees: within a `publish`, handlers run in priority-then-registration order; queued events
dispatch in enqueue order. There is no cross-thread total order — concurrent `publish` calls interleave
by lock acquisition, and `sequence` records the order the bus accepted them.

**Failure isolation** covers handlers, filters and throwing lambdas: all failures become `Error` values
(`ErrorCategory::Event`) reported to the bus's `ErrorReporter` (or the engine log when none is bound),
so nothing is swallowed.

---

## 6. Thread-safety guarantees

| Operation | Safe from any thread | Notes |
| --- | --- | --- |
| `registerEventType*`, `registerBuiltinEvents` | yes | Internally locked; intended for startup |
| `subscribe*`, `unsubscribe`, RAII token destruction | yes | |
| `publish` | yes | Handlers run on the publisher's thread |
| `enqueue`, `dispatchQueued`, `queuedCount`, `clearQueue` | yes | Queue drained by one caller at a time per design |
| `stats`, `diagnostics`, `findEventType*`, `subscriberCount` | yes | Return copies (or stable pointers, §3) |
| `shutdown` | yes | Terminal; idempotent |

Rules that make it work:

1. **Snapshot under lock, invoke outside it.** Handlers may therefore `publish`, `subscribe` or
   `unsubscribe` re-entrantly without deadlock (pinned by
   `jobs_nested_parallel_for_*`-style and `event_concurrent_publishing_is_thread_safe` tests).
2. **Recursive mutex.** Reporting a dispatch failure happens while the bus may already hold its lock,
   and a handler can re-enter the bus on the same thread; a recursive mutex makes that correct instead
   of a self-deadlock.
3. **Lock order is always bus → registry.** The optional reflection check (§11) is performed after the
   bus lock is released, and the registry never calls into the bus.
4. `Event::sequence()/timestamp()` are mutated through a `mutable` pair set under the bus lock, because
   publish takes `const Event&`.

Tests: `event_concurrent_publishing_is_thread_safe` (4 threads × 50 publishes, exact count and stats),
clean under ThreadSanitizer (§15).

---

## 7. Centralized error representation

`core/error.hpp` adds structure on top of `Status`:

```cpp
struct Error {
    ErrorCode code;          // machine-readable reason (closed vocabulary, 0…15)
    ErrorCategory category;  // routing/filtering (0…12: Generic…Fatal)
    Severity severity;       // handling contract, see below
    std::string message;     // human-readable
    std::string context;     // what was being attempted
    std::string subsystem;   // "assets", "events", "reflect", …
    std::string file; int line; std::string function;   // creation site
    bool recoverable = true; // can the caller continue?
};
```

- `BURHAN_MAKE_ERROR(code, category, severity, message, subsystem)` captures `__FILE__/__LINE__/__FUNCTION__`.
- `.withContext(…)`, `.withSubsystem(…)`, `.withLocation(…)` copy-with-annotation: propagation *adds*
  information and never rewrites the original code/category/message.
- `toString()` — `"assets: NotFound [Resource] importing 'model.glb': asset not found (file:42)"`.
- `toJson()` — single-line object for transport to the editor/AI layer; never throws, no pointer or
  buffer contents, so it is safe to log.
- `errorCodeName`, `errorCategoryName`, `severityName`, `isValidErrorCode`, `isValidErrorCategory`,
  `severityToLogLevel`.

Severity is about **handling**, not volume:

| Severity | Meaning | What the engine does |
| --- | --- | --- |
| `Trace` | diagnostics only | not reported as a failure |
| `Info` | noteworthy, success path | logged at info |
| `Warning` | operation failed, engine continues normally | reported; caller may ignore; `statsJson().errors` counts it |
| `Error` | operation failed; caller must handle or propagate | reported; returned as `Result` failure |
| `Critical` | engine cannot continue correctly | reported; `ErrorReporter::hasCritical()` becomes true, `recoverable` is false |

`isFatal()` is `severity == Critical`. A `Critical` error does not abort or throw — it makes the
condition **observable** so the lifecycle owner (another subsystem) can decide. This is the seam a
lifecycle manager uses, without this layer implementing one (§13).

Reporting (`IErrorHandler` / `ErrorReporter`):

- `ErrorReporter` is non-owning, copy-disabled, thread-safe; tracks `reportedCount()`,
  `hasCritical()`, `clearCritical()`.
- Handlers: `LoggingErrorHandler` (default in `Engine`, maps severity to the existing `Logger` levels)
  and `CollectingErrorHandler` (tests/diagnostics, thread-safe, `errorsWithSeverity()`,
  `criticalErrors()`).
- With no handler attached, `report()` still writes to the engine log — errors are never swallowed.
- `reportCritical(error)` forces `Severity::Critical` and `recoverable = false`.

---

## 8. Error propagation and severity

Propagation is by value and by return, never by exception:

1. **Subsystem operation fails** → return `Result<T>` (new code) or `Status` (legacy code); annotate with
   `withContext()` at each hop that knows more.
2. **Initialization failure** → report `Severity::Critical` with `ErrorCategory::Lifecycle`, then return
   `toStatus(error)` so the existing `Status`-based call sites keep working. `Engine::initialize()` does
   exactly this when the project filesystem is missing, which is pinned by
   `error_engine_initialization_failure_is_critical_and_observable`.
3. **Resource loading / import failures** → `ErrorCategory::Resource`/`Io` + `Warning`/`Error`; existing
   asset code keeps returning `Status`, which converts with `toError()` when structure is needed.
4. **Invalid configuration** → `ErrorCode::InvalidArgument` + `Configuration`.
5. **Event dispatch failures** → converted to `ErrorCategory::Event` inside the bus (§5).
6. **Dependency resolution failures** → `ErrorCode::DependencyError` (reflection uses it for an
   unregistered base type).
7. **Runtime subsystem failures** → `Runtime`/`Fatal` categories; `Critical` only when the engine can no
   longer be correct.

Exceptions are caught at boundaries (event handlers/filters, and any future script binding) and
converted to `Error`; they are never the primary mechanism and never cross a subsystem boundary.

---

## 9. Result/Expected conventions

`Result<T>` (Expected-style, in `core/error.hpp`) is the API for operations that can fail:

```cpp
Result<MeshId> load(const std::string& path);
Result<void>   save();
```

- `ok()`, `operator bool`, `value()`, `operator*`, `operator->`, `error()`, `valueOr(fallback)`.
- Monadic chaining: `andThen(fn)` runs `fn` only on success and propagates the failure unchanged;
  `map(fn)` transforms the value, propagating failure.
- `Result<void>` has `ok()`, `error()`, `andThen()`.
- Dereferencing a failed `Result` is a programming error (precondition), not a runtime failure path;
  check `ok()` first.

**Legacy interop** (`core/result.hpp` untouched):

| Adapter | Direction |
| --- | --- |
| `toStatus(const Error&)` | structured → `Status` (message keeps code + context) |
| `toError(const Status&, code, category, subsystem)` | legacy → structured |
| `toResult(const Expected<T>&)` | legacy → `Result<T>` |
| `toExpected(const Result<T>&)` | `Result<T>` → legacy |

Conventions: new code returns `Result<T>`; code that a Kotlin/editor bridge already consumes keeps
`Status`; only one representation is created per failure and reported once at the boundary that
decides to report it.

---

## 10. Reflection/type registry architecture

Goal: runtime knowledge of the engine's types with **no macros, no code generator and no third-party
reflection library**. Registration is explicit, validated at init time, and cheap to read at runtime
(hash lookups, copies only when a caller asks for a list).

```cpp
TypeRegistry registry;                         // or TypeRegistry::global()
Result<TypeId> id = TypeBuilder<Player>(registry, "Player")
                        .category("scene")
                        .module("scene")
                        .description("Player controller")
                        .base<Actor>()                                // C++ base -> id at build()
                        .property("speed", &Player::speed, PropertySerialized, "Movement")
                        .propertyMetadata("speed", "range", "0,10")
                        .method(MethodInfo{"jump", "jump() -> void", "start a jump",
                                           [](void* object, const std::vector<Value>&) {
                                               static_cast<Player*>(object)->jump();
                                               return Value{};
                                           }})
                        .build();                                    // validates + registers
```

- `TypeId` (`uint64_t`, `kInvalidTypeId = 0`); ids are assigned by the registry or declared explicitly
  (explicit ids are stable across runs and are what serialization should persist).
- `registerType(const TypeInfo&)` — manual, no C++ binding.
- `registerType<T>(name, category, module)` / `registerCppType<T>(const TypeInfo&)` — bind a
  `std::type_index` so `findByCppType<T>()` works.
- `TypeBuilder<T>` — fluent registration with member-pointer properties and typed method invokers.
- Lookup: `findById`, `findByName`, `findByCppType<T>()`; `allTypes()`, `typesInModule()`, `typeCount()`.
  Pointers returned by lookups are stable until the type is unregistered or the registry cleared
  (types are stored behind `std::unique_ptr`); lookups never allocate.
- Inheritance: `isDerivedFrom(id|name, id|name)` is a transitive, cycle-tolerant BFS over direct bases;
  `isDerivedFrom(x, x)` is `true`.
- Lifetime: `unregisterType(id)` refuses while another registered type lists `id` as a base (returns
  `false`), `clear()` drops everything, `diagnostics()` summarises the registry.
- `TypeRegistry::global()` returns a process-wide instance for engine-wide types; tests and tools prefer
  instance registries, which is why the registry is not forced to be a singleton.

Validation happens **before** anything is stored, and every rejection is reported
(`ErrorCategory::Reflection`): empty type name, duplicate name, duplicate id, duplicate C++ type,
property with an empty name, duplicate property names, duplicate method names, a type listing itself as
its own base, and a base id that is not registered (`ErrorCode::DependencyError`). A rejected type
leaves no partial state behind.

---

## 11. Type metadata and property metadata

```cpp
struct TypeInfo {
    TypeId id; std::string name, category, module, description;
    size_t size = 0, alignment = 0;                 // 0 for non-C++-bound types
    std::vector<TypeId> bases;                      // direct bases
    std::vector<PropertyInfo> properties;
    std::vector<MethodInfo> methods;
    std::unordered_map<std::string, std::string> metadata;   // free-form annotations
    const PropertyInfo* findProperty(name); const MethodInfo* findMethod(name);
    std::string metadataValue(key, fallback);
};

struct PropertyInfo {
    std::string name, typeName, category, description;
    TypeId typeId; PropertyType type;               // Bool…Color, Enum, Object, Custom
    size_t offset, size;                            // for standard-layout owners
    int flags;                                      // ReadOnly|Transient|Hidden|Serialized
    std::unordered_map<std::string, std::string> metadata;   // e.g. "range", "units", "min"/"max"
    std::function<Value(const void*)> getter;
    std::function<Status(void*, const Value&)> setter;
};
```

- `Value` is a `std::variant<monostate, bool, int64_t, double, string, Vec3, Color>`: no `std::any`
  (which would hide the type from an inspector) and no JSON dependency in the core.
- Accessors are type-erased and **null-safe**: a null object, or a `Value` of the wrong kind, returns a
  failure `Status` instead of dereferencing anything (`reflect_safe_type_queries_never_crash`).
- Flags tell consumers what to do: `PropertyReadOnly` (no setter), `PropertyTransient` (never
  serialized), `PropertyHidden` (inspector hides it), `PropertySerialized`.
- `MethodInfo { name, signature, description, invoker(void*, vector<Value>) }` — metadata for
  tooling; invocation is explicit, not reflection-driven dispatch.
- Anything the model does not yet express goes in `metadata` (string→string), e.g. `units`, `range`.

Events participate lightly: `reflectEventType(registry, descriptor, module = "events")` declares a
registered event type in the registry as a `TypeInfo` whose `category` is the event category and whose
`metadata` carries `eventId` and `kind`. `Engine` reflects its 13 built-in events at construction, so
`typeRegistry()` is immediately useful for event enumeration. When a registry is bound to the bus
(`EventBus::setTypeRegistry`), `publish()` reports one `Warning` per event id whose type was never
declared — a discoverability diagnostic for tools, never a delivery gate (§14).

---

## 12. Module integration

`TypeRegistry::registerModule(name, fn)` runs a registration callback and returns its `Result`. It is
**the seam** for a module manager, and deliberately nothing more: no ordering, no dependencies, no
loading. Types registered inside should be tagged with `.module(name)` so `typesInModule()` answers
"what does this module add?".

Integration contract for the module/lifecycle work happening in parallel:

1. On module init, call `registerModule(name, [](TypeRegistry& r) { … })` for reflected types and
   `eventBus().registerEventType<T>()` for that module's events.
2. Publish `ModuleRegistered` / `ModuleInitialized` on success, `ModuleInitializationFailed` (with
   `moduleName` + `errorMessage`) on failure, and report the same failure through
   `ErrorReporter` (`Severity::Error`, `ErrorCategory::Lifecycle`) so it is visible in
   `statsJson().errors` as well.
3. Do not add a second registry or a second bus: this one is owned by `Engine` and passed by reference.
4. Lock order stays bus → registry (§6). Modules must not call `publish()` while holding a registry
   lock they took themselves around a call into the bus.

If the module manager needs a stronger contract (dependency-aware ordering, unload hooks), that belongs
in its own header; these three systems only need the two calls above.

---

## 13. Lifecycle integration

`Engine` owns `ErrorReporter` + `LoggingErrorHandler`, `EventBus`, `TypeRegistry` (declared before the
subsystems that use them) and wires them in the constructor:

| Moment | Behavior |
| --- | --- |
| `Engine::Engine()` | reporter→logging handler; bus→reporter; bus→registry; `registerBuiltinEvents()`; built-in events reflected into the registry |
| `Engine::initialize()` | missing project filesystem → `Critical`/`Lifecycle` error reported, `toStatus()` returned, **no** `EngineInitialized` published; success → `EngineInitialized` (with `engineVersion`) |
| `Engine::loadScene()` | `SceneLoaded` (`sceneName`, `entityCount`) |
| `pause(true/false)` | `ApplicationPaused` / `ApplicationResumed` |
| `Engine::shutdown()` | `EngineShutdown` |
| `Engine::statsJson()` | adds `events{types,subscribers,published,dispatched,failed,dropped,queued}`, `reflection{types}`, `errors{reported,hasCritical}` |

What the lifecycle owner (parallel session) should consume:

- `Engine::errorReporter().hasCritical()` after `initialize()` — the supported way to detect a fatal
  init failure without string matching. `clearCritical()` resets the flag, not the history.
- `Engine::eventBus()` subscriptions for `EngineInitialized`/`EngineShutdown` to react to lifecycle
  transitions instead of polling.
- `Engine::statsJson()["errors"|"events"|"reflection"]` for diagnostics/telemetry.

This layer does **not** decide to stop the engine, restart subsystems or tear down modules; it reports
and publishes, the owner acts.

---

## 14. Known limitations and extension points

Limitations (deliberate, documented rather than hidden):

1. **No async execution.** `enqueue`/`dispatchQueued` buffer events; they do not start threads. Wiring a
   `JobSystem` worker to `dispatchQueued()` is the intended extension, and doing it requires an explicit
   ordering policy first.
2. **No pre-dispatch veto/interception.** Subscribers observe; they cannot cancel an event. Validation
   belongs at the publisher.
3. **Event payloads are not auto-reflected.** `reflectEventType` publishes descriptor metadata
   (id/name/category/kind) only; per-event payload fields would need either a `TypeBuilder` per event or
   a code-generation step. Editor/AI introspection of arbitrary payloads is therefore not available yet.
4. **No event persistence, replay or network transport.** The bus is in-process.
5. **Handler snapshot copies `std::function`s per dispatch.** Correct and simple; measurable in a
   per-frame path with many subscribers. The renderer's per-frame loops therefore do not publish
   per-object events (see §16 for the perf rule).
6. **`Error` has no backtrace/stack capture** — location is the creation site, plus context added while
   propagating. Adding async-signal-safe stack capture would be a separate, platform-isolated change.
7. **`PropertyInfo` getters/setters assume a standard-layout owner layout.** Types with virtual bases
   or multiple inheritance need layout-aware accessors; the model registers what it can verify.
8. **`TypeRegistry` has no thread-affinity guarantees for registration** beyond being locked: concurrent
   registration is safe but ordering between two registrations is unspecified.
9. **Sequences/unloading:** `unregisterType` refuses types with dependents; there is no refcounted
   "still in use" tracking.
10. **Advisory reflection check** reports per event id, once per bus instance; it is a diagnostic, not a
    contract check.

Extension points:

- **Editor inspector**: `TypeInfo.properties` + flags + `Value` already cover the scalar/vector/string
  cases an inspector needs; an inspector reads `allTypes()`/`typesInModule()` and renders per
  `PropertyType` (no Kotlin changes needed — the shape is JSON-serialisable via `toString()`/metadata).
- **Binary serialization** (P0.4, still missing): iterate `properties` where `hasFlag(PropertySerialized)`,
  using `size`/`type` for the wire format and `metadata` for versioning notes.
- **AI tool generation**: `ai/tool_registry.hpp` can derive tool schemas from `MethodInfo.signature` +
  `PropertyInfo` metadata; events are enumerated through the reflected event types.
- **Scripting**: `MethodInfo::invoker` and `PropertyInfo::setter` are the natural binding targets;
  dispatch failures already surface as `ErrorCategory::Event`/`Reflection` errors.
- **Async dispatch**: `enqueue` + `dispatchQueued` on a `JobSystem` worker with an explicit FIFO
  guarantee per thread.
- **Structured diagnostics panel**: `EventBus::diagnostics()`, `TypeRegistry::diagnostics()` and
  `Error::toJson()` compose into one JSON blob today.

---

## 15. Tests and evidence

Host suite (`./scripts/build-host-tests.sh --run`), custom `tests/test_framework.hpp`:

| File | Cases | Covers |
| --- | --- | --- |
| `tests/test_error.cpp` | 11 | creation, code validation, context/location propagation, severity→log mapping, `Result<T>`/`Result<void>`, reporting + critical tracking, log fallback, `Status`/`Expected` interop, `toString`/`toJson`, Engine init failure |
| `tests/test_event.cpp` | 23 | registration/duplicates, publish + payload, multiple subscribers, unsubscribe/RAII, lifetime during dispatch, priority ordering, queued FIFO, sync dispatch, invalid publish, handler failure/throw isolation, filtering, `once`, concurrency, shutdown, built-ins, diagnostics, reflection bridge, Engine lifecycle events |
| `tests/test_reflect.cpp` | 13 | registration/lookup, duplicates, invalid metadata, transitive bases, property metadata/access, safe queries, method invocation, conflicts, multiple modules, dependent-safe unregister, clear/diagnostics, global registry, `Value` helpers |

Results on this branch (host x86-64, gcc, `-Wall -Wextra -Wpedantic`):

- `./scripts/build-host-tests.sh --run` → **312 cases, 0 failures** (265 before this work).
- `./scripts/verify-native.sh build-verify` → configure + build + **312 cases, 0 failures** (includes the
  Android compile check; no NDK project build, no device).
- ASan+UBSan (`--sanitize=address,undefined`, `detect_leaks=1`) → 312/312, no reports.
- ThreadSanitizer (`--sanitize=thread`) → 312/312, 0 warnings (covers the concurrent publish test).
- `python3 scripts/check-gl-isolation.py`, `python3 scripts/verify-agent-policy.py`,
  `python3 scripts/agent-task.py validate` → green.

Not verified: physical Android device, arm64 emulator, Gradle/APK build (no SDK/NDK/GPU in this
session). Shader validation skipped (no `glslangValidator`).

---

## 16. Using the systems without overdoing it

Rules of thumb, so these three systems stay infrastructure instead of becoming a second architecture:

- Publish **facts at subsystem boundaries** (loaded, imported, failed, paused), not per-entity or
  per-frame state changes. High-frequency data belongs in a direct call or a component.
- Subscribe with a token you hold as a member; never capture a raw pointer you do not own.
- Return `Result<T>` from new code; report once, at the layer that can act on the failure.
- Register types and events at init, not at runtime; lookups are cheap, registration is not.
- Keep `core/error.hpp` dependency-free — if a proposed addition needs a subsystem header, it belongs in
  that subsystem, not here.
