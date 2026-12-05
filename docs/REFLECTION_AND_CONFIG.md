# Reflection & Runtime Configuration Architecture

This document describes the C++20 runtime reflection system (`burhan::reflect`), the runtime configuration system (`burhan::config`), their decoupled integration bridge (`ConfigReflectionBinding`), and how both plug into `burhan::Engine` without introducing a competing module registry or replacing the existing engine lifecycle.

---

## 1. Reflection / Type Registry (`core/reflect.{hpp,cpp}`)

### Design & Constraints
- **Zero-RTTI, C++20 native implementation**: Does not depend on `<typeinfo>`, `dynamic_cast`, or external third-party reflection libraries (such as `rttr` or `entt::meta`).
- **Deterministic 64-bit `TypeId`**: FNV-1a 64-bit hash over canonical type names (`TypeTraits<T>::name` via `BURHAN_REFLECT_TYPE(CppType, CanonicalName)`).
- **Safe type-erased access**:
  - `ReflectedRef` / `ConstReflectedRef` carry `(void* / const void*, TypeId)` and validate type matching before every property/method/cast operation.
  - `ReflectedObject` provides RAII `std::shared_ptr<void>` ownership for dynamically constructed reflected instances.
  - Member properties are accessed exclusively through typed member-pointer lambdas (`MemberT OwnerT::*`) — never raw byte-offset arithmetic on non-POD types.
- **Inheritance & Safe Casting**:
  - `TypeBuilder<T>::base<Base>()` records `BaseRelation` with `upcast` / `constUpcast` function pointers.
  - `TypeRegistry::isDerivedFrom`, `upcast`, and `ReflectedRef::as<T>` walk base graphs safely with cycle detection (`validateRegistry()` rejects cyclic inheritance, invalid type IDs, duplicate properties/methods, and unresolved property/base types).
- **Thread safety & hot-path discipline**:
  - `TypeRegistry` uses `std::shared_mutex` and stores immutable `std::shared_ptr<const TypeInfo>` snapshots so lookups return stable handles without holding locks across callers.
  - Render and simulation hot loops do not invoke dynamic reflection lookups.

### Module Registration & Extensibility
Subsystems register their own types explicitly via `registerModule(moduleName, callback)` and can cleanly tear them down with `unregisterModule(moduleName)`:
- Duplicate `TypeId`, duplicate canonical `name`, and colliding `moduleName` registrations are detected and rejected with explicit `Status` errors.
- `core`: primitives (`bool`, `int32_t`, `int64_t`, `uint32_t`, `uint64_t`, `float`, `double`, `std::string`) and GLM types (`glm::vec2`, `glm::vec3`, `glm::vec4`, `glm::quat`) via `registerCoreReflectionTypes`.
- `scene`: `Transform`, `LightType`, `BodyType`, `ColliderShape`, `TextureRole`, `PbrMaterial`, `TransformComponent`, `MeshComponent`, `CameraComponent`, `LightComponent`, `ColliderComponent`, `RigidBodyComponent`, `ScriptComponent`, `SceneEnvironment` via `scene::registerSceneReflectionTypes` (`scene/scene_reflection.{hpp,cpp}`). Existing `scene/serializer.{hpp,cpp}` and `scene/entity.{hpp,cpp}` remain untouched.

---

## 2. Runtime Configuration System (`core/config.{hpp,cpp}`)

### Design & Capabilities
- **Typed values**: `ConfigValue` (`Bool`, `Int`, `Float`, `String`, `Vec3`, `Enum`) with strict type checking and JSON conversion (`nlohmann::json`).
- **Metadata, Scopes, and Mutability**:
  - `ConfigMutability`:
    - `StartupOnly`: mutable before `ConfigRegistry::lockStartup()`, blocked with an explicit error once `Engine` is initialized/running.
    - `Runtime`: mutable at any time when validated.
    - `ReadOnly`: never mutable via `set*` or file import.
  - `ConfigScope`: `EngineCore`, `Project`, `User`, `Platform`, `Developer`.
- **Validation**: `ConfigValidator` supports numeric min/max bounds (`range`), power-of-two checks (`powerOfTwo`), allowed string/enum/int sets (`oneOfStrings`, `oneOfInts`), non-empty string length limits (`nonEmptyString`), and custom predicates. Invalid registrations and out-of-range/wrong-type updates are rejected without mutating stored values.
- **Thread-safe & Deadlock-free Notifications**:
  - `ConfigRegistry` guards state with `std::shared_mutex`.
  - Listeners (`addListener`, `addKeyListener`, `removeListener`) are collected under lock and invoked **after** releasing `mutex_`, allowing listeners to read/write other keys without deadlocking.
- **Persistence, Versioning, and Migration**:
  - JSON envelope: `{"format": "burhan.config", "version": 2, "scope": "...", "values": {...}}`.
  - Rejects foreign format markers and versions newer than `kFormatVersion` (`2`).
  - Built-in `v1 -> v2` schema migration (`renderer.shadowsEnabled` -> `renderer.shadows.enabled`, `renderer.bloomEnabled` -> `renderer.bloom.enabled`, `renderer.fxaaEnabled` -> `renderer.fxaa.enabled`, `renderer.ssaoEnabled` -> `renderer.ssao.enabled`, `render.shadowMapSize` -> `renderer.shadowMapSize`) plus per-entry `deprecatedAliases`.
  - `loadOrKeepDefaults` handles missing or malformed files safely by retaining registered defaults and emitting diagnostic warnings/errors.

### Default Subsystem Namespaces
`registerEngineDefaultConfig` populates safe defaults across 12 target namespaces:
`core.*`, `memory.*`, `jobs.*`, `renderer.*`, `rhi.*`, `assets.*`, `scene.*`, `physics.*`, `audio.*`, `input.*`, `editor.*`, `bart.*`.

---

## 3. Decoupled Reflection & Config Integration (`core/config_reflect.{hpp,cpp}`)

`TypeRegistry` and `ConfigRegistry` have **zero compile-time dependency on each other** (`core/reflect.hpp` and `core/config.hpp` are independently usable).

`ConfigReflectionBinding` bridges them optionally:
- Registers config enums (`ConfigValueType`, `ConfigMutability`, `ConfigScope`) and one reflected `TypeKind::Config` descriptor type (`burhan::config::<category>`) per config category under module `"config"`.
- Property getters/setters capture a `std::weak_ptr<State>` lifetime guard and route through `ConfigRegistry::get` / `ConfigRegistry::set` — so `ConfigValidator`, `StartupOnly` locking, `ReadOnly` protection, and change listeners are always enforced, and stale reflected accesses fail safely after `unbind()` or destruction.
- `buildConfigInspectorJson(config, &types)` produces an editor/AI-inspectable schema containing keys, values, defaults, scopes, mutability (`startupLocked`), constraints, and reflected type names.
- `syncReflectedStructFromConfig` / `validateConfigWithProperty` allow reflected structs (e.g., `SceneEnvironment`) to pull/validate against config keys without hard-coding subsystem couplings.

---

## 4. `Engine` Lifecycle Integration (`runtime/engine.{hpp,cpp}`)

`Engine::initialize` integrates both systems cleanly into the existing startup sequence without altering the public JNI or `EditorSession` initialization contracts:
1. Register default configuration options (`registerEngineDefaultConfig(configRegistry_)`).
2. Load layered optional config files from `FileSystem` if present (`config/platform.cfg.json` -> `config/project.cfg.json` -> `config/user.cfg.json`); missing files leave safe defaults intact and perform no disk writes during initialization.
3. Apply `core.logLevel` and initial renderer settings (`applyConfigToRenderer()`).
4. Lock `StartupOnly` config options (`configRegistry_.lockStartup()`).
5. Register reflection modules in deterministic dependency order:
   - `"core"` (`reflect::registerCoreReflectionTypes`)
   - `"scene"` (`scene::registerSceneReflectionTypes`)
   - `"config"` (`configReflection_.bind(configRegistry_, typeRegistry_)`)
6. Register a live `configListener_` for `"core.logLevel"` and `"renderer.*"` keys so runtime config updates propagate immediately to `Log::setMinLevel` and `Renderer::setConfig`.
7. On `Engine::shutdown()`: unregisters the config listener, unbinds `configReflection_`, unlocks `StartupOnly` state, and clears `typeRegistry_` cleanly in reverse order.

---

## 5. Parallel Session Coordination Notes

- **No competing module registry or lifecycle manager**: Registration uses `TypeRegistry::registerModule` / `unregisterModule` and hooks into the existing `Engine::initialize` / `Engine::shutdown` methods without introducing a second module registry or lifecycle state machine.
- **Coordination with PR #9 (`arena/58330837-burhan-engine`, `module/module_host.hpp`) and the Engine Lifecycle session**:
  - PR #9 introduces `ModuleRegistry` / `ModuleHost` (`module/module_registry.hpp`, `module/module_graph.hpp`, `module/module_host.hpp`, `docs/MODULE_REGISTRY.md`) and intentionally leaves `Engine` untouched for the parallel Engine Initialization/Shutdown/Lifecycle session.
  - Because this branch (`arena/a158c979-burhan-engine`) does not duplicate `ModuleHost`, our `Engine::initialize` / `Engine::shutdown` hooks act as an isolated, minimal integration point that can be lifted directly into `ModuleHost` modules when the lifecycle session lands:
    1. `config` module (no dependencies): registers default options, loads optional `config/{platform,project,user}.cfg.json`, applies `core.logLevel`, and locks `StartupOnly` keys once startup phase completes.
    2. `reflection` / `core` module (no dependencies): initializes `TypeRegistry` and registers `core` primitive/GLM types.
    3. `scene` module (depends on `reflection`): invokes `scene::registerSceneReflectionTypes`.
    4. `config_reflect` module (depends on `config`, `reflection`): binds `ConfigReflectionBinding`.
  - File overlap with PR #9 is limited to `app/src/main/cpp/tests/CMakeLists.txt` (appending test filenames).
- **Adapters for future/parallel subsystems**: Subsystems such as `memory`, `jobs`, `rhi`, `assets`, `physics`, `audio`, `input`, `editor`, and `bart` already have config namespaces registered in `ConfigRegistry`. Parallel sessions owning those subsystems can:
  - Read `engine.config()` at their own init stage (or subscribe via `addKeyListener`) without modifying `core/config.*`.
  - Register their own types under an isolated module name via `engine.typeRegistry().registerModule("physics", ...)` without touching `core/reflect.*` or `scene/scene_reflection.*`.
- **Protected-path note**: Per `docs/agents/protected-paths.txt`, adding headers matching `app/src/main/cpp/core/*.hpp` (`reflect.hpp`, `config.hpp`, `config_reflect.hpp`) and wiring sources in `app/src/main/cpp/CMakeLists.txt` and `app/src/main/cpp/tests/CMakeLists.txt` is explicitly surfaced for owner/PR review.

---

## 6. Verification Scope & Environment Boundaries

- **Verified locally (host Linux `g++ 12.2.0`, C++20)**:
  - `./scripts/build-host-tests.sh --run`: 281/281 test cases passed (including new reflection, config, concurrency, and `Engine` lifecycle integration tests).
  - AddressSanitizer + LeakSanitizer + UndefinedBehaviorSanitizer (`--sanitize=address,undefined`): 281/281 passed, 0 leaks, 0 UB.
  - ThreadSanitizer (`--sanitize=thread`): 281/281 passed, 0 data races.
  - Policy & ledger checks: `scripts/check-gl-isolation.py`, `scripts/verify-agent-policy.py`, `scripts/agent-task.py validate` passed.
- **Not run locally (tools absent in container)**:
  - CMake host build (`scripts/verify-native.sh` — `cmake` / `glslangValidator` not installed).
  - ARM64 cross-compile ABI check (`scripts/verify-arm64-abi.sh` — `zig` not installed).
  - Android Gradle/NDK APK build and physical-device execution (covered by GitHub Actions CI or local Android SDK/device).
