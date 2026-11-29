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

#include <memory>
#include <string>
#include <vector>

#include "ai/tool_registry.hpp"
#include "assets/asset_database.hpp"
#include "core/json.hpp"
#include "core/result.hpp"
#include "core/time.hpp"
#include "physics/physics_world.hpp"
#include "platform/file_system.hpp"
#include "rendering/camera.hpp"
#include "rendering/renderer.hpp"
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

class Engine {
public:
    Engine();
    ~Engine();

    // Phase 1 (no GL): scene, assets, scripting, tools.
    Status initialize(const EngineConfig& config);
    // Phase 2 (GL context current): renderer, shadow map, built-in meshes.
    Status initializeGraphics(const GlApi& gl);
    void shutdownGraphics();
    void shutdown();

    bool graphicsReady() const { return graphicsReady_; }
    const GlApi& glApi() const { return glApi_; }

    void resizeViewport(int width, int height);
    // Advances editor/game logic. Scripts and physics only run while playing.
    void update(double deltaSeconds);
    // Builds the draw list and renders one frame. Requires initializeGraphics().
    RenderStats renderFrame();

    Scene& scene() { return scene_; }
    const Scene& scene() const { return scene_; }
    UndoStack& undoStack() { return undoStack_; }
    Camera& camera() { return camera_; }
    Renderer& renderer() { return renderer_; }
    AssetDatabase& assets() { return assets_; }
    PhysicsWorld& physics() { return physics_; }
    ScriptSystem& scripts() { return scripts_; }
    ToolRegistry& tools() { return tools_; }
    const EngineConfig& config() const { return config_; }

    // --- play mode ------------------------------------------------------------
    Status play();
    void pause(bool paused);
    void stop();
    bool playing() const { return playing_; }
    bool paused() const { return paused_; }

    // --- persistence ----------------------------------------------------------
    Status saveScene();
    Status loadScene();
    Status saveDefaultSceneIfMissing();
    Status saveAssetIndex();

    // Creates the starter scene used by "new project".
    void createStarterScene();

    // Applies the environment to the renderer settings (keeps both in sync).
    void syncRenderSettings();

    // Camera that should be used for rendering this frame (editor orbit or game camera).
    const Camera& activeCamera() const { return renderCamera_; }

    Json statsJson() const;
    Json assetSummaryJson() const;

    ToolContext makeToolContext(AiPermissionMode mode);

private:
    void updateRenderCamera();
    void applyPoseFromSceneCamera();

    EngineConfig config_;
    Scene scene_{"Untitled Scene"};
    UndoStack undoStack_;
    AssetDatabase assets_;
    PhysicsWorld physics_;
    ScriptSystem scripts_;
    ToolRegistry tools_;
    Renderer renderer_;
    Camera camera_;
    Camera renderCamera_;
    GlApi glApi_;
    bool graphicsReady_ = false;
    bool initialized_ = false;
    bool playing_ = false;
    bool paused_ = false;
    FrameTimer timer_;
    RenderStats lastStats_;
    double playTime_ = 0.0;
};

}  // namespace burhan
