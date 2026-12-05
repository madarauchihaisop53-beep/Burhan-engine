#include "runtime/engine.hpp"

#include "core/profile.hpp"

#include <algorithm>
#include <cmath>

#include "core/log.hpp"
#include "core/version.hpp"
#include "scene/scene_reflection.hpp"
#include "scene/serializer.hpp"

namespace burhan {
namespace {
constexpr const char* kTag = "Engine";

LogLevel parseLogLevelName(const std::string& level) {
    if (level == "trace") return LogLevel::Trace;
    if (level == "info") return LogLevel::Info;
    if (level == "warn") return LogLevel::Warn;
    if (level == "error") return LogLevel::Error;
    return LogLevel::Debug;
}

int parseSsaoQualityName(const std::string& quality) {
    if (quality == "low") return 1;
    if (quality == "medium") return 2;
    if (quality == "high") return 3;
    return 0;
}
}

Engine::Engine() : tools_(createDefaultToolRegistry()) {
    // The platform thermal source is always attached. Without NDK thermal support it reports Unknown,
    // and BART behaves as it did before P2-BART-2.2.
    renderer_.bart().setThermalProvider(&thermal_);
    registerBuiltinInitStages();
    // Core events (Task 4): the bus reports through its own error reporter (default: engine log), and
    // every built-in event type is declared to the reflection registry so tooling can enumerate it.
    errorReporter_.setHandler(&loggingHandler_);
    eventBus_.setErrorReporter(&errorReporter_);
    eventBus_.setTypeRegistry(&typeRegistry_);
    eventBus_.registerBuiltinEvents();
    for (const EventDescriptor& descriptor : eventBus_.eventTypes()) {
        const Result<void> reflected = reflectEventType(typeRegistry_, descriptor);
        if (!reflected.ok()) {
            BURHAN_WARN(kTag, "could not reflect event type " << descriptor.name << ": "
                                                              << reflected.error().toString());
        }
    }
}

Engine::~Engine() { shutdown(); }

void Engine::registerBuiltinInitStages() {
    // Registration order only breaks ties; `dependsOn` decides the real order. The resulting plan is
    // config, jobs, physics, scripting, assets, scene. Teardown runs the exact reverse: scene, assets,
    // scripting, physics, jobs, config. Each stage's teardown must tolerate a partial init (see InitGraph).
    auto add = [this](InitStage stage) {
        const Status status = initGraph_.add(std::move(stage));
        if (!status) {
            BURHAN_ERROR(kTag, "built-in init stage rejected: " << status.error);
        }
    };
    // Config and reflection come first: the worker count and the default scene path are read from
    // configuration, so every later stage depends on this one. Its teardown releases the startup lock
    // and reflection bindings, and runs last.
    add(InitStage{"config", {},
                  [this] {
                      configListener_.reset();
                      configReflection_.unbind();
                      configRegistry_.unlockStartup();

                      if (const Status s = reflect::registerCoreReflectionTypes(typeRegistry_); !s) {
                          BURHAN_WARN(kTag, "core reflection registration issue: " << s.error);
                      }
                      if (const Status s = scene::registerSceneReflectionTypes(typeRegistry_); !s) {
                          BURHAN_WARN(kTag, "scene reflection registration issue: " << s.error);
                      }
                      if (const Status s = config::registerEngineDefaultConfig(configRegistry_); !s) {
                          BURHAN_WARN(kTag, "default config registration issue: " << s.error);
                      }
                      configRegistry_.loadOrKeepDefaults(*config_.projectFiles, "config/platform.cfg.json",
                                                         config::ConfigScope::Platform);
                      configRegistry_.loadOrKeepDefaults(*config_.projectFiles, "config/project.cfg.json",
                                                         config::ConfigScope::Project);
                      configRegistry_.loadOrKeepDefaults(*config_.projectFiles, "config/user.cfg.json",
                                                         config::ConfigScope::User);

                      Logger::instance().setMinLevel(
                          parseLogLevelName(configRegistry_.getOr<std::string>("core.logLevel", "debug")));

                      if (const auto sceneSnap = configRegistry_.inspect("scene.defaultPath");
                          sceneSnap && !sceneSnap->isDefault && config_.defaultScenePath == "scene/main.bsn") {
                          config_.defaultScenePath = configRegistry_.getOr<std::string>(
                              "scene.defaultPath", config_.defaultScenePath);
                      }
                      if (const auto assetSnap = configRegistry_.inspect("assets.indexPath");
                          assetSnap && !assetSnap->isDefault && config_.assetIndexPath == "assets.index.json") {
                          config_.assetIndexPath = configRegistry_.getOr<std::string>(
                              "assets.indexPath", config_.assetIndexPath);
                      }

                      if (const Status s = configReflection_.bind(configRegistry_, typeRegistry_); !s) {
                          BURHAN_WARN(kTag, "config reflection binding issue: " << s.error);
                      }
                      if (const Status s = typeRegistry_.validateRegistry(); !s) {
                          BURHAN_WARN(kTag, "reflection registry validation issue: " << s.error);
                      }
                      configRegistry_.lockStartup();

                      configListener_ = config::ConfigRegistry::ScopedListener(
                          &configRegistry_,
                          configRegistry_.addListener([this](const config::ConfigChangeEvent& event) {
                              if (event.key == "core.logLevel") {
                                  if (auto lvl = event.newValue.asString()) {
                                      Logger::instance().setMinLevel(parseLogLevelName(*lvl));
                                  }
                              } else if (graphicsReady_ &&
                                         (event.category == "renderer" || event.category == "bart" ||
                                          event.category == "editor")) {
                                  applyConfigToRenderer();
                              }
                          }));
                      return Status::success();
                  },
                  [this] {
                      configListener_.reset();
                      configReflection_.unbind();
                      configRegistry_.unlockStartup();
                  }});
    add(InitStage{"jobs", {"config"},
                  [this] {
                      // Worker pool, created with the engine so every later subsystem can borrow it.
                      // jobs.workerCount comes from configuration (0 = automatic).
                      if (!jobs_) {
                          const uint32_t workers = static_cast<uint32_t>(
                              std::max<int64_t>(0, configRegistry_.getOr<int64_t>("jobs.workerCount", 0)));
                          jobs_ = std::make_unique<JobSystem>(workers);
                      }
                      return Status::success();
                  },
                  [this] {
                      // Workers are joined only after every stage that might use them is torn down.
                      jobs_.reset();
                  }});
    add(InitStage{"physics", {}, [] { return Status::success(); }, [this] { physics_.clear(); }});
    add(InitStage{"scripting", {"physics"},
                  [this] {
                      scripts_.setFileSystem(config_.projectFiles);
                      scripts_.setPhysics(&physics_);
                      std::string luaError;
                      if (!scripts_.initialize(&luaError)) {
                          // Scripting is optional: the editor works without Lua, so this is a warning.
                          BURHAN_ERROR(kTag, "scripting unavailable: " << luaError);
                          initGraph_.warn("scripting unavailable: " + luaError);
                      }
                      config_.projectFiles->createDirectories(config_.scriptsDirectory);
                      return Status::success();
                  },
                  [this] { scripts_.shutdown(); }});
    add(InitStage{"assets", {},
                  [this] {
                      assets_.setFileSystem(config_.projectFiles);
                      // Built-in meshes keep stable ids, and re-registering one is a no-op.
                      for (const char* name : {"cube", "sphere", "plane", "cylinder"}) {
                          assets_.registerBuiltinMesh(name);
                      }
                      // Restore the project asset index when present. The index stores ids and paths,
                      // not geometry, so the model data is re-parsed here.
                      const Status indexStatus = assets_.loadIndex(config_.assetIndexPath);
                      if (!indexStatus) {
                          BURHAN_DEBUG(kTag, "no asset index yet (" << indexStatus.error << ")");
                      } else {
                          assets_.restoreModelData();
                      }
                      return Status::success();
                  },
                  {}});  // GPU resources are released by shutdownGraphics(), not here
    add(InitStage{"scene", {"assets", "scripting"},
                  [this] {
                      if (!config_.projectFiles->exists(config_.defaultScenePath)) {
                          createStarterScene();
                          const Status saved = saveScene();
                          if (!saved) {
                              BURHAN_WARN(kTag, "could not write starter scene: " << saved.error);
                              initGraph_.warn("could not write starter scene: " + saved.error);
                          }
                          saveAssetIndex();
                      } else {
                          const Status loaded = loadScene();
                          if (!loaded) {
                              BURHAN_WARN(kTag, ": falling back to starter scene (" << loaded.error << ")");
                              initGraph_.warn("falling back to starter scene: " + loaded.error);
                              scene_.clear();
                              createStarterScene();
                          }
                      }
                      return Status::success();
                  },
                  {}});
}

Status Engine::registerInitStage(InitStage stage) {
    if (lifecycle_.state() != EngineState::Uninitialized && lifecycle_.state() != EngineState::Stopped) {
        lifecycle_.noteRejectedOperation();
        return Status::failure(std::string("init stages can only be registered while the engine is "
                                           "Uninitialized or Stopped (state: ") +
                               engineStateName(lifecycle_.state()) + ")");
    }
    return initGraph_.add(std::move(stage));
}

Status Engine::initialize(const EngineConfig& config) {
    const EngineState state = lifecycle_.state();
    if (state == EngineState::Initialized || state == EngineState::Running || state == EngineState::Paused) {
        // Duplicate init. Refusing it keeps unsaved in-memory edits; a silent re-init would reload the
        // scene from disk and discard them.
        lifecycle_.noteRejectedOperation();
        return Status::failure("engine already initialized");
    }
    if (state == EngineState::Failed) {
        lifecycle_.noteRejectedOperation();
        return Status::failure("engine is Failed; call shutdown() before initialize()");
    }
    if (state != EngineState::Uninitialized && state != EngineState::Stopped) {
        lifecycle_.noteRejectedOperation();
        return Status::failure(std::string("engine cannot initialize while ") + engineStateName(state));
    }
    // Precondition checks happen before any state change, so a bad config leaves the engine untouched.
    if (config.projectFiles == nullptr) {
        // Critical: nothing downstream can work without a writable project filesystem. Reported through
        // the error layer so callers and the lifecycle can react to errorReporter().hasCritical().
        const Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Lifecycle,
                                              Severity::Critical,
                                              "engine requires a writable project filesystem", kTag)
                                .withContext("Engine::initialize");
        errorReporter_.report(error);
        return toStatus(error);
    }
    const Status planned = initGraph_.plan(nullptr);
    if (!planned) {
        return Status::failure("invalid engine init graph: " + planned.error);
    }
    config_ = config;
    const Status began = lifecycle_.transition(EngineState::Initializing);
    if (!began) {
        return began;
    }
    const InitReport report = initGraph_.run();
    if (!report.ok) {
        // The graph has already torn down every stage it started, so only the state needs recording.
        lifecycle_.fail(report.error);
        BURHAN_ERROR(kTag, "engine initialisation failed and was rolled back: " << report.error);
        return Status::failure(report.error);
    }
    lifecycle_.transition(EngineState::Initialized);
    BURHAN_INFO(kTag, "engine initialised with " << scene_.entityCount() << " entities");
    EngineInitializedEvent initializedEvent;
    initializedEvent.engineVersion = kEngineVersion;
    eventBus_.publish(initializedEvent);
    return Status::success();
}

Status Engine::initializeGraphics(const GlApi& gl) {
    if (!lifecycle_.live()) {
        lifecycle_.noteRejectedOperation();
        return Status::failure(std::string("engine not initialized (state: ") +
                               engineStateName(lifecycle_.state()) + ")");
    }
    // A surface created again without a surface destroy releases the previous GPU state first, so no
    // asset or renderer resource is left referring to the old device (and its timer ring).
    shutdownGraphics();
    glApi_ = gl;
    ShaderSourceProvider provider;
    FileSystem* assetFiles = config_.assetFiles;
    const std::string shaderDir = config_.shaderDirectory;
    provider.load = [assetFiles, shaderDir](const std::string& name, std::string* out) {
        if (assetFiles == nullptr) {
            return false;
        }
        return assetFiles->readText(FileSystem::join(shaderDir, name), out);
    };
    std::string error;
    if (!renderer_.initialize(gl, provider, &error)) {
        BURHAN_ERROR(kTag, "renderer initialisation failed: " << error);
        return Status::failure(error);
    }
    renderer_.setTextureLookup(
        [this](AssetId id, TextureRole role) { return assets_.texture(renderer_.device(), id, role, nullptr); });
    // Real LOD provider: BART asks for a lower-detail mesh only when perception says the authored
    // geometry cannot be resolved. AssetDatabase generates and caches the actual reduced mesh.
    renderer_.setLodProvider([this](const DrawItem& item, int lod) -> const GpuMesh* {
        if (item.entity == 0) {
            return nullptr;
        }
        const Entity* entity = scene_.find(item.entity);
        if (entity == nullptr || !entity->hasMesh()) {
            return nullptr;
        }
        return assets_.meshLod(renderer_.device(), entity->mesh->meshAsset, lod, nullptr, nullptr);
    });
    const rhi::Capabilities& caps = renderer_.device().capabilities();
    hardwareProfile_.renderer = caps.renderer;
    hardwareProfile_.vendor = caps.vendor;
    hardwareProfile_.maxTextureSize = caps.maxTextureSize;
    hardwareProfile_.maxTextureUnits = caps.maxTextureUnits;
    hardwareProfile_.maxSamples = caps.maxSamples;
    hardwareProfile_.hdrColor = caps.hdrColor;
    hardwareProfile_.depthTextures = caps.depthTextures;
    hardwareProfile_.instancing = caps.instancing;
    hardwareProfile_.cpuCores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    capabilityTier_ = bart::classify(hardwareProfile_);
    BURHAN_INFO(kTag, std::string("BART capability tier: ") + bart::tierName(capabilityTier_));
    renderer_.setViewport(camera_.viewportWidth(), camera_.viewportHeight());
    applyConfigToRenderer();
    syncRenderSettings();
    graphicsReady_ = true;
    return Status::success();
}

void Engine::shutdownGraphics() {
    if (graphicsReady_) {
        assets_.releaseGpuResources(glApi_);
        renderer_.shutdown();
        graphicsReady_ = false;
    }
}

void Engine::shutdown() {
    const EngineState state = lifecycle_.state();
    if (state == EngineState::Uninitialized || state == EngineState::Stopped ||
        state == EngineState::Stopping) {
        return;  // idempotent: nothing to release, or teardown is already running
    }
    if (state == EngineState::Initializing) {
        // Re-entrant shutdown from inside an init stage is not supported; refuse rather than corrupt.
        lifecycle_.noteRejectedOperation();
        BURHAN_ERROR(kTag, "shutdown() called during initialisation; ignored");
        return;
    }
    // Initialized, Running, Paused and Failed all reach Stopping. Failed is allowed here because it is
    // the recovery path: a failed engine is torn down before it can be initialised again.
    if (!lifecycle_.transition(EngineState::Stopping)) {
        return;
    }
    // Published once: a repeated shutdown returns above. Subscribers run while the engine is still intact
    // (Stopping) and must not call back into engine mutators.
    EngineShutdownEvent shutdownEvent;
    eventBus_.publish(shutdownEvent);
    // Dependents first: the play session (runtime changes discarded, editor scene restored) and the
    // GPU resources, then the init graph in reverse order.
    if (playing_) {
        endPlaySession();
    }
    runtimeScene_.reset();
    hasSnapshot_ = false;
    snapshotBytesEstimate_ = 0;
    shutdownGraphics();
    ShutdownReport report;
    report.performed = true;
    report.stagesTornDown = initGraph_.teardown();
    // Ownership is read back from the live state, not assumed.
    report.graphicsReleased = !graphicsReady_;
    report.snapshotReleased = !hasSnapshot_ && !runtimeScene_.has_value();
    report.jobsReleased = jobs_ == nullptr;
    report.scriptsReleased = !scripts_.ready();
    lastShutdownReport_ = report;
    if (!report.ownershipClean()) {
        BURHAN_ERROR(kTag, "shutdown finished with resources still held");
    }
    lifecycle_.transition(EngineState::Stopped);
    BURHAN_INFO(kTag, "engine shut down (" << report.stagesTornDown.size() << " stages torn down)");
}

void Engine::resizeViewport(int width, int height) {
    camera_.setViewport(width, height);
    renderer_.setViewport(width, height);
    renderCamera_.setViewport(width, height);
}

void Engine::syncRenderSettings() {
    const SceneEnvironment& env = scene_.environment();
    RenderSettings settings = renderer_.settings();
    settings.skyTop = env.skyTop;
    settings.skyHorizon = env.skyHorizon;
    settings.groundAlbedo = env.groundColor;
    settings.ambientIntensity = env.ambientIntensity;
    settings.exposure = env.exposure;
    settings.shadowsEnabled = env.shadowsEnabled;
    if (settings.shadowMapSize != env.shadowMapSize) {
        settings.shadowMapSize = env.shadowMapSize;
    }
    renderer_.setSettings(settings);
}

namespace {

// Rough heap footprint of a scene snapshot, for the status readout only. Entity and
// material payloads are dominated by fixed-size structs plus their strings/vectors;
// meshes and textures are referenced by AssetId and are never duplicated.
std::size_t estimateSceneBytes(const Scene& scene) {
    std::size_t bytes = 0;
    for (EntityId id : scene.allEntities()) {
        const Entity* entity = scene.find(id);
        if (entity == nullptr) {
            continue;
        }
        bytes += sizeof(Entity) + entity->name.size();
        bytes += entity->children.size() * sizeof(EntityId);
        if (entity->script.has_value()) {
            bytes += entity->script->scriptPath.size();
        }
    }
    bytes += scene.materials().size() * sizeof(PbrMaterial);
    return bytes;
}

}  // namespace

Status Engine::play() {
    if (!lifecycle_.live()) {
        lifecycle_.noteRejectedOperation();
        return Status::failure(std::string("engine not initialized (state: ") +
                               engineStateName(lifecycle_.state()) + ")");
    }
    if (playing_) {
        return Status::failure("already in play mode");
    }
    if (hasSnapshot_) {
        // Defensive: a stale snapshot means a previous session never stopped.
        return Status::failure("play mode state is inconsistent; stop first");
    }
    const Status entered = lifecycle_.transition(EngineState::Running);
    if (!entered) {
        return entered;
    }
    const double startMs = monotonicSeconds();
    // Value copy of the same Scene type: bit-exact transforms, ids, hierarchy, materials,
    // environment and selection. No serialisation, no asset duplication.
    runtimeScene_.emplace(scene_);
    snapshotBytesEstimate_ = estimateSceneBytes(scene_);
    hasSnapshot_ = true;
    playing_ = true;
    paused_ = false;
    playTime_ = 0.0;
    skipSimulationFrames_ = 1;
    scripts_.clearErrors();
    scripts_.resetInstances(scene_);
    physics_.syncFromScene(scene_);
    applyPoseFromSceneCamera();
    playStartCostMs_ = (monotonicSeconds() - startMs) * 1000.0;
    BURHAN_INFO(kTag, "play mode started (" << scene_.entityCount() << " entities, snapshot ~"
                                            << snapshotBytesEstimate_ << " bytes, "
                                            << playStartCostMs_ << " ms)");
    return Status::success();
}

Status Engine::pause(bool paused) {
    if (!playing_) {
        return Status::failure("not in play mode");
    }
    if (paused_ == paused) {
        return Status::success();  // idempotent: repeated presses cannot wedge the mode
    }
    const Status moved = lifecycle_.transition(paused ? EngineState::Paused : EngineState::Running);
    if (!moved) {
        return moved;
    }
    paused_ = paused;
    if (!paused_) {
        // Resuming: burn one frame with dt = 0 so a clamped delta is never spent at once.
        skipSimulationFrames_ = 1;
    }
    BURHAN_INFO(kTag, std::string(paused ? "play mode paused" : "play mode resumed"));
    if (paused) {
        ApplicationPausedEvent pausedEvent;
        eventBus_.publish(pausedEvent);
    } else {
        ApplicationResumedEvent resumedEvent;
        eventBus_.publish(resumedEvent);
    }
    return Status::success();
}

Status Engine::resume() {
    if (!playing_) {
        return Status::failure("not in play mode");
    }
    if (!paused_) {
        return Status::failure("not paused");
    }
    return pause(false);
}

Status Engine::stop() {
    if (!playing_) {
        return Status::failure("not in play mode");
    }
    const Status stopping = lifecycle_.transition(EngineState::Stopping);
    if (!stopping) {
        return stopping;
    }
    // Tears the runtime down first (scripts and physics) and then restores the snapshot in one move.
    const bool restored = endPlaySession();
    lifecycle_.transition(EngineState::Initialized);
    if (!restored) {
        BURHAN_ERROR(kTag, "stop without a runtime snapshot; runtime changes were discarded");
        return Status::failure("no runtime snapshot to restore");
    }
    BURHAN_INFO(kTag, "play mode stopped; editor scene restored (" << scene_.entityCount() << " entities)");
    return Status::success();
}

bool Engine::endPlaySession() {
    // Scripts lose their instances and physics loses its bodies before the scene is replaced, so
    // nothing keeps a pointer into a moved scene.
    scripts_.resetInstances(scene_);
    physics_.clear();
    playing_ = false;
    paused_ = false;
    skipSimulationFrames_ = 0;
    camera_.clearPoseOverride();
    playTime_ = 0.0;
    autoPausedByApp_ = false;
    if (!runtimeScene_.has_value()) {
        snapshotBytesEstimate_ = 0;
        hasSnapshot_ = false;
        updateRenderCamera();
        return false;
    }
    // Move-assign: the restore cannot fail, and the live scene is never left half-written.
    scene_ = std::move(*runtimeScene_);
    runtimeScene_.reset();
    hasSnapshot_ = false;
    snapshotBytesEstimate_ = 0;
    syncRenderSettings();
    updateRenderCamera();
    return true;
}

Status Engine::setAppState(AppState state) {
    if (!app_.set(state)) {
        return Status::success();  // repeated event: nothing to do
    }
    if (state == AppState::Background) {
        // Only a running session is paused. A session the user already paused stays as it is.
        if (lifecycle_.state() == EngineState::Running) {
            const Status paused = pause(true);
            if (!paused) {
                return paused;
            }
            autoPausedByApp_ = true;
            BURHAN_INFO(kTag, "app backgrounded: play session paused");
        }
        return Status::success();
    }
    if (autoPausedByApp_) {
        autoPausedByApp_ = false;
        if (lifecycle_.state() == EngineState::Paused) {
            BURHAN_INFO(kTag, "app foregrounded: play session resumed");
            return resume();
        }
    }
    return Status::success();
}

Status Engine::failRuntime(std::string reason) {
    if (!lifecycle_.live()) {
        lifecycle_.noteRejectedOperation();
        return Status::failure(std::string("runtime fault reported while engine is ") +
                               engineStateName(lifecycle_.state()));
    }
    if (playing_) {
        // Discard the runtime changes so the editor scene the user last saw is what remains.
        endPlaySession();
    }
    BURHAN_ERROR(kTag, "engine failed: " << reason);
    return lifecycle_.fail(std::move(reason));
}

Json Engine::lifecycleJson() const {
    const InitReport& report = initGraph_.lastReport();
    Json stages = Json::array();
    for (const StageResult& stage : report.stages) {
        Json entry{{"name", stage.name}, {"outcome", stageOutcomeName(stage.outcome)}};
        if (!stage.warnings.empty()) {
            Json warnings = Json::array();
            for (const std::string& warning : stage.warnings) {
                warnings.push_back(warning);
            }
            entry["warnings"] = warnings;
        }
        stages.push_back(entry);
    }
    Json rolledBack = Json::array();
    for (const std::string& name : report.rolledBack) {
        rolledBack.push_back(name);
    }
    Json torn = Json::array();
    for (const std::string& name : lastShutdownReport_.stagesTornDown) {
        torn.push_back(name);
    }
    return Json{{"state", engineStateName(lifecycle_.state())},
                {"app", appStateName(app_.state())},
                {"transitions", lifecycle_.transitions()},
                {"rejectedTransitions", lifecycle_.rejectedTransitions()},
                {"rejectedOperations", lifecycle_.rejectedOperations()},
                {"lastFailure", lifecycle_.lastFailure()},
                {"autoPausedByApp", autoPausedByApp_},
                {"init", Json{{"ok", report.ok},
                              {"failedStage", report.failedStage},
                              {"stages", stages},
                              {"rolledBack", rolledBack}}},
                {"shutdown", Json{{"performed", lastShutdownReport_.performed},
                                  {"ownershipClean", lastShutdownReport_.ownershipClean()},
                                  {"stagesTornDown", torn}}}};
}

void Engine::applyPoseFromSceneCamera() {
    const EntityId cameraEntity = scene_.primaryCamera();
    if (cameraEntity == kInvalidEntity) {
        BURHAN_WARN(kTag, "play mode: scene has no camera, using editor camera");
        camera_.clearPoseOverride();
        return;
    }
    const Entity* entity = scene_.find(cameraEntity);
    const glm::mat4 world = scene_.worldMatrix(cameraEntity);
    glm::vec3 position(world[3]);
    glm::quat rotation = glm::quat_cast(glm::mat3(world));
    float fov = 60.0f;
    float nearZ = 0.05f;
    float farZ = 500.0f;
    if (entity != nullptr && entity->camera.has_value()) {
        fov = entity->camera->fovYDegrees;
        nearZ = entity->camera->nearZ;
        farZ = entity->camera->farZ;
    }
    camera_.setPoseOverride(position, rotation, fov, nearZ, farZ);
}

void Engine::update(double deltaSeconds) {
    BURHAN_PROFILE("sim");
    timer_.tick();
    if (!lifecycle_.live() || !playing_ || paused_) {
        return;
    }
    // Guard against negative/NaN deltas and against a long stall (backgrounding, a
    // debugger pause, a slow first frame) turning into one enormous simulation step.
    double dt = deltaSeconds;
    if (!(dt > 0.0) || !std::isfinite(dt)) {
        dt = 0.0;
    }
    dt = std::min(dt, kMaxSimulationStep);
    if (skipSimulationFrames_ > 0) {
        --skipSimulationFrames_;
        dt = 0.0;
    }
    playTime_ += dt;
    if (dt > 0.0) {
        physics_.step(scene_, dt);
    }
    scripts_.update(scene_, dt);
    applyPoseFromSceneCamera();
}

void Engine::updateRenderCamera() {
    renderCamera_ = camera_;
    if (!playing_) {
        renderCamera_.clearPoseOverride();
    }
}

RenderStats Engine::renderFrame() {
    if (!graphicsReady()) {
        return RenderStats{};
    }
    BURHAN_PROFILE("render");
    syncRenderSettings();
    updateRenderCamera();
    renderer_.beginFrame();

    scene_.selected();
    const EntityId selected = scene_.selected();
    AABB selectionBounds;

    BURHAN_PROFILE("collect");
    frameArena_.reset();
    for (EntityId id : scene_.allEntities()) {
        const Entity* entity = scene_.find(id);
        if (entity == nullptr || !entity->enabled || !entity->hasMesh() || !entity->mesh->visible) {
            continue;
        }
        const GpuMesh* mesh = nullptr;
        if (assets_.isBuiltinMesh(entity->mesh->meshAsset)) {
            const std::string name = assets_.builtinMeshName(entity->mesh->meshAsset);
            if (name == "sphere") {
                mesh = &renderer_.sphereMesh();
            } else if (name == "plane") {
                mesh = &renderer_.planeMesh();
            } else if (name == "cylinder") {
                mesh = &renderer_.cylinderMesh();
            } else {
                mesh = &renderer_.cubeMesh();
            }
        } else {
            mesh = assets_.mesh(renderer_.device(), entity->mesh->meshAsset, nullptr);
        }
        if (mesh == nullptr) {
            continue;
        }
        DrawItem item;
        item.entity = id;
        item.mesh = mesh;
        item.model = scene_.worldMatrix(id);
        item.material = scene_.material(entity->mesh->materialAsset);
        item.castShadow = entity->mesh->castShadow;
        item.selected = id == selected;
        item.importance = id == selected ? 1.0f : 0.5f;
        renderer_.submit(item);
        if (id == selected) {
            const AABB local = mesh->bounds();
            selectionBounds = transformAABB(local, item.model);
        }
    }

    renderer_.setSelectionBounds(selectionBounds);

    DirectionalLight sun = scene_.environment().sun;
    // Lights are staged in the frame arena instead of a fresh std::vector each frame.
    const size_t maxLights = static_cast<size_t>(renderer_.settings().maxPointLights);
    PointLight* pointLights = frameArena_.allocateArray<PointLight>(maxLights);
    size_t lightCount = 0;
    for (EntityId id : scene_.lightEntities()) {
        const Entity* entity = scene_.find(id);
        if (entity == nullptr || !entity->hasLight()) {
            continue;
        }
        if (entity->light->type == LightType::Directional) {
            const glm::mat4 world = scene_.worldMatrix(id);
            const glm::quat rotation = glm::quat_cast(glm::mat3(world));
            sun.direction = glm::normalize(rotation * glm::vec3(0.0f, 0.0f, -1.0f));
            sun.color = entity->light->color;
            sun.intensity = entity->light->intensity;
            sun.castShadow = entity->light->castShadow;
            continue;
        }
        if (pointLights == nullptr || lightCount >= maxLights) {
            continue;  // Arena overflow is counted; rendering continues with the lights we have.
        }
        PointLight& light = pointLights[lightCount++];
        light.position = scene_.worldPosition(id);
        light.color = entity->light->color;
        light.range = entity->light->range;
        light.intensity = entity->light->intensity;
        if (entity->light->type == LightType::Spot) {
            const glm::mat4 world = scene_.worldMatrix(id);
            const glm::quat rotation = glm::quat_cast(glm::mat3(world));
            light.direction = glm::normalize(rotation * glm::vec3(0.0f, 0.0f, -1.0f));
            light.spotAngleDegrees = entity->light->spotAngleDegrees;
            // A 20-degree soft core is a reasonable default; the serialized angle is the outer cone.
            light.spotInnerAngleDegrees = std::max(0.0f, entity->light->spotAngleDegrees - 20.0f);
        } else {
            light.direction = glm::vec3(0.0f, -1.0f, 0.0f);
            light.spotAngleDegrees = 180.0f;
            light.spotInnerAngleDegrees = 0.0f;
        }
    }

    lastLightCount_ = static_cast<int>(lightCount);
    // FrameTimer's raw delta is the measured present/vsync interval. It is supplied as such, not
    // disguised as GPU time (the GPU timer is injected separately when the platform has one).
    renderer_.bartTelemetry().presentMs = timer_.rawDeltaSeconds() * 1000.0;
    // The per-frame thermal field is only a fallback for telemetry injected without a provider. The
    // engine never writes it, and BART reads the platform provider first (see bart_impl.hpp), so it
    // stays Unknown here by design. Resetting it each frame keeps stale values from leaking through.
    renderer_.bartTelemetry().thermal = bart::ThermalState::Unknown;
    // Thermal is polled once per frame at documented rates (P2-BART-2.2). The render below reads it.
    thermal_.poll(platform::thermal::monotonicSeconds());
    lastStats_ = renderer_.render(renderCamera_, sun,
                                  std::span<const PointLight>(pointLights, lightCount), jobs_.get());
    return lastStats_;
}

Status Engine::saveScene() {
    if (config_.projectFiles == nullptr) {
        return Status::failure("no project filesystem");
    }
    if (!lifecycle_.operational()) {
        lifecycle_.noteRejectedOperation();
        return Status::failure("engine is not initialised");
    }
    const Status status = SceneSerializer::save(scene_, *config_.projectFiles, config_.defaultScenePath);
    if (status) {
        BURHAN_INFO(kTag, "scene saved to " << config_.defaultScenePath);
    }
    return status;
}

Status Engine::loadScene() {
    if (config_.projectFiles == nullptr) {
        return Status::failure("no project filesystem");
    }
    if (!lifecycle_.operational()) {
        lifecycle_.noteRejectedOperation();
        return Status::failure("engine is not initialised");
    }
    if (playing_) {
        // Replacing the scene under a live snapshot would resurrect the old scene on stop.
        return Status::failure("cannot load a scene while playing");
    }
    Scene loaded(scene_.name());
    const Status status = SceneSerializer::load(&loaded, *config_.projectFiles, config_.defaultScenePath);
    if (!status) {
        return status;
    }
    scene_ = std::move(loaded);
    undoStack_.clear();
    syncRenderSettings();
    BURHAN_INFO(kTag, "scene loaded: " << scene_.entityCount() << " entities");
    SceneLoadedEvent loadedEvent;
    loadedEvent.sceneName = scene_.name();
    loadedEvent.entityCount = scene_.entityCount();
    eventBus_.publish(loadedEvent);
    return Status::success();
}

Status Engine::saveDefaultSceneIfMissing() {
    if (config_.projectFiles == nullptr) {
        return Status::failure("no project filesystem");
    }
    if (config_.projectFiles->exists(config_.defaultScenePath)) {
        return Status::success();
    }
    createStarterScene();
    return saveScene();
}

Status Engine::saveAssetIndex() {
    if (config_.projectFiles == nullptr) {
        return Status::failure("no project filesystem");
    }
    if (!lifecycle_.operational()) {
        lifecycle_.noteRejectedOperation();
        return Status::failure("engine is not initialised");
    }
    return assets_.saveIndex(config_.assetIndexPath);
}

Status Engine::saveConfig(config::ConfigScope scope, bool includeDefaults) {
    if (config_.projectFiles == nullptr) {
        return Status::failure("no project filesystem");
    }
    std::string path = "config/project.cfg.json";
    if (scope == config::ConfigScope::User) {
        path = "config/user.cfg.json";
    } else if (scope == config::ConfigScope::Developer) {
        path = "config/developer.cfg.json";
    } else if (scope == config::ConfigScope::Platform) {
        path = "config/platform.cfg.json";
    }
    return configRegistry_.save(*config_.projectFiles, path, scope, includeDefaults);
}

void Engine::applyConfigToRenderer() {
    RenderSettings settings = renderer_.settings();
    settings.shadowCascades =
        static_cast<int>(configRegistry_.getOr<int64_t>("renderer.shadowCascades",
                                                        settings.shadowCascades));
    settings.bloomEnabled =
        configRegistry_.getOr<bool>("renderer.bloom.enabled", settings.bloomEnabled);
    settings.fxaaEnabled =
        configRegistry_.getOr<bool>("renderer.fxaa.enabled", settings.fxaaEnabled);
    settings.ssaoEnabled =
        configRegistry_.getOr<bool>("renderer.ssao.enabled", settings.ssaoEnabled);
    settings.ssaoQuality = parseSsaoQualityName(
        configRegistry_.getOr<std::string>("renderer.ssao.quality", "auto"));
    settings.msaaSamples = static_cast<int>(
        configRegistry_.getOr<int64_t>("renderer.msaaSamples", settings.msaaSamples));
    settings.frustumCulling =
        configRegistry_.getOr<bool>("renderer.frustumCulling", settings.frustumCulling);
    settings.drawGrid = configRegistry_.getOr<bool>("editor.drawGrid", settings.drawGrid);
    settings.drawAxes = configRegistry_.getOr<bool>("editor.drawAxes", settings.drawAxes);
    settings.drawSelectionBounds =
        configRegistry_.getOr<bool>("editor.drawSelectionBounds", settings.drawSelectionBounds);
    settings.bartEnabled = configRegistry_.getOr<bool>("bart.enabled", settings.bartEnabled);
    settings.bartTargetFrameMs = static_cast<float>(
        configRegistry_.getOr<double>("bart.targetFrameMs", settings.bartTargetFrameMs));
    settings.bartMinScale = static_cast<float>(
        configRegistry_.getOr<double>("bart.minScale", settings.bartMinScale));
    settings.bartMaxScale = static_cast<float>(
        configRegistry_.getOr<double>("bart.maxScale", settings.bartMaxScale));
    renderer_.setSettings(settings);
}

void Engine::createStarterScene() {
    if (playing_) {
        // Leaving play mode first restores the editor scene, which this then replaces.
        stop();
    }
    scene_.clear();
    scene_.setName("Starter Scene");
    SceneEnvironment env;
    env.sun.intensity = 3.0f;
    env.sun.castShadow = true;
    scene_.setEnvironment(env);

    // Ground
    {
        const EntityId ground = scene_.createEntity("Ground");
        Entity* entity = scene_.find(ground);
        MeshRendererComponent renderer;
        renderer.meshAsset = assets_.registerBuiltinMesh("plane");
        PbrMaterial material;
        material.name = "Ground";
        material.baseColor = glm::vec3(0.28f, 0.30f, 0.32f);
        material.roughness = 0.85f;
        renderer.materialAsset = scene_.createMaterial(material.name, material);
        entity->mesh = renderer;
        entity->transform.scale = glm::vec3(1.5f, 1.0f, 1.5f);
        RigidBodyComponent body;
        body.bodyType = BodyType::StaticBody;
        body.halfExtents = glm::vec3(15.0f, 0.05f, 15.0f);
        entity->rigidBody = body;
        entity->transform.position.y = -0.05f;
    }
    // A few starter cubes
    for (int i = 0; i < 3; ++i) {
        const EntityId cube = scene_.createEntity("Cube " + std::to_string(i + 1));
        Entity* entity = scene_.find(cube);
        MeshRendererComponent renderer;
        renderer.meshAsset = assets_.registerBuiltinMesh("cube");
        PbrMaterial material;
        material.name = "Cube Material " + std::to_string(i + 1);
        material.baseColor = glm::vec3(0.75f, 0.36f + 0.15f * static_cast<float>(i), 0.22f);
        material.metallic = 0.15f;
        material.roughness = 0.35f;
        renderer.materialAsset = scene_.createMaterial(material.name, material);
        entity->mesh = renderer;
        entity->transform.position = glm::vec3(-2.5f + 2.5f * static_cast<float>(i), 0.5f, 0.0f);
        RigidBodyComponent body;
        body.bodyType = BodyType::DynamicBody;
        body.mass = 4.0f;
        body.halfExtents = glm::vec3(0.5f);
        entity->rigidBody = body;
    }
    // Sun light entity (drives the environment's directional light)
    {
        const EntityId sun = scene_.createEntity("Sun");
        Entity* entity = scene_.find(sun);
        LightComponent light;
        light.type = LightType::Directional;
        light.intensity = 3.0f;
        light.castShadow = true;
        entity->light = light;
        entity->transform.setEulerDegrees(glm::vec3(50.0f, 35.0f, 0.0f));
        scene_.environment().sun.direction = glm::normalize(entity->transform.rotation * glm::vec3(0.0f, 0.0f, -1.0f));
    }
    // Main camera
    {
        const EntityId cameraId = scene_.createEntity("Main Camera");
        Entity* entity = scene_.find(cameraId);
        CameraComponent camera;
        camera.primary = true;
        entity->camera = camera;
        entity->transform.position = glm::vec3(0.0f, 2.2f, 7.0f);
        entity->transform.setEulerDegrees(glm::vec3(-12.0f, 0.0f, 0.0f));
    }
    camera_.setOrbit(glm::vec3(0.0f, 0.8f, 0.0f), 9.0f, 30.0f, 22.0f);
    undoStack_.clear();
    scene_.bumpRevision();
    BURHAN_INFO(kTag, "starter scene created");
}

namespace {
// The state the BART controller actually reads from its provider (P2-BART-2.2). Reporting the
// per-frame telemetry field instead would always show Unknown.
bart::ThermalState providerThermalState(const bart::ThermalProvider* provider) {
    return provider != nullptr ? provider->thermalState() : bart::ThermalState::Unknown;
}
}  // namespace

Json Engine::statsJson() const {
    Json stats;
    stats["engine"] = "Burhan Engine";
    stats["version"] = kEngineVersion;
    stats["scene"] = scene_.name();
    stats["entities"] = scene_.entityCount();
    stats["materials"] = scene_.materials().size();
    stats["assets"] = assets_.count();
    stats["undoDepth"] = undoStack_.undoDepth();
    stats["redoDepth"] = undoStack_.redoDepth();
    stats["playing"] = playing_;
    stats["paused"] = paused_;
    stats["playTime"] = playTime_;
    stats["runtimeSnapshotBytes"] = snapshotBytesEstimate_;
    stats["playStartCostMs"] = playStartCostMs_;
    stats["scriptErrors"] = scripts_.errors().size();
    stats["physics"] = physics_.statsJson();
    stats["drawCalls"] = lastStats_.drawCalls;
    stats["triangles"] = lastStats_.triangles;
    stats["culled"] = lastStats_.culled;
    stats["shadowPass"] = lastStats_.shadowPass;
    stats["cpuMs"] = lastStats_.cpuMilliseconds;
    stats["ssao"] = Json{
        {"enabled", renderer_.settings().ssaoEnabled},
        {"applied", lastStats_.ssaoApplied},
        {"quality", lastStats_.ssaoQuality},
        {"qualityRequested", lastStats_.ssaoQualityRequested},
        {"reducedByBart", lastStats_.ssaoReducedByBart},
        {"radius", renderer_.settings().ssaoRadius},
        {"strength", renderer_.settings().ssaoStrength},
    };
    stats["bart"] = Json{
        {"enabled", renderer_.settings().bartEnabled},
        {"tier", bart::tierName(capabilityTier_)},
        {"renderScale", lastStats_.bartRenderScale},
        {"sceneWidth", lastStats_.bartSceneWidth},
        {"sceneHeight", lastStats_.bartSceneHeight},
        {"outputWidth", lastStats_.bartOutputWidth},
        {"outputHeight", lastStats_.bartOutputHeight},
        {"reconstructed", lastStats_.bartReconstructed},
        {"backend", lastStats_.bartBackend},
        {"reason", lastStats_.bartReason},
        {"perceptualLodReduced", lastStats_.bartPerceptualLodReduced},
        {"perceptualShadowsCulled", lastStats_.bartPerceptualShadowsCulled},
        {"adaptations", renderer_.bart().state().adaptations},
        {"thermalThrottles", renderer_.bart().state().thermalThrottles},
        {"thermal", bart::thermalName(providerThermalState(renderer_.bart().thermalProvider()))},
        {"thermalSource", thermal_.diagnostics().supported ? "android-ndk" : "unsupported"},
        {"thermalStatusRaw", thermal_.diagnostics().statusPolls > 0 ? Json(thermal_.diagnostics().lastStatusCode) : Json()},
        {"thermalStatusErrors", thermal_.diagnostics().statusErrors},
        {"thermalHeadroom", thermal_.thermalHeadroom().valid ? Json(thermal_.thermalHeadroom().value) : Json()},
        {"thermalHeadroomForecastSeconds", thermal_.thermalHeadroom().forecastSeconds},
        {"gpuFrameMs", lastStats_.gpuFrameMs},
        {"gpuTimingState", lastStats_.gpuTimingState},
        {"gpuTimingReason", lastStats_.gpuTimingReason},
        {"frameTimeSource", renderer_.bartDecision().frameTimeSource},
        {"presentMs", renderer_.bartTelemetry().presentMs},
        {"srgbTextures", assets_.srgbTextureCount()},
        {"linearTextures", assets_.linearTextureCount()},
        {"mipmappedTextures", assets_.mipmappedTextureCount()},
    };
    {
        Json zones = Json::array();
        for (const auto& sample : Profiler::instance().samples()) {
            zones.push_back(Json{{"name", sample.name},
                                 {"ms", sample.milliseconds},
                                 {"calls", sample.calls}});
        }
        stats["cpu"] = Json{{"frameMs", Profiler::instance().frameMilliseconds()}, {"zones", zones}};
    }
    if (jobs_) {
        const JobSystem::Stats jobStats = jobs_->stats();
        stats["jobs"] = Json{{"workers", jobs_->workerCount()},
                             {"dispatches", jobStats.dispatches},
                             {"chunks", jobStats.chunks},
                             {"inlineRuns", jobStats.inlineRuns}};
    }
    stats["lights"] = Json{{"point", lastLightCount_},
                           {"max", renderer_.settings().maxPointLights},
                           {"arenaOverflows", frameArena_.overflows()}};
    stats["reflection"] = Json{{"types", typeRegistry_.typeCount()},
                               {"modules", typeRegistry_.registeredModules()}};
    stats["config"] = Json{{"entries", configRegistry_.entryCount()},
                           {"startupLocked", configRegistry_.isStartupLocked()}};
    stats["fps"] = timer_.fps();
    {
        const EventBus::Stats eventStats = eventBus_.stats();
        stats["events"] = Json{{"types", eventStats.eventTypes},
                               {"subscribers", eventStats.subscribers},
                               {"published", eventStats.published},
                               {"dispatched", eventStats.dispatched},
                               {"failed", eventStats.failed},
                               {"dropped", eventStats.dropped},
                               {"queued", eventStats.queued}};
        stats["errors"] = Json{{"reported", errorReporter_.reportedCount()},
                               {"hasCritical", errorReporter_.hasCritical()}};
    }
    stats["graphicsReady"] = graphicsReady_;
    stats["gpuMeshes"] = assets_.gpuMeshCount();
    stats["gpuTextures"] = assets_.gpuTextureCount();
    stats["cpuAssetBytes"] = assets_.cpuMemoryBytes();
    if (graphicsReady_) {
        stats["gpu"] = Json{{"vendor", renderer_.deviceInfo().vendor},
                            {"renderer", renderer_.deviceInfo().renderer},
                            {"version", renderer_.deviceInfo().version},
                            {"maxTextureSize", renderer_.deviceInfo().maxTextureSize}};
    }
    stats["lifecycle"] = lifecycleJson();
    return stats;
}

Json Engine::assetSummaryJson() const {
    Json assets = Json::array();
    for (const auto& record : assets_.records()) {
        assets.push_back(Json{{"id", idToHex(record.id)},
                              {"type", assetTypeName(record.type)},
                              {"path", record.relativePath},
                              {"name", record.name},
                              {"size", record.byteSize},
                              {"missing", record.missing}});
    }
    return Json{{"count", assets.size()}, {"assets", assets}};
}

ToolContext Engine::makeToolContext(AiPermissionMode mode) {
    ToolContext context;
    context.scene = &scene_;
    context.undo = &undoStack_;
    context.assets = &assets_;
    context.projectFiles = config_.projectFiles;
    context.mode = mode;
    context.selected = scene_.selected();
    return context;
}

}  // namespace burhan
