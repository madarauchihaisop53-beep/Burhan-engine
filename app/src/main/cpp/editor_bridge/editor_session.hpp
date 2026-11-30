// Editor bridge: the JSON command surface the Kotlin editor drives.
//
// Keeping this layer native means the panels, the AI agent and the (future) headless
// tools all talk to exactly the same, tested engine core. Every command returns a
// JSON object with "ok" plus either data or an "error" string.
#pragma once

#include <string>

#include "core/json.hpp"
#include "rendering/gizmo.hpp"
#include "runtime/engine.hpp"

namespace burhan {

class EditorSession {
public:
    EditorSession();
    ~EditorSession();

    Status initialize(const EngineConfig& config);
    Status initializeGraphics(const GlApi& gl);
    void shutdownGraphics();
    void shutdown();

    Engine& engine() { return engine_; }
    bool graphicsReady() const { return engine_.graphicsReady(); }

    void resizeViewport(int width, int height);
    // Renders one frame and returns the fresh stats (empty when graphics are not ready).
    Json renderFrame(double deltaSeconds);

    // Command dispatch (see docs/EDITOR_COMMANDS.md).
    Json handleCommand(const Json& command);

    // Viewport interaction, called by the Kotlin gesture layer.
    Json viewportEvent(const Json& event);

    Json statusJson() const;
    GizmoMode gizmoMode() const { return gizmoMode_; }
    void setGizmoMode(GizmoMode mode) { gizmoMode_ = mode; }

private:
    Json buildHierarchy();
    Json buildInspector(EntityId id);
    Json buildConsole(uint64_t sinceSeq);
    Json applyTool(const std::string& name, const Json& args, AiPermissionMode mode);
    // Points the editor camera at an entity, sized from its world bounds when it has geometry.
    void focusOn(EntityId id);

    Engine engine_;
    GizmoMode gizmoMode_ = GizmoMode::Translate;
    uint64_t lastConsoleSeq_ = 0;

    // Pointer state for tap-vs-drag disambiguation and gizmo dragging.
    bool pointerDown_ = false;
    bool pointerMoved_ = false;
    float pointerDownX_ = 0.0f;
    float pointerDownY_ = 0.0f;
    float lastPointerX_ = 0.0f;
    float lastPointerY_ = 0.0f;
    int activeGizmoAxis_ = kGizmoAxisNone;
    float dragGrabOffset_ = 0.0f;
    float dragGrabAngle_ = 0.0f;
    glm::vec3 dragStartPosition_{0.0f};
    glm::quat dragStartRotation_{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 dragStartScale_{1.0f};
    float dragHandleScale_ = 1.0f;
};

}  // namespace burhan
