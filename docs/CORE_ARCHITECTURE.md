# Core Architecture: Lifecycle, Modules, Events, Errors, Reflection, and Config

`docs/ARCHITECTURE.md` describes the engine's overall layers; `docs/M3_TARGET_ARCHITECTURE.md`
the milestone plan; `docs/adr/0005-core-runtime-foundation.md` the Runtime/Arena/JobSystem/Profiler
contracts; `docs/MODULE_REGISTRY.md` the module dependency contract; and
`docs/REFLECTION_AND_CONFIG.md` the reflection/config schema and persistence details.

This document describes the integrated core architecture across PRs #8–#11 on
`arena/a158c979-burhan-engine`.

| System | Header / Files | Owner in `Engine` |
| --- | --- | --- |
| Lifecycle & Admission | `runtime/engine_lifecycle.hpp`, `editor_bridge/engine_handle_registry.hpp` | `Engine::lifecycle()`, `Engine::appState()` |
| Module Host & Graph | `module/module_registry.hpp`, `module/module_graph.hpp`, `module/module_host.hpp` | `Engine::moduleHost()` |
| Centralized Errors | `core/error.hpp`, `core/error.cpp` | `Engine::errorReporter()` |
| Event / Message Bus | `core/event.hpp`, `core/event.cpp` | `Engine::eventBus()` |
| Runtime Reflection | `core/reflect.hpp`, `core/reflect.cpp`, `scene/scene_reflection.*` | `Engine::typeRegistry()` |
| Runtime Configuration | `core/config.hpp`, `core/config.cpp`, `core/config_reflect.*` | `Engine::configRegistry()` |

---

## 1. Acyclic Dependency Layering

```
core/result.hpp, core/log.hpp, core/json.hpp, platform/file_system.hpp
  └── core/error.hpp (depends ONLY on core/result.hpp + core/log.hpp)
        ├── core/reflect.hpp   (burhan::reflect::TypeRegistry; no RTTI)
        ├── core/config.hpp    (burhan::config::ConfigRegistry; FileSystem persistence)
        ├── core/event.hpp     (burhan::EventBus; forward-declares reflect::TypeRegistry)
        └── module/*           (ModuleRegistry, ModuleGraph, ModuleHost)
              └── bridges: core/config_reflect.hpp, scene/scene_reflection.hpp,
                           runtime/engine_lifecycle.hpp, editor_bridge/engine_handle_registry.hpp
                    └── runtime/engine.{hpp,cpp} (owns & wires all core systems)
```

No circular header or runtime dependencies exist. Each subsystem is independently usable and
tested in isolation (`test_error.cpp`, `test_event.cpp`, `test_module.cpp`, `test_reflect.cpp`,
`test_config.cpp`, `test_core.cpp`) as well as integrated through `Engine` (`test_native_bridge.cpp`).

---

## 2. Unified Lifecycle & Module Initialization

`EngineLifecycle` (`runtime/engine_lifecycle.hpp`) provides an 8-state explicit FSM
(`Uninitialized`, `Initializing`, `Initialized`, `Running`, `Paused`, `Stopping`, `Stopped`,
`Failed`) and `AppLifecycle` (`Foreground`, `Background`).

`ModuleHost` (`module/module_host.hpp`) is the **sole** dependency-ordered initialization and
teardown mechanism in `Engine` (the `InitGraph` prototype from PR #8 was unified into
`ModuleHost`, with per-module `warnings` telemetry and `ErrorReporter*` forwarding preserved).

Built-in engine modules and explicit dependencies:

- `config` (`{}`)
- `reflection` (`{}`)
- `config_reflect` (`{"config", "reflection"}`)
- `jobs` (`{"config"}`)
- `physics` (`{"config"}`)
- `scripting` (`{"physics"}`)
- `assets` (`{"config"}`)
- `scene` (`{"assets", "scripting", "config"}`)
- `scene_reflect` (`{"reflection", "scene"}`)

Deterministic lexicographic Kahn topological sort executes:
`config -> assets -> jobs -> physics -> reflection -> config_reflect -> scripting -> scene -> scene_reflect`
and `shutdownAll()` tears down in exact reverse order (`scene_reflect -> ... -> config`).

---

## 3. Canonical Reflection (`burhan::reflect::TypeRegistry`)

`core/reflect.{hpp,cpp}` retains the zero-RTTI FNV-1a `TypeRegistry` from PR #10 and folds in
all complementary capabilities from PR #11:

- Deterministic 64-bit `TypeId` (`BURHAN_REFLECT_TYPE`), `shared_ptr<const TypeInfo>` snapshots,
  `std::shared_mutex` concurrency, `PropertyConstraints`, `ReflectedRef`/`ReflectedObject`,
  `castUp`, JSON schema/instance serialization, and `registerModule`/`unregisterModule`.
- `TypeKind::Event`, `TypeRegistry::global()` alias, `isDerivedFrom(name, name)`,
  `unregisterType(TypeId)` (refuses while derived types exist), `diagnostics()`, and
  `ErrorReporter*` reporting (`ErrorCategory::Reflection`).
- `reflectEventType(reflect::TypeRegistry&, ...)` reflects `EventBus` descriptors under
  `TypeKind::Event` and `moduleName = "events"`.

---

## 4. Runtime Configuration & Conditional Persistence

`ConfigRegistry` (`core/config.{hpp,cpp}`) preserves typed options, validators, scopes
(`EngineCore`, `Project`, `User`, `Platform`, `Developer`), mutability (`StartupOnly`, `Runtime`,
`ReadOnly`), deadlock-free listeners, v1->v2 JSON migration, 12-subsystem defaults, and
`ConfigReflectionBinding`.

Integration enhancements:

- `setErrorReporter(ErrorReporter*)` forwards validation/mutability/load rejections as
  `ErrorCategory::Configuration` diagnostics.
- `hasDirtyUserScope()` / `clearDirtyUserScope()` tracks mutations affecting `ConfigScope::User`
  settings so `"config"` module shutdown persists `config/user.cfg.json` **only when modified**,
  preventing spurious writes to project files during clean sessions.
- `configRegistry_.lockStartup()` runs after `ModuleHost::initializeAll()` succeeds and unlocks on
  shutdown/rollback so `Stopped -> initialize()` recovery works cleanly.

---

## 5. Events & Centralized Errors

- `ErrorReporter` (`core/error.{hpp,cpp}`) reports structured `Error`s across `ErrorCode`,
  `ErrorCategory`, and `Severity`, with `Result<T>`/`Result<void>` and `Status`/`Expected<T>`
  adapters.
- `EventBus` (`core/event.{hpp,cpp}`) supports priority-ordered synchronous publish, FIFO queued
  dispatch, filtering, `subscribeOnce`, RAII `Subscription`, exception isolation, and advisory
  unreflected-event warnings.
- `Engine::shutdown()` publishes `EngineShutdownEvent` and drains the queue via `clearQueue()`
  without calling `EventBus::shutdown()`, allowing `Stopped -> initialize()` recovery on the same
  `Engine` instance. (Standalone `EventBus::shutdown()` remains terminal for standalone callers.)

---

## 6. PR #8–#11 Integration Traceability

| Source | Component / Capability | Disposition | Notes |
| --- | --- | --- | --- |
| Base `08b67a4` | BART GPU timing (`EXT_disjoint_timer_query`) & Android thermal governor | **Preserved** | Intact in `rhi/gpu_timing.hpp`, `platform/android_thermal.hpp`, `rendering/bart*`, `Engine::renderFrame()` / `statsJson()` |
| PR #8 | `EngineLifecycle` (8-state FSM), `AppLifecycle`, `OperationGate` | **Integrated** | `runtime/engine_lifecycle.hpp` & `Engine` |
| PR #8 | `HandleRegistry<EngineContext>`, `jni_bridge.cpp`, `native_bridge.cpp`, `editor_session.cpp`, `EditorActivity.kt`, `EditorViewModel.kt` | **Integrated** | ViewModel lifecycle ownership, ID-based JNI handles, `appLifecycle` command |
| PR #8 | `InitGraph` / `InitStage` / `InitReport` | **Replaced** | Unified into `ModuleHost` (`module/module_host.hpp`), preserving per-module `warnings` telemetry |
| PR #9 | `ModuleRegistry`, `ModuleGraph`, `ModuleHost` | **Integrated** | Canonical module init/rollback/teardown in `Engine`, enhanced with `warnings` + `ErrorReporter*` |
| PR #10 | `burhan::reflect::TypeRegistry`, `scene_reflection` | **Integrated** | Selected as canonical reflection system |
| PR #10 | `ConfigRegistry`, `ConfigReflectionBinding`, 12-subsystem defaults | **Integrated** | Enhanced with `ErrorReporter*` and dirty `User`-scope persistence on shutdown |
| PR #11 | `core/error.{hpp,cpp}`, `core/event.{hpp,cpp}`, `Engine` hooks | **Integrated** | `event.*` adapted to `burhan::reflect::TypeRegistry`; `clearQueue()` on `Engine::shutdown()` |
| PR #11 | Competing `burhan::TypeRegistry` (`core/reflect.{hpp,cpp}`) | **Replaced** | Unique capabilities (`ErrorReporter*`, `TypeKind::Event`, `diagnostics()`, `isDerivedFrom(name, name)`, `global()`) merged into canonical `burhan::reflect::TypeRegistry` |
