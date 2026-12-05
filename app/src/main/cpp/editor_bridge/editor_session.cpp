#include "editor_bridge/editor_session.hpp"

#include "core/profile.hpp"

#include <cmath>
#include <limits>

#include "core/log.hpp"

namespace burhan {
namespace {

constexpr const char* kTag = "Editor";

Json errorJson(const std::string& message) { return Json{{"ok", false}, {"error", message}}; }

Json okJson(Json data) {
    Json result = Json::object();
    result["ok"] = true;
    for (auto it = data.begin(); it != data.end(); ++it) {
        result[it.key()] = it.value();
    }
    return result;
}

// Commands that change scene content. While play mode runs, the live scene belongs to
// physics and Lua: the editor must not write to it, or Stop would restore a snapshot that
// silently discards whatever the user changed during play.
bool isSceneMutation(const std::string& cmd) {
    static const char* kMutations[] = {
        "createObject",  "setTransform",   "renameObject",   "deleteObject",
        "duplicateObject", "createMaterial", "setMaterialProperty", "assignMaterial",
        "setMaterial",   "addLight",       "setLightProperty", "setEnvironment",
        "generateTerrain", "scatterVegetation", "createCamera", "createPlayerController",
        "attachScript",  "setPhysicsProperty", "undo",       "redo",
        "saveScene",     "reloadScene",    "importAsset",    "tool",
    };
    for (const char* name : kMutations) {
        if (cmd == name) {
            return true;
        }
    }
    return false;
}

glm::vec3 readVec3(const Json& value, glm::vec3 fallback) {
    if (!value.is_array() || value.size() < 3) {
        return fallback;
    }
    return glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
}

EntityId readEntity(const Json& command, const char* key = "entity") {
    const auto it = command.find(key);
    if (it == command.end() || !it->is_string()) {
        return kInvalidEntity;
    }
    EntityId id = kInvalidEntity;
    if (!idFromHex(it->get<std::string>(), &id)) {
        return kInvalidEntity;
    }
    return id;
}

}  // namespace

EditorSession::EditorSession() = default;

EditorSession::~EditorSession() { shutdown(); }

Status EditorSession::initialize(const EngineConfig& config) {
    const Status status = engine_.initialize(config);
    if (!status) {
        BURHAN_ERROR(kTag, "engine init failed: " << status.error);
    }
    return status;
}

Status EditorSession::initializeGraphics(const GlApi& gl) {
    return engine_.initializeGraphics(gl);
}

void EditorSession::shutdownGraphics() { engine_.shutdownGraphics(); }

void EditorSession::shutdown() { engine_.shutdown(); }

void EditorSession::resizeViewport(int width, int height) { engine_.resizeViewport(width, height); }

Json EditorSession::renderFrame(double deltaSeconds) {
    // One telemetry frame per rendered frame: zones opened anywhere on any thread are merged here.
    Profiler::instance().beginFrame();
    {
        BURHAN_PROFILE("update");
        engine_.update(deltaSeconds);
    }
    if (!engine_.graphicsReady()) {
        Profiler::instance().endFrame();
        return Json{{"ready", false}, {"renderer", "not ready"}, {"drawCalls", 0}, {"triangles", 0}};
    }
    const EntityId selected = engine_.scene().selected();
    Renderer::GizmoOverlay overlay;
    if (selected != kInvalidEntity && gizmoMode_ != GizmoMode::Select && !engine_.playing()) {
        const Entity* entity = engine_.scene().find(selected);
        if (entity != nullptr) {
            overlay.visible = true;
            overlay.position = engine_.scene().worldPosition(selected);
            overlay.mode = gizmoMode_;
            overlay.highlightedAxis = activeGizmoAxis_;
        }
    }
    engine_.renderer().setGizmoOverlay(overlay);
    const RenderStats stats = engine_.renderFrame();
    Profiler::instance().endFrame();
    return Json{{"ready", true},
                {"drawCalls", stats.drawCalls},
                {"triangles", stats.triangles},
                {"culled", stats.culled},
                {"shadowPass", stats.shadowPass},
                {"cpuMs", stats.cpuMilliseconds},
                {"fps", engine_.statsJson().value("fps", 0.0)}};
}

Json EditorSession::statusJson() const { return engine_.statsJson(); }

Json EditorSession::buildHierarchy() {
    Json nodes = Json::array();
    Scene& scene = engine_.scene();
    std::function<void(EntityId, int)> visit = [&](EntityId id, int depth) {
        const Entity* entity = scene.find(id);
        if (entity == nullptr) {
            return;
        }
        nodes.push_back(Json{{"id", idToHex(id)},
                             {"name", entity->name},
                             {"depth", depth},
                             {"parent", entity->parent == kInvalidEntity ? std::string() : idToHex(entity->parent)},
                             {"hasMesh", entity->hasMesh()},
                             {"hasLight", entity->hasLight()},
                             {"hasCamera", entity->hasCamera()},
                             {"hasRigidBody", entity->hasRigidBody()},
                             {"hasScript", entity->hasScript()}});
        for (EntityId child : entity->children) {
            visit(child, depth + 1);
        }
    };
    for (EntityId root : scene.rootEntities()) {
        visit(root, 0);
    }
    return Json{{"ok", true},
                {"selected", scene.selected() == kInvalidEntity ? std::string() : idToHex(scene.selected())},
                {"nodes", nodes}};
}

Json EditorSession::buildInspector(EntityId id) {
    Scene& scene = engine_.scene();
    const Entity* entity = scene.find(id);
    if (entity == nullptr) {
        return errorJson("entity not found");
    }
    Json materials = Json::array();
    for (const auto& entry : scene.materials()) {
        materials.push_back(Json{{"id", idToHex(entry.first)},
                                 {"name", entry.second.name},
                                 {"baseColor", {entry.second.baseColor.x, entry.second.baseColor.y,
                                                entry.second.baseColor.z}},
                                 {"metallic", entry.second.metallic},
                                 {"roughness", entry.second.roughness}});
    }
    Json data{{"entity", entity->toJson()},
              {"worldPosition", {scene.worldPosition(id).x, scene.worldPosition(id).y, scene.worldPosition(id).z}},
              {"materials", materials}};
    if (entity->hasMesh() && entity->mesh->materialAsset != 0) {
        if (const PbrMaterial* material = scene.material(entity->mesh->materialAsset)) {
            data["material"] = material->toJson();
            data["materialId"] = idToHex(entity->mesh->materialAsset);
        }
    }
    return okJson(data);
}

Json EditorSession::buildConsole(uint64_t sinceSeq) {
    const auto entries = Logger::instance().entriesAfter(sinceSeq, 400);
    Json lines = Json::array();
    for (const auto& entry : entries) {
        lines.push_back(Json{{"seq", entry.seq},
                             {"time", entry.time},
                             {"level", logLevelName(entry.level)},
                             {"tag", entry.tag},
                             {"message", entry.message}});
    }
    return Json{{"ok", true}, {"lastSeq", Logger::instance().lastSeq()}, {"entries", lines}};
}

Json EditorSession::applyTool(const std::string& name, const Json& args, AiPermissionMode mode) {
    if (engine_.playing()) {
        // Defence in depth: the command guard already rejects these in play mode.
        return errorJson("editing is disabled in play mode");
    }
    ToolContext context = engine_.makeToolContext(mode);
    const ToolResult result = engine_.tools().execute(context, name, args);
    if (!result.ok) {
        return errorJson(result.error);
    }
    engine_.syncRenderSettings();
    return okJson(Json{{"tool", name}, {"data", result.data}});
}

Json EditorSession::handleCommand(const Json& command) {
    BURHAN_PROFILE("command");
    if (!command.is_object()) {
        return errorJson("command must be a JSON object");
    }
    const std::string cmd = command.value("cmd", "");
    if (cmd.empty()) {
        return errorJson("missing 'cmd'");
    }
    if (engine_.playing() && isSceneMutation(cmd)) {
        return errorJson("editing is disabled in play mode");
    }
    Scene& scene = engine_.scene();
    UndoStack& undo = engine_.undoStack();

    if (cmd == "status") {
        return okJson(engine_.statsJson());
    }
    if (cmd == "hierarchy") {
        return buildHierarchy();
    }
    if (cmd == "inspector") {
        return buildInspector(readEntity(command));
    }
    if (cmd == "select") {
        const EntityId id = readEntity(command);
        if (id != kInvalidEntity && !scene.contains(id)) {
            return errorJson("entity not found");
        }
        scene.select(id);
        return okJson(Json{{"selected", id == kInvalidEntity ? std::string() : idToHex(id)}});
    }
    if (cmd == "console") {
        const uint64_t since = command.value("sinceSeq", static_cast<uint64_t>(0));
        return buildConsole(since);
    }
    if (cmd == "clearConsole") {
        Logger::instance().clear();
        return okJson(Json{{"cleared", true}});
    }
    if (cmd == "tools") {
        return okJson(Json{{"tools", engine_.tools().catalogJson()},
                           {"openai", engine_.tools().openAiToolsJson()},
                           {"gemini", engine_.tools().geminiToolsJson()}});
    }
    if (cmd == "tool") {
        AiPermissionMode mode = AiPermissionMode::AutonomousScene;
        parseAiPermissionMode(command.value("mode", "autonomous_scene"), &mode);
        return applyTool(command.value("name", ""), command.value("arguments", Json::object()), mode);
    }
    if (cmd == "assets") {
        Json data = engine_.assetSummaryJson();
        data["missing"] = engine_.assets().findMissing();
        return okJson(data);
    }
    if (cmd == "importAsset") {
        const std::string path = command.value("path", "");
        if (path.empty()) {
            return errorJson("missing 'path'");
        }
        auto imported = engine_.assets().importFile(path, &scene, kInvalidEntity);
        if (!imported) {
            return errorJson(imported.error());
        }
        // The import creates entities directly; record them as one undoable step.
        if (!imported->entities.empty()) {
            std::vector<std::unique_ptr<Command>> commands;
            for (EntityId id : imported->entities) {
                if (auto command = createEntityCommand(scene, id)) {
                    commands.push_back(std::move(command));
                }
            }
            engine_.undoStack().pushComposite(scene, "Import asset", std::move(commands));
        }
        Json data{{"rootAsset", idToHex(imported->rootAsset)},
                  {"meshes", imported->meshes},
                  {"materials", imported->materials},
                  {"textures", imported->textures},
                  {"entities", imported->entities.size()},
                  {"warnings", imported->warnings}};
        if (!imported->entities.empty()) {
            scene.select(imported->entities.front());
        }
        // Durability. The asset index alone is not enough: it stores ids and paths, so after a
        // restart the meshes could not be resolved and the model vanished. Save the scene (the
        // entity graph) and the geometry index together, report a failure instead of pretending
        // success, and frame the camera so an import of unknown size is visible immediately.
        const Status sceneSaved = engine_.saveScene();
        const Status indexSaved = engine_.saveAssetIndex();
        if (!sceneSaved) {
            return errorJson("imported, but the scene could not be saved: " + sceneSaved.error);
        }
        if (!indexSaved) {
            return errorJson("imported, but the asset index could not be saved: " + indexSaved.error);
        }
        if (!imported->entities.empty()) {
            focusOn(imported->entities.front());
        }
        return okJson(data);
    }
    if (cmd == "undo") {
        const bool ok = undo.undo(scene);
        engine_.syncRenderSettings();
        return ok ? okJson(Json{{"undone", true}, {"label", undo.redoLabel()}})
                  : errorJson("nothing to undo");
    }
    if (cmd == "redo") {
        const bool ok = undo.redo(scene);
        engine_.syncRenderSettings();
        return ok ? okJson(Json{{"redone", true}, {"label", undo.undoLabel()}})
                  : errorJson("nothing to redo");
    }
    if (cmd == "saveScene") {
        const Status status = engine_.saveScene();
        if (!status) {
            return errorJson(status.error);
        }
        engine_.saveAssetIndex();
        return okJson(Json{{"saved", true}});
    }
    if (cmd == "reloadScene") {
        const Status status = engine_.loadScene();
        if (!status) {
            return errorJson(status.error);
        }
        return okJson(Json{{"entities", scene.entityCount()}});
    }
    if (cmd == "setGizmoMode") {
        const std::string mode = command.value("mode", "translate");
        if (mode == "translate") {
            gizmoMode_ = GizmoMode::Translate;
        } else if (mode == "rotate") {
            gizmoMode_ = GizmoMode::Rotate;
        } else if (mode == "scale") {
            gizmoMode_ = GizmoMode::Scale;
        } else {
            gizmoMode_ = GizmoMode::Select;
        }
        return okJson(Json{{"gizmo", mode}});
    }
    if (cmd == "setTransform") {
        const EntityId id = readEntity(command);
        Entity* entity = scene.find(id);
        if (entity == nullptr) {
            return errorJson("entity not found");
        }
        const Json before = entity->toJson();
        // Partial updates: only the keys present are applied, so the UI can commit one row
        // without clobbering the others.
        if (command.contains("position")) {
            entity->transform.position = readVec3(command.at("position"), entity->transform.position);
        }
        if (command.contains("rotation")) {
            entity->transform.setEulerDegrees(readVec3(command.at("rotation"), entity->transform.eulerDegrees()));
        }
        if (command.contains("scale")) {
            const glm::vec3 scale = readVec3(command.at("scale"), entity->transform.scale);
            entity->transform.scale = glm::max(scale, glm::vec3(0.001f));
        }
        scene.bumpRevision();
        engine_.undoStack().record(editEntityCommand(scene, id, before, "Set transform"));
        return okJson(Json{{"entity", idToHex(id)},
                           {"position", Json::array({entity->transform.position.x, entity->transform.position.y,
                                                     entity->transform.position.z})},
                           {"rotation", Json::array({entity->transform.eulerDegrees().x,
                                                     entity->transform.eulerDegrees().y,
                                                     entity->transform.eulerDegrees().z})},
                           {"scale", Json::array({entity->transform.scale.x, entity->transform.scale.y,
                                                  entity->transform.scale.z})}});
    }

    if (cmd == "setMaterial") {
        const AssetId materialId = readEntity(command, "material");
        PbrMaterial* material = scene.material(materialId);
        if (material == nullptr) {
            return errorJson("material not found");
        }
        const Json before = material->toJson();
        if (command.contains("baseColor")) {
            const glm::vec3 color = readVec3(command.at("baseColor"), material->baseColor);
            material->baseColor = glm::clamp(color, glm::vec3(0.0f), glm::vec3(1.0f));
        }
        if (command.contains("metallic")) {
            material->metallic = clampf(command.at("metallic").get<float>(), 0.0f, 1.0f);
        }
        if (command.contains("roughness")) {
            material->roughness = clampf(command.at("roughness").get<float>(), 0.02f, 1.0f);
        }
        if (command.contains("emissive")) {
            material->emissive = glm::clamp(readVec3(command.at("emissive"), material->emissive),
                                            glm::vec3(0.0f), glm::vec3(1.0f));
        }
        scene.bumpRevision();
        engine_.undoStack().record(editSceneMaterialCommand(scene, materialId, before, "Set material"));
        return okJson(Json{{"material", idToHex(materialId)}, {"value", material->toJson()}});
    }

    if (cmd == "focusSelection") {
        const EntityId selected = scene.selected();
        if (selected == kInvalidEntity) {
            return errorJson("nothing selected");
        }
        focusOn(selected);
        return okJson(Json{{"focused", idToHex(selected)}});
    }
    if (cmd == "camera") {
        Camera& camera = engine_.camera();
        if (command.contains("target")) {
            camera.setOrbit(readVec3(command["target"], camera.orbitTarget()), command.value("distance", camera.distance()),
                            command.value("yaw", camera.yawDegrees()), command.value("pitch", camera.pitchDegrees()));
        }
        return okJson(Json{{"camera", camera.toJson()}});
    }
    if (cmd == "appLifecycle") {
        // Application foreground/background. The engine decides what to do with it (see
        // Engine::setAppState); the command itself never changes engine state directly.
        const std::string state = command.value("state", "");
        if (state == "background") {
            const Status status = engine_.setAppState(AppState::Background);
            if (!status) {
                return errorJson(status.error);
            }
        } else if (state == "foreground") {
            const Status status = engine_.setAppState(AppState::Foreground);
            if (!status) {
                return errorJson(status.error);
            }
        } else {
            return errorJson("appLifecycle needs state 'foreground' or 'background'");
        }
        return okJson(Json{{"app", appStateName(engine_.appState())},
                           {"engine", engineStateName(engine_.lifecycleState())},
                           {"playing", engine_.playing()},
                           {"paused", engine_.paused()}});
    }
    if (cmd == "play") {
        const Status status = engine_.play();
        if (!status) {
            return errorJson(status.error);
        }
        return okJson(Json{{"playing", true},
                           {"paused", false},
                           {"entities", engine_.scene().entityCount()},
                           {"snapshotBytes", engine_.runtimeSnapshotBytesEstimate()},
                           {"playStartCostMs", engine_.playStartCostMs()},
                           {"scriptErrors", engine_.scripts().errors().size()}});
    }
    if (cmd == "pause") {
        const Status status = engine_.pause(command.value("paused", true));
        if (!status) {
            return errorJson(status.error);
        }
        return okJson(Json{{"playing", true}, {"paused", engine_.paused()}});
    }
    if (cmd == "resume") {
        const Status status = engine_.resume();
        if (!status) {
            return errorJson(status.error);
        }
        return okJson(Json{{"playing", true}, {"paused", false}});
    }
    if (cmd == "stop") {
        const Status status = engine_.stop();
        if (!status) {
            return errorJson(status.error);
        }
        return okJson(Json{{"playing", false},
                           {"paused", false},
                           {"entities", engine_.scene().entityCount()},
                           {"snapshotBytes", engine_.runtimeSnapshotBytesEstimate()}});
    }
    if (cmd == "scriptErrors") {
        return okJson(Json{{"errors", engine_.scripts().errors()}});
    }
    if (cmd == "renderSettings") {
        RenderSettings settings = engine_.renderer().settings();
        settings.drawGrid = command.value("drawGrid", settings.drawGrid);
        settings.drawAxes = command.value("drawAxes", settings.drawAxes);
        settings.frustumCulling = command.value("frustumCulling", settings.frustumCulling);
        settings.shadowsEnabled = command.value("shadows", settings.shadowsEnabled);
        settings.shadowMapSize = command.value("shadowMapSize", settings.shadowMapSize);
        engine_.renderer().setSettings(settings);
        engine_.scene().environment().shadowsEnabled = settings.shadowsEnabled;
        engine_.scene().environment().shadowMapSize = settings.shadowMapSize;
        return okJson(Json{{"settings", Json{{"drawGrid", settings.drawGrid},
                                            {"drawAxes", settings.drawAxes},
                                            {"frustumCulling", settings.frustumCulling},
                                            {"shadows", settings.shadowsEnabled},
                                            {"shadowMapSize", settings.shadowMapSize}}}});
    }

    // Everything else is routed through the AI tool layer so the editor and the AI
    // share exactly the same validated, undoable operations.
    static const char* kToolForCommand[][2] = {
        {"createObject", "create_object"},       {"setTransform", "set_transform"},
        {"renameObject", "rename_object"},       {"deleteObject", "delete_object"},
        {"duplicateObject", "duplicate_object"}, {"createMaterial", "create_material"},
        {"setMaterialProperty", "set_material_property"},
        {"assignMaterial", "assign_material"},   {"addLight", "add_light"},
        {"setLightProperty", "set_light_property"},
        {"setEnvironment", "set_environment"},   {"generateTerrain", "generate_terrain"},
        {"scatterVegetation", "scatter_vegetation"},
        {"createCamera", "create_camera"},       {"createPlayerController", "create_player_controller"},
        {"attachScript", "attach_script"},       {"setPhysicsProperty", "set_physics_property"},
    };
    for (const auto& mapping : kToolForCommand) {
        if (cmd == mapping[0]) {
            return applyTool(mapping[1], command.value("arguments", Json::object()),
                             AiPermissionMode::AutonomousScene);
        }
    }
    return errorJson("unknown command: " + cmd);
}

Json EditorSession::viewportEvent(const Json& event) {
    const std::string type = event.value("type", "");
    if (engine_.playing()) {
        // The runtime owns the scene and the game camera owns the view: no gizmo drags,
        // no orbit/pan/zoom, no taps changing the restored selection.
        pointerDown_ = false;
        activeGizmoAxis_ = kGizmoAxisNone;
        if (type == "up") {
            return okJson(Json{{"picked", false}, {"playing", true}});
        }
        return okJson(Json{{"playing", true}, {"gizmoAxis", kGizmoAxisNone}});
    }
    Camera& camera = engine_.camera();
    Scene& scene = engine_.scene();

    if (type == "down") {
        pointerDown_ = true;
        pointerMoved_ = false;
        pointerDownX_ = event.value("x", 0.0f);
        pointerDownY_ = event.value("y", 0.0f);
        lastPointerX_ = pointerDownX_;
        lastPointerY_ = pointerDownY_;
        activeGizmoAxis_ = kGizmoAxisNone;
        const EntityId selected = scene.selected();
        if (selected != kInvalidEntity && gizmoMode_ != GizmoMode::Select) {
            const glm::vec3 origin = scene.worldPosition(selected);
            const float handleScale =
                gizmoHandleScaleForCamera(origin, camera.position(), camera.fovYDegrees());
            const Ray ray = camera.screenRay(pointerDownX_, pointerDownY_);
            const GizmoPick pick = pickGizmoAxis(ray, origin, gizmoMode_, handleScale, camera.viewMatrix());
            if (pick.valid()) {
                activeGizmoAxis_ = pick.axis;
                dragHandleScale_ = handleScale;
                dragStartPosition_ = origin;
                dragStartScale_ = scene.find(selected)->transform.scale;
                dragStartRotation_ = scene.find(selected)->transform.rotation;
                if (gizmoMode_ == GizmoMode::Translate) {
                    float t = 0.0f;
                    if (closestPointOnLine(ray, origin, axisDirection(pick.axis), &t)) {
                        dragGrabOffset_ = t;
                    }
                } else if (gizmoMode_ == GizmoMode::Rotate) {
                    float angle = 0.0f;
                    if (gizmoAngleOnPlane(ray, origin, pick.axis, &angle)) {
                        dragGrabAngle_ = angle;
                    }
                } else if (gizmoMode_ == GizmoMode::Scale) {
                    float t = 0.0f;
                    if (closestPointOnLine(ray, origin, axisDirection(pick.axis), &t)) {
                        dragGrabOffset_ = t;
                    }
                }
                return okJson(Json{{"gizmoAxis", pick.axis}});
            }
        }
        return okJson(Json{{"gizmoAxis", kGizmoAxisNone}});
    }

    if (type == "move") {
        const float x = event.value("x", lastPointerX_);
        const float y = event.value("y", lastPointerY_);
        const float dx = x - lastPointerX_;
        const float dy = y - lastPointerY_;
        lastPointerX_ = x;
        lastPointerY_ = y;
        if (pointerDown_ && (std::fabs(dx) > 0.5f || std::fabs(dy) > 0.5f)) {
            pointerMoved_ = true;
        }
        const EntityId selected = scene.selected();
        if (pointerDown_ && activeGizmoAxis_ != kGizmoAxisNone && selected != kInvalidEntity) {
            const Ray ray = camera.screenRay(x, y);
            Entity* entity = scene.find(selected);
            if (entity == nullptr) {
                return errorJson("selection vanished");
            }
            const Json before = entity->toJson();
            bool changed = false;
            if (gizmoMode_ == GizmoMode::Translate) {
                glm::vec3 translation(0.0f);
                if (dragTranslateAxis(ray, dragStartPosition_, activeGizmoAxis_, dragGrabOffset_, &translation)) {
                    if (entity->parent != kInvalidEntity) {
                        const glm::vec3 parentPosition(scene.worldMatrix(entity->parent)[3]);
                        entity->transform.position = translation - parentPosition;
                    } else {
                        entity->transform.position = translation;
                    }
                    changed = true;
                }
            } else if (gizmoMode_ == GizmoMode::Rotate) {
                float deltaDegrees = 0.0f;
                if (dragRotateAxis(ray, dragStartPosition_, activeGizmoAxis_, dragGrabAngle_, &deltaDegrees)) {
                    entity->transform.rotation =
                        glm::normalize(glm::angleAxis(deltaDegrees * kDegToRad, axisDirection(activeGizmoAxis_)) *
                                       dragStartRotation_);
                    changed = true;
                }
            } else if (gizmoMode_ == GizmoMode::Scale) {
                glm::vec3 scale(1.0f);
                if (dragScaleAxis(ray, dragStartPosition_, activeGizmoAxis_, std::max(dragGrabOffset_, 0.05f),
                                  dragStartScale_, &scale)) {
                    entity->transform.scale = glm::max(scale, glm::vec3(0.001f));
                    changed = true;
                }
            }
            if (changed) {
                scene.bumpRevision();
                engine_.undoStack().record(editEntityCommand(scene, selected, before, "Gizmo edit"));
            }
            return okJson(Json{{"dragging", true}, {"axis", activeGizmoAxis_}});
        }
        if (pointerDown_ && activeGizmoAxis_ == kGizmoAxisNone) {
            // Orbit: horizontal drag yaws, vertical drag pitches.
            camera.orbit(-dx * 0.35f, -dy * 0.35f);
            return okJson(Json{{"orbiting", true}});
        }
        return okJson(Json{{"moved", true}});
    }

    if (type == "up") {
        const bool wasTap = pointerDown_ && !pointerMoved_;
        pointerDown_ = false;
        if (activeGizmoAxis_ != kGizmoAxisNone) {
            activeGizmoAxis_ = kGizmoAxisNone;
            return okJson(Json{{"gizmoReleased", true}});
        }
        if (!wasTap) {
            return okJson(Json{{"picked", false}});
        }
        // Tap: ray-pick the closest entity.
        const Ray ray = camera.screenRay(pointerDownX_, pointerDownY_);
        EntityId best = kInvalidEntity;
        float bestDistance = std::numeric_limits<float>::max();
        for (EntityId id : scene.allEntities()) {
            const Entity* entity = scene.find(id);
            if (entity == nullptr || !entity->hasMesh()) {
                continue;
            }
            const AABB bounds = scene.worldBounds(id);
            RayHit hit;
            if (intersectRayAABB(ray, bounds, &hit) && hit.t < bestDistance) {
                bestDistance = hit.t;
                best = id;
            }
        }
        scene.select(best);
        return okJson(Json{{"picked", best != kInvalidEntity},
                           {"entity", best == kInvalidEntity ? std::string() : idToHex(best)}});
    }

    if (type == "pan") {
        camera.pan(event.value("dx", 0.0f), event.value("dy", 0.0f));
        return okJson(Json{{"panned", true}});
    }
    if (type == "zoom") {
        camera.dolly(event.value("amount", 0.0f));
        return okJson(Json{{"distance", camera.distance()}});
    }
    return errorJson("unknown viewport event: " + type);
}

void EditorSession::focusOn(EntityId id) {
    if (id == kInvalidEntity) {
        return;
    }
    const AABB bounds = engine_.scene().worldBounds(id);
    if (bounds.valid) {
        engine_.camera().focusOn(bounds.center(), bounds.radius());
    } else {
        engine_.camera().focusOn(engine_.scene().worldPosition(id), 2.0f);
    }
}

}  // namespace burhan
