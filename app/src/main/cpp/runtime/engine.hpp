// Engine runtime: owns every subsystem and drives one frame.
//
//   Engine
//     ├── Scene + UndoStack          (single source of truth for content)
//     ├── AssetDatabase              (import, caches, GPU upload)
//     ├── Renderer                   (forward PBR, shadows, gizmos)
//     ├── PhysicsWorld               (interim rigid body solver)
//     ├── ScriptSystem               (Lua gameplay)
//     └── ToolRegistry               (AI operations on the same data)
//
// The editor (EditorSession) and the AI agent both speak to the engine through this
// object; the runtime game loop uses the same update/render path in play mode.
#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ai/tool_registry.hpp"
#include "assets/asset_database.hpp"
#include "core/config.hpp"
#include "core/config_reflect.hpp"
#include "core/error.hpp"
#include "core/event.hpp"
#include "core/jobs.hpp"
#include "core/json.hpp"
#include "core/memory.hpp"
#include "core/reflect.hpp"
#include "core/result.hpp"
#include "core/time.hpp"
#include "physics/physics_world.hpp"
#include "platform/android_thermal.hpp"
#include "platform/file_system.hpp"
#include "rendering/camera.hpp"
#include "rendering/renderer.hpp"
#include "rendering/bart.hpp"
#include "runtime/engine_lifecycle.hpp"
#include "scene/commands.hpp"
#include "scene/scene.hpp"
#include "scripting/script_system.hpp"

namespace burhan {

struct EngineConfig {
    FileSystem* assetFiles = nullptr;    // packaged app assets (shaders, defaults)
    FileSystem* projectFiles = nullptr;  // writable project directory
    std::string shaderDirectory = "shaders";
    std::string defaultScenePath = "scene/main.bsn";
    std::string assetIndexPath = "assets.index.json";
    std::string scriptsDirectory = "scripts";
};

// What shutdown() actually released. Each flag is read back from the live state after teardown, so a
// leak shows up as `ownershipClean() == false` instead of being assumed away.
struct ShutdownReport {
    bool performed = false;
    std::vector<std::string> stagesTornDown;  // reverse init order
    bool graphicsReleased = false;
    bool snapshotReleased = false;
    bool jobsReleased = false;
    bool scriptsReleased = false;
    bool ownershipClean() const {
        return graphicsReleased && snapshotReleased && jobsReleased && scriptsReleased;
    }
};

class Engine {
public:
    Engine();
    ~Engine();

    // --- lifecycle (see runtime/engine_lifecycle.hpp and docs/ARCHITECTURE.md) ----------------
    // Phase 1 (no GL): scene, assets, scripting, tools. Runs the init graph in dependency order.
    // Rejected while already initialised (duplicate init) and while Failed (call shutdown() first).
    // A failed init rolls back every started stage and leaves the engine in Failed.
    Status initialize(const EngineConfig& config);
    // Phase 2 (GL context current): renderer and GPU resources. Engine state is unaffected by a
    // graphics failure: the engine stays usable headless and graphicsReady() stays false.
    Status initializeGraphics(const GlApi& gl);
    void shutdownGraphics();
    // Deterministic teardown, dependents first. Idempotent. Safe after a failed init.
    void shutdown();

    EngineState lifecycleState() const { return lifecycle_.state(); }
    const EngineLifecycle& lifecycle() const { return lifecycle_; }
    const InitReport& initReport() const { return initGraph_.lastReport(); }
    const ShutdownReport& shutdownReport() const { return lastShutdownReport_; }
    // Subsystems declare their init requirements here instead of being hard-wired into initialize().
    // Allowed only while the engine is Uninitialized or Stopped. Stages run in dependency order.
    Status registerInitStage(InitStage stage);
    // Application foreground/background. Separate from EngineState. Backgrounding a running play
    // session pauses it; foregrounding resumes only a pause that the app itself caused.
    Status setAppState(AppState state);
    AppState appState() const { return app_.state(); }
    // Moves the engine to Failed on an unrecoverable runtime fault. Play-mode runtime changes are
    // discarded (the editor scene is restored). Recover with shutdown() and then initialize().
    Status failRuntime(std::string reason);

    // True only while the engine is live (Initialized, Running or Paused) and graphics are attached.
    bool graphicsReady() const { return graphicsReady_ && lifecycle_.live(); }
    const GlApi& glApi() const { return glApi_; }

    void resizeViewport(int width, int height);
    // Advances editor/game logic. Scripts and physics only run while playing. A no-op unless live.
    void update(double deltaSeconds);
    // Builds the draw list and renders one frame. Requires initializeGraphics().
    RenderStats renderFrame();

    Scene& scene() { return scene_; }
    const Scene& scene() const { return scene_; }
    UndoStack& undoStack() { return undoStack_; }
    Camera& camera() { return camera_; }
    Renderer& renderer() { return renderer_; }
    rhi::Device& device() { return renderer_.device(); }
    JobSystem& jobs() { return *jobs_; }
    AssetDatabase& assets() { return assets_; }
    PhysicsWorld& physics() { return physics_; }
    ScriptSystem& scripts() { return scripts_; }
    ToolRegistry& tools() { return tools_; }
    reflect::TypeRegistry& typeRegistry() { return typeRegistry_; }
    const reflect::TypeRegistry& typeRegistry() const { return typeRegistry_; }
    config::ConfigRegistry& configRegistry() { return configRegistry_; }
    const config::ConfigRegistry& configRegistry() const { return configRegistry_; }
    const EngineConfig& config() const { return config_; }

    // --- core architecture (Task 4) ---------------------------------------
    // Owned event bus and error reporter (the type registry is reflect::TypeRegistry above).
    // Subsystems communicate through the bus instead of holding pointers to each
    // other; failures are reported through the reporter (default: engine log).
    // Subscription tokens must be destroyed before the Engine (the bus
    // is destroyed with it). See docs/CORE_ARCHITECTURE.md.
    EventBus& eventBus() { return eventBus_; }
    const EventBus& eventBus() const { return eventBus_; }
    ErrorReporter& errorReporter() { return errorReporter_; }
    const ErrorReporter& errorReporter() const { return errorReporter_; }
    // Replaces the default logging handler (e.g. with a collecting handler
    // in tests). Non-owning: the handler must outlive the Engine.
    void setErrorHandler(IErrorHandler* handler) { errorReporter_.setHandler(handler); }

    // --- play mode ------------------------------------------------------------
    // Entering play mode snapshots the editable scene as a plain value copy of the same
    // Scene type (no second scene system, no serialisation, no asset copies: meshes and
    // materials are referenced by id). Physics and Lua then mutate the live scene; stop()
    // move-assigns the snapshot back, so the editor scene returns bit-for-bit — including
    // float rotations, which a JSON round trip cannot guarantee. The undo stack, the
    // editor camera and the asset database are never touched.
    Status play();
    // Idempotent: pausing a paused session, or unpausing a running one, is a no-op.
    Status pause(bool paused);
    Status resume();
    Status stop();
    bool playing() const { return playing_; }
    bool paused() const { return paused_; }
    // True between a successful play() and the matching stop().
    bool hasRuntimeSnapshot() const { return hasSnapshot_; }
    // Estimated heap footprint of the held snapshot (computed, not measured).
    std::size_t runtimeSnapshotBytesEstimate() const { return snapshotBytesEstimate_; }
    double playTime() const { return playTime_; }
    // Wall-clock cost of the last successful play() (snapshot + validation), in ms.
    double playStartCostMs() const { return playStartCostMs_; }

    // --- persistence ----------------------------------------------------------
    Status saveScene();
    Status loadScene();
    Status saveDefaultSceneIfMissing();
    Status saveAssetIndex();
    Status saveConfig(config::ConfigScope scope = config::ConfigScope::Project,
                      bool includeDefaults = false);
    void applyConfigToRenderer();

    // Creates the starter scene used by "new project".
    void createStarterScene();

    // Applies the environment to the renderer settings (keeps both in sync).
    void syncRenderSettings();

    // --- BART -----------------------------------------------------------------
    // Thermal input is optional and platform-owned. Without it BART reports thermal state as
    // unknown and does not fabricate throttling decisions.
    void setThermalProvider(const bart::ThermalProvider* provider) {
        renderer_.bart().setThermalProvider(provider);
    }
    const bart::ThermalProvider* thermalProvider() const { return renderer_.bart().thermalProvider(); }
    // Deprecated no-op (P2-BART-2.1). GPU frame time used to be injected here by the platform, which
    // let an unverified value reach the quality controller. It is now measured by the renderer with
    // GL_EXT_disjoint_timer_query and reported in stats["bart"]; see statsJson().
    void setGpuFrameTime(double milliseconds) { (void)milliseconds; }
    void setBartEnabled(bool enabled) { renderer_.setBartEnabled(enabled); }
    void setBartTargetFrameMs(float milliseconds) {
        RenderSettings settings = renderer_.settings();
        settings.bartTargetFrameMs = milliseconds;
        renderer_.setSettings(settings);
    }
    const bart::HardwareProfile& hardwareProfile() const { return hardwareProfile_; }
    bart::CapabilityTier capabilityTier() const { return capabilityTier_; }

    // Camera that should be used for rendering this frame (editor orbit or game camera).
    const Camera& activeCamera() const { return renderCamera_; }

    Json statsJson() const;
    Json assetSummaryJson() const;
    // Lifecycle block of statsJson(): state, app state, transition counts, last failure, init and
    // shutdown reports.
    Json lifecycleJson() const;

    ToolContext makeToolContext(AiPermissionMode mode);

private:
    void updateRenderCamera();
    void applyPoseFromSceneCamera();
    // Ends the play session: resets runtime flags and restores the editor scene from the snapshot.
    // Returns false when there was no snapshot. Does not change lifecycle state.
    bool endPlaySession();
    // Registers the built-in stages (jobs, physics, scripting, assets, scene) in dependency order.
    void registerBuiltinInitStages();

    EngineLifecycle lifecycle_;
    AppLifecycle app_;
    InitGraph initGraph_;
    ShutdownReport lastShutdownReport_;
    // True when setAppState(Background) paused a running session, so Foreground may resume it.
    bool autoPausedByApp_ = false;

    EngineConfig config_;
    reflect::TypeRegistry typeRegistry_;
    config::ConfigRegistry configRegistry_;
    config::ConfigReflectionBinding configReflection_;
    config::ConfigRegistry::ScopedListener configListener_;
    Scene scene_{"Untitled Scene"};
    UndoStack undoStack_;
    AssetDatabase assets_;
    PhysicsWorld physics_;
    ScriptSystem scripts_;
    ToolRegistry tools_;
    // Core architecture (Task 4). Declared before renderer_/jobs_ so they are
    // destroyed after the subsystems that may publish during teardown.
    // Order matters: the bus holds a pointer to errorReporter_, so it is declared after the
    // reporter and destroyed before it (reverse declaration order).
    ErrorReporter errorReporter_;
    LoggingErrorHandler loggingHandler_;
    EventBus eventBus_;
    // Platform thermal source (P2-BART-2.2). Declared before renderer_ so it outlives the renderer's
    // BART controller, which holds a pointer to it. On host builds it reports Unknown.
    platform::thermal::AndroidThermalProvider thermal_{platform::thermal::loadNativeApi()};
    Renderer renderer_;
    // Worker pool. Created with the engine so every subsystem created later can borrow it.
    std::unique_ptr<JobSystem> jobs_;
    // Per-frame scratch (light staging today, render-graph transients once the RHI exists).
    Arena frameArena_{64 * 1024, "frame"};
    int lastLightCount_ = 0;
    Camera camera_;
    Camera renderCamera_;
    GlApi glApi_;
    bool graphicsReady_ = false;
    bool playing_ = false;
    bool paused_ = false;
    // Runtime snapshot of the editable scene, held only while playing.
    std::optional<Scene> runtimeScene_;
    bool hasSnapshot_ = false;
    std::size_t snapshotBytesEstimate_ = 0;
    double playStartCostMs_ = 0.0;
    // Frames that advance simulation with dt = 0 (the first frame after play/resume),
    // so a resume can never dump a clamped 100 ms step into the physics solver.
    int skipSimulationFrames_ = 0;
    FrameTimer timer_;
    RenderStats lastStats_;
    bart::HardwareProfile hardwareProfile_;
    bart::CapabilityTier capabilityTier_ = bart::CapabilityTier::Unknown;
    double playTime_ = 0.0;
    // Upper bound for a single simulation step. PhysicsWorld clamps further (0.05 s).
    static constexpr double kMaxSimulationStep = 0.1;
};

}  // namespace burhan
