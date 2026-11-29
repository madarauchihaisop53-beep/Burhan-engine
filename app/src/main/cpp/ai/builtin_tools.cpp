// Built-in AI tools.
//
// These are the operations a language model can actually perform inside the engine.
// Each tool validates its arguments, mutates real scene state, and records an undo
// command so every AI edit is reversible from the editor.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "ai/tool_registry.hpp"
#include "assets/asset_database.hpp"
#include "core/log.hpp"
#include "platform/file_system.hpp"
#include "rendering/procedural.hpp"

namespace burhan {
namespace {

constexpr const char* kTag = "AI";

// --- schema helpers -----------------------------------------------------------
Json numberSchema(const char* description, float minimum, float maximum) {
    Json schema{{"type", "number"}, {"description", description}};
    if (minimum != -1e30f) {
        schema["minimum"] = minimum;
    }
    if (maximum != 1e30f) {
        schema["maximum"] = maximum;
    }
    return schema;
}

Json vec3Schema(const char* description) {
    return Json{{"type", "array"},
                {"description", description},
                {"items", Json{{"type", "number"}}},
                {"minItems", 3},
                {"maxItems", 3}};
}

Json stringSchema(const char* description) {
    return Json{{"type", "string"}, {"description", description}};
}

Json colorSchema(const char* description) {
    return Json{{"type", "array"},
                {"description", description},
                {"items", Json{{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
                {"minItems", 3},
                {"maxItems", 3}};
}

// --- argument helpers ---------------------------------------------------------
glm::vec3 readVec3(const Json& value, const glm::vec3& fallback) {
    if (value.is_number()) {
        return glm::vec3(value.get<float>());
    }
    if (!value.is_array() || value.size() < 3) {
        return fallback;
    }
    return glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
}

bool has(const Json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && !it->is_null();
}

std::string entityHex(EntityId id) { return id == kInvalidEntity ? std::string() : idToHex(id); }

Json entitySummary(const Scene& scene, EntityId id) {
    const Entity* entity = scene.find(id);
    if (entity == nullptr) {
        return Json::object();
    }
    Json summary{{"entity", entityHex(id)}, {"name", entity->name}};
    if (entity->parent != kInvalidEntity) {
        summary["parent"] = entityHex(entity->parent);
    }
    if (entity->hasMesh()) {
        summary["mesh"] = true;
    }
    if (entity->hasLight()) {
        summary["light"] = true;
    }
    if (entity->hasCamera()) {
        summary["camera"] = true;
    }
    if (entity->hasRigidBody()) {
        summary["rigidBody"] = true;
    }
    if (entity->hasScript()) {
        summary["script"] = entity->script->scriptPath;
    }
    return summary;
}

// Resolves "entity" (hex id) or "name" (unique name match) from tool arguments.
EntityId resolveEntity(const ToolContext& context, const Json& args, std::string* error) {
    if (context.scene == nullptr) {
        *error = "no scene";
        return kInvalidEntity;
    }
    if (has(args, "entity")) {
        EntityId id = 0;
        const std::string hex = args["entity"].is_string() ? args["entity"].get<std::string>() : std::string();
        if (!idFromHex(hex, &id) || !context.scene->contains(id)) {
            *error = "entity not found: " + hex;
            return kInvalidEntity;
        }
        return id;
    }
    if (has(args, "name")) {
        const std::string name = args["name"].get<std::string>();
        for (EntityId id : context.scene->allEntities()) {
            const Entity* entity = context.scene->find(id);
            if (entity != nullptr && entity->name == name) {
                return id;
            }
        }
        *error = "no entity named '" + name + "'";
        return kInvalidEntity;
    }
    if (context.selected != kInvalidEntity) {
        return context.selected;
    }
    *error = "missing 'entity' or 'name' argument";
    return kInvalidEntity;
}

std::string builtinMeshForName(const std::string& name) {
    if (name == "sphere") return "sphere";
    if (name == "plane") return "plane";
    if (name == "cylinder") return "cylinder";
    return "cube";
}

// Deterministic RNG for procedural placement tools (reproducible scenes).
class ToolRandom {
public:
    explicit ToolRandom(uint32_t seed) : state_(seed | 1u) {}
    float next() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return static_cast<float>(state_ & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }

private:
    uint32_t state_;
};

// --- object tools -------------------------------------------------------------
class CreateObjectTool : public Tool {
public:
    std::string name() const override { return "create_object"; }
    std::string description() const override {
        return "Creates a 3D object (cube, sphere, plane or cylinder) in the active scene with optional "
               "transform, colour and parent.";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties",
                     Json{{"name", stringSchema("Object name, e.g. 'House 01'")},
                          {"mesh", Json{{"type", "string"},
                                        {"enum", Json::array({"cube", "sphere", "plane", "cylinder"})},
                                        {"description", "Primitive mesh to use"}}},
                          {"position", vec3Schema("World position")},
                          {"rotation", vec3Schema("Euler rotation in degrees")},
                          {"scale", Json{{"type", "array"},
                                         {"items", Json{{"type", "number"}}},
                                         {"description", "Uniform scale or [x,y,z]"}}},
                          {"color", colorSchema("Base colour (linear 0..1 RGB)")},
                          {"parent", stringSchema("Parent entity id (hex)")}}},
                    {"required", Json::array({"name"})}};
    }
    AiPermissionMode minimumMode() const override { return AiPermissionMode::AutonomousScene; }

    ToolResult execute(ToolContext& context, const Json& args) override {
        if (!has(args, "name")) {
            return ToolResult::failure("'name' is required");
        }
        const std::string name = args["name"].get<std::string>();
        EntityId parent = kInvalidEntity;
        if (has(args, "parent")) {
            idFromHex(args["parent"].get<std::string>(), &parent);
        }
        const EntityId id = context.scene->createEntity(name, parent);
        Entity* entity = context.scene->find(id);
        if (entity == nullptr) {
            return ToolResult::failure("failed to create entity");
        }
        if (has(args, "position")) {
            entity->transform.position = readVec3(args["position"], glm::vec3(0.0f));
        }
        if (has(args, "rotation")) {
            entity->transform.setEulerDegrees(readVec3(args["rotation"], glm::vec3(0.0f)));
        }
        if (has(args, "scale")) {
            entity->transform.scale = glm::max(readVec3(args["scale"], glm::vec3(1.0f)), glm::vec3(0.0001f));
        }
        const std::string meshName = has(args, "mesh") ? args["mesh"].get<std::string>() : "cube";
        MeshRendererComponent renderer;
        renderer.meshAsset =
            context.assets != nullptr ? context.assets->registerBuiltinMesh(builtinMeshForName(meshName)) : 0;
        if (has(args, "color")) {
            PbrMaterial material;
            material.name = name + " Material";
            material.baseColor =
                glm::clamp(readVec3(args["color"], glm::vec3(0.8f)), glm::vec3(0.0f), glm::vec3(1.0f));
            material.roughness = 0.6f;
            renderer.materialAsset = context.scene->createMaterial(material.name, material);
        }
        entity->mesh = renderer;
        if (context.undo != nullptr) {
            context.undo->record(createEntityCommand(*context.scene, id));
        }
        Json data = entitySummary(*context.scene, id);
        data["meshAsset"] = entityHex(renderer.meshAsset);
        return ToolResult::success(data);
    }
};

class SetTransformTool : public Tool {
public:
    std::string name() const override { return "set_transform"; }
    std::string description() const override {
        return "Moves, rotates or scales an existing object. Only the provided components change.";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties",
                     Json{{"entity", stringSchema("Entity id (hex) or use name")},
                          {"name", stringSchema("Entity name")},
                          {"position", vec3Schema("New world position")},
                          {"rotation", vec3Schema("New euler rotation in degrees")},
                          {"scale", vec3Schema("New local scale")}}}};
    }

    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId id = resolveEntity(context, args, &error);
        if (id == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        Entity* entity = context.scene->find(id);
        const Json before = entity->toJson();
        if (has(args, "position")) {
            entity->transform.position = readVec3(args["position"], entity->transform.position);
        }
        if (has(args, "rotation")) {
            entity->transform.setEulerDegrees(readVec3(args["rotation"], entity->transform.eulerDegrees()));
        }
        if (has(args, "scale")) {
            entity->transform.scale =
                glm::max(readVec3(args["scale"], entity->transform.scale), glm::vec3(0.0001f));
        }
        context.scene->bumpRevision();
        if (context.undo != nullptr) {
            context.undo->record(editEntityCommand(*context.scene, id, before, "AI transform"));
        }
        return ToolResult::success(entitySummary(*context.scene, id));
    }
};

class RenameObjectTool : public Tool {
public:
    std::string name() const override { return "rename_object"; }
    std::string description() const override { return "Renames an object."; }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"entity", stringSchema("Entity id (hex)")},
                                        {"name", stringSchema("Current name")},
                                        {"newName", stringSchema("New name")}}},
                    {"required", Json::array({"newName"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId id = resolveEntity(context, args, &error);
        if (id == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        if (!has(args, "newName")) {
            return ToolResult::failure("'newName' is required");
        }
        const Json before = context.scene->find(id)->toJson();
        context.scene->renameEntity(id, args["newName"].get<std::string>());
        if (context.undo != nullptr) {
            context.undo->record(editEntityCommand(*context.scene, id, before, "AI rename"));
        }
        return ToolResult::success(entitySummary(*context.scene, id));
    }
};

class DeleteObjectTool : public Tool {
public:
    std::string name() const override { return "delete_object"; }
    std::string description() const override { return "Deletes an object and its children. Reversible with undo."; }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"entity", stringSchema("Entity id (hex)")},
                                        {"name", stringSchema("Entity name")}}}};
    }
    bool destructive() const override { return true; }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId id = resolveEntity(context, args, &error);
        if (id == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        const std::string entityName = context.scene->find(id)->name;
        const size_t affected = context.scene->subtree(id).size();
        auto command = deleteEntityCommand(*context.scene, id);
        context.scene->destroyEntity(id);
        if (context.undo != nullptr) {
            context.undo->record(std::move(command));
        }
        return ToolResult::success(Json{{"deleted", entityName}, {"entities", affected}});
    }
};

class DuplicateObjectTool : public Tool {
public:
    std::string name() const override { return "duplicate_object"; }
    std::string description() const override {
        return "Duplicates an object (with its children and components) and optionally offsets the copy.";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"entity", stringSchema("Entity id (hex)")},
                                        {"name", stringSchema("Entity name")},
                                        {"offset", vec3Schema("Offset for the duplicate")},
                                        {"newName", stringSchema("Name for the duplicate")}}}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId source = resolveEntity(context, args, &error);
        if (source == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        const glm::vec3 offset =
            has(args, "offset") ? readVec3(args["offset"], glm::vec3(0.0f)) : glm::vec3(0.0f);
        const std::vector<EntityId> originals = context.scene->subtree(source);
        std::map<EntityId, EntityId> remap;
        std::vector<EntityId> created;
        for (EntityId originalId : originals) {
            const Entity* original = context.scene->find(originalId);
            if (original == nullptr) {
                continue;
            }
            Entity copy = *original;
            copy.id = Ids::nextEntity();
            copy.children.clear();
            copy.runtimeHandle = 0;
            if (originalId == source) {
                copy.name = has(args, "newName") ? args["newName"].get<std::string>() : original->name + " copy";
                copy.transform.position += offset;
                copy.parent = original->parent;
            } else {
                const auto it = remap.find(original->parent);
                copy.parent = it != remap.end() ? it->second : original->parent;
            }
            remap[originalId] = copy.id;
            const EntityId newId = copy.id;
            if (!context.scene->insertEntity(std::move(copy))) {
                continue;
            }
            created.push_back(newId);
        }
        if (created.empty()) {
            return ToolResult::failure("nothing to duplicate");
        }
        if (context.undo != nullptr) {
            std::vector<std::unique_ptr<Command>> commands;
            for (EntityId id : created) {
                if (auto command = createEntityCommand(*context.scene, id)) {
                    commands.push_back(std::move(command));
                }
            }
            context.undo->pushComposite(*context.scene, "AI duplicate", std::move(commands));
        }
        return ToolResult::success(Json{{"created", created.size()}, {"entity", entityHex(created.front())}});
    }
};

class ListObjectsTool : public Tool {
public:
    std::string name() const override { return "list_objects"; }
    std::string description() const override {
        return "Lists every object in the scene with its id, name and components.";
    }
    Json parametersSchema() const override { return Json{{"type", "object"}, {"properties", Json::object()}}; }
    AiPermissionMode minimumMode() const override { return AiPermissionMode::Assisted; }
    ToolResult execute(ToolContext& context, const Json&) override {
        Json objects = Json::array();
        for (EntityId id : context.scene->allEntities()) {
            objects.push_back(entitySummary(*context.scene, id));
        }
        return ToolResult::success(Json{{"count", objects.size()}, {"objects", objects}});
    }
};

class DescribeSceneTool : public Tool {
public:
    std::string name() const override { return "describe_scene"; }
    std::string description() const override {
        return "Returns a structural summary of the scene: counts, lights, materials and bounds.";
    }
    Json parametersSchema() const override { return Json{{"type", "object"}, {"properties", Json::object()}}; }
    AiPermissionMode minimumMode() const override { return AiPermissionMode::Assisted; }
    ToolResult execute(ToolContext& context, const Json&) override {
        const Scene& scene = *context.scene;
        int meshes = 0;
        int lights = 0;
        int cameras = 0;
        int bodies = 0;
        int scripts = 0;
        for (EntityId id : scene.allEntities()) {
            const Entity* entity = scene.find(id);
            if (entity == nullptr) {
                continue;
            }
            meshes += entity->hasMesh() ? 1 : 0;
            lights += entity->hasLight() ? 1 : 0;
            cameras += entity->hasCamera() ? 1 : 0;
            bodies += entity->hasRigidBody() ? 1 : 0;
            scripts += entity->hasScript() ? 1 : 0;
        }
        const AABB bounds = scene.sceneBounds();
        Json data{{"name", scene.name()},
                  {"entities", scene.entityCount()},
                  {"meshes", meshes},
                  {"lights", lights},
                  {"cameras", cameras},
                  {"rigidBodies", bodies},
                  {"scripts", scripts},
                  {"materials", scene.materials().size()},
                  {"revision", scene.revision()},
                  {"environment", scene.environment().toJson()}};
        if (bounds.valid) {
            data["bounds"] = Json{{"min", {bounds.min.x, bounds.min.y, bounds.min.z}},
                                  {"max", {bounds.max.x, bounds.max.y, bounds.max.z}}};
        }
        return ToolResult::success(data);
    }
};

// --- material tools -----------------------------------------------------------
class CreateMaterialTool : public Tool {
public:
    std::string name() const override { return "create_material"; }
    std::string description() const override {
        return "Creates a PBR material (metallic/roughness) and optionally assigns it to an object.";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"name", stringSchema("Material name")},
                                        {"baseColor", colorSchema("Base colour")},
                                        {"metallic", numberSchema("Metallic 0..1", 0.0f, 1.0f)},
                                        {"roughness", numberSchema("Roughness 0..1", 0.0f, 1.0f)},
                                        {"emissive", colorSchema("Emissive colour")},
                                        {"emissiveStrength", numberSchema("Emissive strength", 0.0f, 20.0f)},
                                        {"assignTo", stringSchema("Entity id (hex) to assign to")}}},
                    {"required", Json::array({"name"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        if (!has(args, "name")) {
            return ToolResult::failure("'name' is required");
        }
        PbrMaterial material;
        material.name = args["name"].get<std::string>();
        if (has(args, "baseColor")) {
            material.baseColor = glm::clamp(readVec3(args["baseColor"], material.baseColor), glm::vec3(0.0f),
                                            glm::vec3(1.0f));
        }
        material.metallic = args.value("metallic", material.metallic);
        material.roughness = args.value("roughness", material.roughness);
        if (has(args, "emissive")) {
            material.emissive = glm::clamp(readVec3(args["emissive"], glm::vec3(0.0f)), glm::vec3(0.0f),
                                           glm::vec3(1.0f));
        }
        material.emissiveStrength = args.value("emissiveStrength", material.emissiveStrength);
        material.normalize();
        const AssetId materialId = context.scene->createMaterial(material.name, material);
        if (has(args, "assignTo")) {
            EntityId target = kInvalidEntity;
            if (idFromHex(args["assignTo"].get<std::string>(), &target)) {
                if (Entity* entity = context.scene->find(target)) {
                    if (!entity->mesh.has_value()) {
                        entity->mesh = MeshRendererComponent{};
                    }
                    const Json before = entity->toJson();
                    entity->mesh->materialAsset = materialId;
                    if (context.undo != nullptr) {
                        context.undo->record(
                            editEntityCommand(*context.scene, target, before, "AI assign material"));
                    }
                }
            }
        }
        if (context.undo != nullptr) {
            context.undo->record(std::make_unique<LambdaCommand>(
                "AI create material", [materialId, material](Scene& target) {
                    target.putMaterial(materialId, material);
                    target.bumpRevision();
                },
                [materialId](Scene& target) {
                    target.removeMaterial(materialId);
                    target.bumpRevision();
                }));
        }
        return ToolResult::success(Json{{"material", entityHex(materialId)}, {"name", material.name}});
    }
};

class SetMaterialPropertyTool : public Tool {
public:
    std::string name() const override { return "set_material_property"; }
    std::string description() const override {
        return "Edits a material property. Property is one of: baseColor, metallic, roughness, emissive, "
               "emissiveStrength, opacity.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"material", stringSchema("Material id (hex)")},
                  {"name", stringSchema("Material name")},
                  {"property",
                   Json{{"type", "string"},
                        {"enum", Json::array({"baseColor", "metallic", "roughness", "emissive",
                                              "emissiveStrength", "opacity"})}}},
                  {"value", Json{{"description", "Number or [r,g,b]"}}}}},
            {"required", Json::array({"property", "value"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        if (!has(args, "property") || !has(args, "value")) {
            return ToolResult::failure("'property' and 'value' are required");
        }
        AssetId materialId = 0;
        if (has(args, "material")) {
            idFromHex(args["material"].get<std::string>(), &materialId);
        } else if (has(args, "name")) {
            const std::string name = args["name"].get<std::string>();
            for (const auto& entry : context.scene->materials()) {
                if (entry.second.name == name) {
                    materialId = entry.first;
                    break;
                }
            }
        }
        PbrMaterial* material = context.scene->material(materialId);
        if (material == nullptr) {
            return ToolResult::failure("material not found");
        }
        const Json before = material->toJson();
        const std::string property = args["property"].get<std::string>();
        const Json& value = args["value"];
        if (property == "baseColor") {
            material->baseColor = glm::clamp(readVec3(value, material->baseColor), glm::vec3(0.0f), glm::vec3(1.0f));
        } else if (property == "emissive") {
            material->emissive = glm::clamp(readVec3(value, material->emissive), glm::vec3(0.0f), glm::vec3(1.0f));
        } else if (property == "metallic") {
            material->metallic = clampf(value.get<float>(), 0.0f, 1.0f);
        } else if (property == "roughness") {
            material->roughness = clampf(value.get<float>(), 0.045f, 1.0f);
        } else if (property == "emissiveStrength") {
            material->emissiveStrength = clampf(value.get<float>(), 0.0f, 20.0f);
        } else if (property == "opacity") {
            material->opacity = clampf(value.get<float>(), 0.0f, 1.0f);
        } else {
            return ToolResult::failure("unsupported property: " + property);
        }
        material->normalize();
        if (context.undo != nullptr) {
            context.undo->record(editSceneMaterialCommand(*context.scene, materialId, before, "AI material edit"));
        }
        return ToolResult::success(Json{{"material", entityHex(materialId)}, {"property", property}});
    }
};

class AssignMaterialTool : public Tool {
public:
    std::string name() const override { return "assign_material"; }
    std::string description() const override { return "Assigns an existing material to an object."; }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"entity", stringSchema("Entity id (hex)")},
                                        {"name", stringSchema("Entity name")},
                                        {"material", stringSchema("Material id (hex)")}}},
                    {"required", Json::array({"material"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId id = resolveEntity(context, args, &error);
        if (id == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        AssetId materialId = 0;
        if (!has(args, "material") || !idFromHex(args["material"].get<std::string>(), &materialId) ||
            context.scene->material(materialId) == nullptr) {
            return ToolResult::failure("material not found");
        }
        Entity* entity = context.scene->find(id);
        const Json before = entity->toJson();
        if (!entity->mesh.has_value()) {
            entity->mesh = MeshRendererComponent{};
        }
        entity->mesh->materialAsset = materialId;
        if (context.undo != nullptr) {
            context.undo->record(editEntityCommand(*context.scene, id, before, "AI assign material"));
        }
        return ToolResult::success(Json{{"entity", entityHex(id)}, {"material", entityHex(materialId)}});
    }
};

// --- lighting ----------------------------------------------------------------
class AddLightTool : public Tool {
public:
    std::string name() const override { return "add_light"; }
    std::string description() const override {
        return "Adds a directional, point or spot light with colour, intensity, range and shadow support.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"name", stringSchema("Light name")},
                  {"type", Json{{"type", "string"},
                                {"enum", Json::array({"directional", "point", "spot"})},
                                {"description", "Light type"}}},
                  {"position", vec3Schema("World position")},
                  {"rotation", vec3Schema("Euler rotation (direction for directional lights)")},
                  {"color", colorSchema("Light colour")},
                  {"intensity", numberSchema("Intensity", 0.0f, 100000.0f)},
                  {"range", numberSchema("Range for point/spot lights", 0.01f, 10000.0f)},
                  {"castShadow", Json{{"type", "boolean"}}},
                  {"spotAngle", numberSchema("Spot cone angle in degrees", 1.0f, 179.0f)}}},
            {"required", Json::array({"type"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        const std::string typeName = args.value("type", "point");
        LightComponent light;
        light.type = typeName == "directional" ? LightType::Directional
                                               : (typeName == "spot" ? LightType::Spot : LightType::Point);
        light.color = has(args, "color")
                          ? glm::clamp(readVec3(args["color"], glm::vec3(1.0f)), glm::vec3(0.0f), glm::vec3(1.0f))
                          : glm::vec3(1.0f);
        light.intensity = args.value("intensity", light.type == LightType::Directional ? 3.0f : 8.0f);
        light.range = args.value("range", 12.0f);
        light.spotAngleDegrees = args.value("spotAngle", 45.0f);
        light.castShadow = args.value("castShadow", light.type == LightType::Directional);

        const std::string defaultName = light.type == LightType::Directional
                                            ? "Sun"
                                            : (light.type == LightType::Spot ? "Spot Light" : "Point Light");
        const std::string name = args.value("name", defaultName);
        const EntityId id = context.scene->createEntity(name);
        Entity* entity = context.scene->find(id);
        if (entity == nullptr) {
            return ToolResult::failure("failed to create light entity");
        }
        entity->light = light;
        if (has(args, "position")) {
            entity->transform.position = readVec3(args["position"], glm::vec3(0.0f));
        }
        if (has(args, "rotation")) {
            entity->transform.setEulerDegrees(readVec3(args["rotation"], glm::vec3(0.0f)));
        }
        // A directional light's local -Z axis defines the sun direction.
        if (light.type == LightType::Directional) {
            const glm::vec3 forward = glm::normalize(entity->transform.rotation * glm::vec3(0.0f, 0.0f, -1.0f));
            context.scene->environment().sun.direction = forward;
            context.scene->environment().sun.color = light.color;
            context.scene->environment().sun.intensity = light.intensity;
            context.scene->environment().sun.castShadow = light.castShadow;
        }
        if (context.undo != nullptr) {
            context.undo->record(createEntityCommand(*context.scene, id));
        }
        return ToolResult::success(entitySummary(*context.scene, id));
    }
};

class SetLightPropertyTool : public Tool {
public:
    std::string name() const override { return "set_light_property"; }
    std::string description() const override {
        return "Changes a light property: color, intensity, range, type, castShadow, spotAngle.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"entity", stringSchema("Light entity id (hex)")},
                  {"name", stringSchema("Light name")},
                  {"property",
                   Json{{"type", "string"},
                        {"enum",
                         Json::array({"color", "intensity", "range", "type", "castShadow", "spotAngle"})}}},
                  {"value", Json{{"description", "New value (number, string, boolean or [r,g,b])"}}}}},
            {"required", Json::array({"property", "value"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId id = resolveEntity(context, args, &error);
        if (id == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        Entity* entity = context.scene->find(id);
        if (!entity->light.has_value()) {
            return ToolResult::failure("entity has no light component");
        }
        const Json before = entity->toJson();
        const std::string property = args.value("property", "");
        const Json& value = args["value"];
        if (property == "color") {
            entity->light->color = glm::clamp(readVec3(value, glm::vec3(1.0f)), glm::vec3(0.0f), glm::vec3(1.0f));
        } else if (property == "intensity") {
            entity->light->intensity = clampf(value.get<float>(), 0.0f, 100000.0f);
        } else if (property == "range") {
            entity->light->range = clampf(value.get<float>(), 0.01f, 10000.0f);
        } else if (property == "castShadow") {
            entity->light->castShadow = value.get<bool>();
        } else if (property == "spotAngle") {
            entity->light->spotAngleDegrees = clampf(value.get<float>(), 1.0f, 179.0f);
        } else if (property == "type") {
            const std::string typeName = value.get<std::string>();
            entity->light->type = typeName == "directional" ? LightType::Directional
                                                            : (typeName == "spot" ? LightType::Spot
                                                                                  : LightType::Point);
        } else {
            return ToolResult::failure("unsupported light property: " + property);
        }
        if (entity->light->type == LightType::Directional) {
            context.scene->environment().sun.color = entity->light->color;
            context.scene->environment().sun.intensity = entity->light->intensity;
            context.scene->environment().sun.castShadow = entity->light->castShadow;
        }
        context.scene->bumpRevision();
        if (context.undo != nullptr) {
            context.undo->record(editEntityCommand(*context.scene, id, before, "AI light edit"));
        }
        return ToolResult::success(entitySummary(*context.scene, id));
    }
};

class SetEnvironmentTool : public Tool {
public:
    std::string name() const override { return "set_environment"; }
    std::string description() const override {
        return "Configures the scene environment: sky colours, ambient intensity, exposure, sun direction/"
               "colour/intensity and shadows.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"skyTop", colorSchema("Zenith colour")},
                  {"skyHorizon", colorSchema("Horizon colour")},
                  {"groundColor", colorSchema("Ambient ground colour")},
                  {"ambientIntensity", numberSchema("Ambient light multiplier", 0.0f, 4.0f)},
                  {"exposure", numberSchema("Camera exposure", 0.05f, 8.0f)},
                  {"sunDirection", vec3Schema("Direction the sunlight travels")},
                  {"sunColor", colorSchema("Sun colour")},
                  {"sunIntensity", numberSchema("Sun intensity", 0.0f, 100.0f)},
                  {"shadows", Json{{"type", "boolean"}}}}},
            {"required", Json::array()}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        const Json before = context.scene->environment().toJson();
        SceneEnvironment env = context.scene->environment();
        if (has(args, "skyTop")) {
            env.skyTop = glm::clamp(readVec3(args["skyTop"], env.skyTop), glm::vec3(0.0f), glm::vec3(1.0f));
        }
        if (has(args, "skyHorizon")) {
            env.skyHorizon =
                glm::clamp(readVec3(args["skyHorizon"], env.skyHorizon), glm::vec3(0.0f), glm::vec3(1.0f));
        }
        if (has(args, "groundColor")) {
            env.groundColor =
                glm::clamp(readVec3(args["groundColor"], env.groundColor), glm::vec3(0.0f), glm::vec3(1.0f));
        }
        env.ambientIntensity = args.value("ambientIntensity", env.ambientIntensity);
        env.exposure = args.value("exposure", env.exposure);
        if (has(args, "sunDirection")) {
            env.sun.direction = glm::normalize(readVec3(args["sunDirection"], env.sun.direction));
        }
        if (has(args, "sunColor")) {
            env.sun.color = glm::clamp(readVec3(args["sunColor"], env.sun.color), glm::vec3(0.0f), glm::vec3(1.0f));
        }
        env.sun.intensity = args.value("sunIntensity", env.sun.intensity);
        if (has(args, "shadows")) {
            env.shadowsEnabled = args["shadows"].get<bool>();
            env.sun.castShadow = env.shadowsEnabled;
        }
        context.scene->setEnvironment(env);
        if (context.undo != nullptr) {
            context.undo->record(editEnvironmentCommand(*context.scene, before, "AI environment"));
        }
        return ToolResult::success(env.toJson());
    }
};

// --- environment generation ---------------------------------------------------
class GenerateTerrainTool : public Tool {
public:
    std::string name() const override { return "generate_terrain"; }
    std::string description() const override {
        return "Generates a height-field terrain mesh from seeded fractal noise and adds it to the scene.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"name", stringSchema("Terrain object name")},
                  {"resolution", numberSchema("Grid resolution (vertices per side)", 4.0f, 256.0f)},
                  {"size", numberSchema("Terrain size in world units", 1.0f, 2000.0f)},
                  {"amplitude", numberSchema("Peak height", 0.0f, 400.0f)},
                  {"seed", numberSchema("Random seed", 0.0f, 4294967295.0f)},
                  {"octaves", numberSchema("Noise octaves", 1.0f, 8.0f)},
                  {"position", vec3Schema("Placement offset")},
                  {"color", colorSchema("Terrain base colour")}}}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        if (context.assets == nullptr) {
            return ToolResult::failure("no asset database");
        }
        const int resolution = static_cast<int>(args.value("resolution", 65.0f));
        const float size = args.value("size", 120.0f);
        const float amplitude = args.value("amplitude", 10.0f);
        const uint32_t seed = static_cast<uint32_t>(args.value("seed", 1337.0f));
        const int octaves = static_cast<int>(args.value("octaves", 4.0f));
        const std::string name = args.value("name", "Terrain");
        MeshData mesh = procedural::terrain(resolution, size, amplitude, seed, octaves);
        const AssetId meshAsset = context.assets->registerGeneratedMesh(name + " Mesh", std::move(mesh));
        const EntityId id = context.scene->createEntity(name);
        Entity* entity = context.scene->find(id);
        if (entity == nullptr) {
            return ToolResult::failure("failed to create terrain entity");
        }
        MeshRendererComponent renderer;
        renderer.meshAsset = meshAsset;
        renderer.castShadow = false;
        PbrMaterial material;
        material.name = name + " Material";
        material.baseColor =
            has(args, "color")
                ? glm::clamp(readVec3(args["color"], glm::vec3(0.35f, 0.42f, 0.28f)), glm::vec3(0.0f), glm::vec3(1.0f))
                : glm::vec3(0.35f, 0.42f, 0.28f);
        material.roughness = 0.95f;
        renderer.materialAsset = context.scene->createMaterial(material.name, material);
        entity->mesh = renderer;
        if (has(args, "position")) {
            entity->transform.position = readVec3(args["position"], glm::vec3(0.0f));
        }
        if (context.undo != nullptr) {
            context.undo->record(createEntityCommand(*context.scene, id));
        }
        const AssetRecord* record = context.assets->find(meshAsset);
        return ToolResult::success(Json{{"entity", entityHex(id)},
                                        {"mesh", entityHex(meshAsset)},
                                        {"vertices", record != nullptr ? record->metadata.value("vertices", 0) : 0},
                                        {"triangles",
                                         record != nullptr ? record->metadata.value("triangles", 0) : 0}});
    }
};

class ScatterVegetationTool : public Tool {
public:
    std::string name() const override { return "scatter_vegetation"; }
    std::string description() const override {
        return "Places trees (trunk + crown) or rocks in a disc around a centre point, using a "
               "deterministic seed.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"count", numberSchema("How many instances (max 200)", 1.0f, 200.0f)},
                  {"center", vec3Schema("Centre of the area")},
                  {"radius", numberSchema("Placement radius", 0.5f, 500.0f)},
                  {"seed", numberSchema("Random seed", 0.0f, 4294967295.0f)},
                  {"minScale", numberSchema("Minimum scale", 0.1f, 20.0f)},
                  {"maxScale", numberSchema("Maximum scale", 0.1f, 20.0f)},
                  {"kind", Json{{"type", "string"}, {"enum", Json::array({"tree", "rock"})}}},
                  {"crownColor", colorSchema("Foliage colour")},
                  {"trunkColor", colorSchema("Trunk colour")}}}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        if (context.assets == nullptr) {
            return ToolResult::failure("no asset database");
        }
        const int count = std::clamp(static_cast<int>(args.value("count", 20.0f)), 1, 200);
        const glm::vec3 center = has(args, "center") ? readVec3(args["center"], glm::vec3(0.0f)) : glm::vec3(0.0f);
        const float radius = args.value("radius", 20.0f);
        const uint32_t seed = static_cast<uint32_t>(args.value("seed", 7.0f));
        const float minScale = args.value("minScale", 0.8f);
        const float maxScale = std::max(minScale, args.value("maxScale", 1.8f));
        const std::string kind = args.value("kind", "tree");
        ToolRandom random(seed);

        const glm::vec3 crownColor = has(args, "crownColor")
                                         ? readVec3(args["crownColor"], glm::vec3(0.18f, 0.42f, 0.16f))
                                         : glm::vec3(0.18f, 0.42f, 0.16f);
        const glm::vec3 trunkColor = has(args, "trunkColor")
                                         ? readVec3(args["trunkColor"], glm::vec3(0.32f, 0.22f, 0.13f))
                                         : glm::vec3(0.32f, 0.22f, 0.13f);
        PbrMaterial crownMaterial;
        crownMaterial.name = "Foliage";
        crownMaterial.baseColor = crownColor;
        crownMaterial.roughness = 0.9f;
        const AssetId crownMaterialId = context.scene->createMaterial(crownMaterial.name, crownMaterial);
        PbrMaterial trunkMaterial;
        trunkMaterial.name = "Bark";
        trunkMaterial.baseColor = trunkColor;
        trunkMaterial.roughness = 0.95f;
        const AssetId trunkMaterialId = context.scene->createMaterial(trunkMaterial.name, trunkMaterial);

        const AssetId sphereAsset = context.assets->registerBuiltinMesh("sphere");
        const AssetId cylinderAsset = context.assets->registerBuiltinMesh("cylinder");
        const EntityId root = context.scene->createEntity(kind == "rock" ? "Rocks" : "Trees");
        std::vector<EntityId> created{root};
        for (int i = 0; i < count; ++i) {
            const float angle = random.range(0.0f, kTwoPi);
            const float distance = radius * std::sqrt(random.next());
            const glm::vec3 position =
                center + glm::vec3(std::cos(angle) * distance, 0.0f, std::sin(angle) * distance);
            const float scale = random.range(minScale, maxScale);
            if (kind == "rock") {
                const EntityId rock = context.scene->createEntity("Rock " + std::to_string(i + 1), root);
                if (Entity* entity = context.scene->find(rock)) {
                    entity->transform.position = position + glm::vec3(0.0f, scale * 0.3f, 0.0f);
                    entity->transform.scale =
                        glm::vec3(scale * random.range(0.7f, 1.4f), scale * random.range(0.5f, 0.9f),
                                  scale * random.range(0.7f, 1.4f));
                    entity->transform.setEulerDegrees(glm::vec3(0.0f, random.range(0.0f, 360.0f), 0.0f));
                    MeshRendererComponent renderer;
                    renderer.meshAsset = sphereAsset;
                    renderer.materialAsset = trunkMaterialId;
                    entity->mesh = renderer;
                }
                created.push_back(rock);
                continue;
            }
            const EntityId tree = context.scene->createEntity("Tree " + std::to_string(i + 1), root);
            if (Entity* entity = context.scene->find(tree)) {
                entity->transform.position = position;
                entity->transform.scale = glm::vec3(scale);
                entity->transform.setEulerDegrees(glm::vec3(0.0f, random.range(0.0f, 360.0f), 0.0f));
            }
            created.push_back(tree);
            const EntityId trunk = context.scene->createEntity("Trunk", tree);
            if (Entity* entity = context.scene->find(trunk)) {
                entity->transform.position = glm::vec3(0.0f, 1.1f, 0.0f);
                entity->transform.scale = glm::vec3(0.28f, 2.2f, 0.28f);
                MeshRendererComponent renderer;
                renderer.meshAsset = cylinderAsset;
                renderer.materialAsset = trunkMaterialId;
                entity->mesh = renderer;
            }
            created.push_back(trunk);
            const EntityId crown = context.scene->createEntity("Crown", tree);
            if (Entity* entity = context.scene->find(crown)) {
                entity->transform.position = glm::vec3(0.0f, 2.9f, 0.0f);
                entity->transform.scale = glm::vec3(2.2f, 1.9f, 2.2f);
                MeshRendererComponent renderer;
                renderer.meshAsset = sphereAsset;
                renderer.materialAsset = crownMaterialId;
                entity->mesh = renderer;
            }
            created.push_back(crown);
        }
        if (context.undo != nullptr) {
            std::vector<std::unique_ptr<Command>> commands;
            for (EntityId id : created) {
                if (auto command = createEntityCommand(*context.scene, id)) {
                    commands.push_back(std::move(command));
                }
            }
            context.undo->pushComposite(*context.scene, "AI scatter vegetation", std::move(commands));
        }
        return ToolResult::success(
            Json{{"root", entityHex(root)}, {"instances", count}, {"entities", created.size()}});
    }
};

// --- gameplay ----------------------------------------------------------------
class CreateCameraTool : public Tool {
public:
    std::string name() const override { return "create_camera"; }
    std::string description() const override {
        return "Creates a camera entity. Setting primary=true makes it the scene's main camera.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"name", stringSchema("Camera name")},
                  {"position", vec3Schema("World position")},
                  {"rotation", vec3Schema("Euler rotation in degrees")},
                  {"fovY", numberSchema("Vertical field of view", 10.0f, 140.0f)},
                  {"primary", Json{{"type", "boolean"}}}}}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        const EntityId id = context.scene->createEntity(args.value("name", "Camera"));
        Entity* entity = context.scene->find(id);
        if (entity == nullptr) {
            return ToolResult::failure("failed to create camera");
        }
        CameraComponent camera;
        camera.fovYDegrees = args.value("fovY", 60.0f);
        camera.primary = args.value("primary", true);
        entity->camera = camera;
        if (has(args, "position")) {
            entity->transform.position = readVec3(args["position"], glm::vec3(0.0f));
        }
        if (has(args, "rotation")) {
            entity->transform.setEulerDegrees(readVec3(args["rotation"], glm::vec3(0.0f)));
        }
        if (camera.primary) {
            for (EntityId other : context.scene->allEntities()) {
                if (other == id) {
                    continue;
                }
                Entity* node = context.scene->find(other);
                if (node != nullptr && node->camera.has_value()) {
                    node->camera->primary = false;
                }
            }
        }
        if (context.undo != nullptr) {
            context.undo->record(createEntityCommand(*context.scene, id));
        }
        return ToolResult::success(entitySummary(*context.scene, id));
    }
};

class CreatePlayerControllerTool : public Tool {
public:
    std::string name() const override { return "create_player_controller"; }
    std::string description() const override {
        return "Creates a player: a dynamic rigid body with a box collider plus a child camera, ready for "
               "scripting.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"name", stringSchema("Player name")},
                  {"position", vec3Schema("Spawn position")},
                  {"height", numberSchema("Player height", 0.4f, 4.0f)},
                  {"radius", numberSchema("Player radius", 0.15f, 2.0f)},
                  {"mass", numberSchema("Body mass", 0.1f, 500.0f)},
                  {"cameraHeight", numberSchema("Camera eye height", 0.0f, 5.0f)}}}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        const std::string name = args.value("name", "Player");
        const EntityId id = context.scene->createEntity(name);
        Entity* player = context.scene->find(id);
        if (player == nullptr) {
            return ToolResult::failure("failed to create player");
        }
        const float height = args.value("height", 1.8f);
        const float radius = args.value("radius", 0.35f);
        player->transform.position =
            has(args, "position") ? readVec3(args["position"], glm::vec3(0.0f, height * 0.5f, 0.0f))
                                 : glm::vec3(0.0f, height * 0.5f, 0.0f);
        RigidBodyComponent body;
        body.bodyType = BodyType::DynamicBody;
        body.shape = ColliderShape::Box;
        body.halfExtents = glm::vec3(radius, height * 0.5f, radius);
        body.mass = args.value("mass", 70.0f);
        body.friction = 0.9f;
        body.restitution = 0.0f;
        body.useGravity = true;
        player->rigidBody = body;
        MeshRendererComponent renderer;
        renderer.meshAsset = context.assets != nullptr ? context.assets->registerBuiltinMesh("cylinder") : 0;
        PbrMaterial material;
        material.name = "Player Material";
        material.baseColor = glm::vec3(0.25f, 0.45f, 0.95f);
        renderer.materialAsset = context.scene->createMaterial(material.name, material);
        renderer.castShadow = false;
        player->mesh = renderer;

        const EntityId cameraId = context.scene->createEntity("Player Camera", id);
        if (Entity* cameraEntity = context.scene->find(cameraId)) {
            cameraEntity->transform.position = glm::vec3(0.0f, args.value("cameraHeight", height * 0.45f), 0.0f);
            CameraComponent camera;
            camera.fovYDegrees = 70.0f;
            camera.primary = true;
            cameraEntity->camera = camera;
        }
        for (EntityId other : context.scene->allEntities()) {
            Entity* node = context.scene->find(other);
            if (node != nullptr && node->camera.has_value() && other != cameraId) {
                node->camera->primary = false;
            }
        }
        if (context.undo != nullptr) {
            std::vector<std::unique_ptr<Command>> commands;
            if (auto command = createEntityCommand(*context.scene, cameraId)) {
                commands.push_back(std::move(command));
            }
            if (auto command = createEntityCommand(*context.scene, id)) {
                commands.push_back(std::move(command));
            }
            context.undo->pushComposite(*context.scene, "AI player controller", std::move(commands));
        }
        return ToolResult::success(Json{{"entity", entityHex(id)}, {"camera", entityHex(cameraId)}});
    }
};

class AttachScriptTool : public Tool {
public:
    std::string name() const override { return "attach_script"; }
    std::string description() const override {
        return "Attaches a Lua script (project-relative path) to an object.";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"entity", stringSchema("Entity id (hex)")},
                                        {"name", stringSchema("Entity name")},
                                        {"scriptPath", stringSchema("e.g. scripts/player.lua")}}},
                    {"required", Json::array({"scriptPath"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId id = resolveEntity(context, args, &error);
        if (id == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        if (!has(args, "scriptPath")) {
            return ToolResult::failure("'scriptPath' is required");
        }
        const std::string path = args["scriptPath"].get<std::string>();
        if (context.projectFiles != nullptr && !context.projectFiles->exists(path)) {
            return ToolResult::failure("script file not found in project: " + path);
        }
        Entity* entity = context.scene->find(id);
        const Json before = entity->toJson();
        ScriptComponent script;
        script.scriptPath = path;
        entity->script = script;
        if (context.undo != nullptr) {
            context.undo->record(editEntityCommand(*context.scene, id, before, "AI attach script"));
        }
        return ToolResult::success(Json{{"entity", entityHex(id)}, {"script", path}});
    }
};

class SetPhysicsPropertyTool : public Tool {
public:
    std::string name() const override { return "set_physics_property"; }
    std::string description() const override {
        return "Configures a rigid body: bodyType (static/dynamic/kinematic), mass, friction, restitution, "
               "shape (box/sphere), halfExtents, radius, useGravity.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"entity", stringSchema("Entity id (hex)")},
                  {"name", stringSchema("Entity name")},
                  {"property",
                   Json{{"type", "string"},
                        {"enum", Json::array({"bodyType", "mass", "friction", "restitution", "shape",
                                              "halfExtents", "radius", "useGravity"})}}},
                  {"value", Json{{"description", "New value"}}}}},
            {"required", Json::array({"property", "value"})}};
    }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string error;
        const EntityId id = resolveEntity(context, args, &error);
        if (id == kInvalidEntity) {
            return ToolResult::failure(error);
        }
        Entity* entity = context.scene->find(id);
        if (!entity->rigidBody.has_value()) {
            return ToolResult::failure("entity has no rigid body component");
        }
        const Json before = entity->toJson();
        const std::string property = args.value("property", "");
        const Json& value = args["value"];
        RigidBodyComponent& body = *entity->rigidBody;
        if (property == "bodyType") {
            const std::string typeName = value.get<std::string>();
            body.bodyType = typeName == "dynamic" ? BodyType::DynamicBody
                                                  : (typeName == "kinematic" ? BodyType::KinematicBody
                                                                             : BodyType::StaticBody);
        } else if (property == "mass") {
            body.mass = std::max(0.001f, value.get<float>());
        } else if (property == "friction") {
            body.friction = clampf(value.get<float>(), 0.0f, 2.0f);
        } else if (property == "restitution") {
            body.restitution = clampf(value.get<float>(), 0.0f, 1.0f);
        } else if (property == "shape") {
            body.shape = value.get<std::string>() == "sphere" ? ColliderShape::Sphere : ColliderShape::Box;
        } else if (property == "halfExtents") {
            body.halfExtents = glm::max(readVec3(value, body.halfExtents), glm::vec3(0.001f));
        } else if (property == "radius") {
            body.radius = std::max(0.001f, value.get<float>());
        } else if (property == "useGravity") {
            body.useGravity = value.get<bool>();
        } else {
            return ToolResult::failure("unsupported physics property: " + property);
        }
        context.scene->bumpRevision();
        if (context.undo != nullptr) {
            context.undo->record(editEntityCommand(*context.scene, id, before, "AI physics edit"));
        }
        return ToolResult::success(entitySummary(*context.scene, id));
    }
};

// --- project file tools -------------------------------------------------------
bool sanitizeProjectPath(const std::string& input, std::string* out) {
    if (input.empty() || input.size() > 512) {
        return false;
    }
    if (input.front() == '/' || input.find('\\') != std::string::npos || input.find("..") != std::string::npos) {
        return false;
    }
    for (char c : input) {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                             c == '_' || c == '-' || c == '.' || c == '/';
        if (!allowed) {
            return false;
        }
    }
    if (out != nullptr) {
        *out = input;
    }
    return true;
}

bool extensionAllowedForWrites(const std::string& path) {
    static const std::set<std::string> kAllowed = {"lua", "json", "bsn", "md",   "txt",
                                                   "glsl", "vert", "frag", "shader"};
    return kAllowed.count(FileSystem::extensionOf(path)) > 0;
}

class ReadProjectFileTool : public Tool {
public:
    std::string name() const override { return "read_project_file"; }
    std::string description() const override {
        return "Reads a UTF-8 text file from the project (scripts, scene files, docs).";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"path", stringSchema("Project-relative path")}}},
                    {"required", Json::array({"path"})}};
    }
    AiPermissionMode minimumMode() const override { return AiPermissionMode::Assisted; }
    bool needsProjectFiles() const override { return true; }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string path;
        if (!sanitizeProjectPath(args.value("path", ""), &path)) {
            return ToolResult::failure("invalid path");
        }
        std::string content;
        if (!context.projectFiles->readText(path, &content)) {
            return ToolResult::failure("file not found: " + path);
        }
        if (content.size() > 256 * 1024) {
            content = content.substr(0, 256 * 1024);
        }
        return ToolResult::success(Json{{"path", path}, {"content", content}});
    }
};

class ListProjectFilesTool : public Tool {
public:
    std::string name() const override { return "list_project_files"; }
    std::string description() const override {
        return "Lists files inside a project directory (default: project root).";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"directory", stringSchema("Project-relative directory")}}}};
    }
    AiPermissionMode minimumMode() const override { return AiPermissionMode::Assisted; }
    bool needsProjectFiles() const override { return true; }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string directory;
        if (has(args, "directory") && !sanitizeProjectPath(args["directory"].get<std::string>(), &directory)) {
            return ToolResult::failure("invalid directory");
        }
        return ToolResult::success(
            Json{{"directory", directory}, {"entries", context.projectFiles->list(directory)}});
    }
};

class WriteProjectFileTool : public Tool {
public:
    std::string name() const override { return "write_project_file"; }
    std::string description() const override {
        return "Creates or overwrites a project text file (Lua scripts, JSON, markdown, GLSL). "
               "Only project-relative paths with allowed extensions are accepted.";
    }
    Json parametersSchema() const override {
        return Json{{"type", "object"},
                    {"properties", Json{{"path", stringSchema("Project-relative path")},
                                        {"content", stringSchema("UTF-8 file content")}}},
                    {"required", Json::array({"path", "content"})}};
    }
    AiPermissionMode minimumMode() const override { return AiPermissionMode::AutonomousProject; }
    bool needsProjectFiles() const override { return true; }
    ToolResult execute(ToolContext& context, const Json& args) override {
        std::string path;
        if (!sanitizeProjectPath(args.value("path", ""), &path)) {
            return ToolResult::failure("invalid path");
        }
        if (!extensionAllowedForWrites(path)) {
            return ToolResult::failure("file type not allowed for AI writes: " + path);
        }
        const std::string content = args.value("content", "");
        if (content.size() > 512 * 1024) {
            return ToolResult::failure("file too large (limit 512 KiB)");
        }
        const bool existed = context.projectFiles->exists(path);
        std::string previous;
        if (existed) {
            context.projectFiles->readText(path, &previous);
        }
        if (!context.projectFiles->writeText(path, content)) {
            return ToolResult::failure("write failed: " + path);
        }
        if (context.undo != nullptr) {
            FileSystem* fs = context.projectFiles;
            context.undo->record(std::make_unique<LambdaCommand>(
                "AI write " + path,
                [fs, path, content](Scene&) { fs->writeText(path, content); },
                [fs, path, previous, existed](Scene&) {
                    if (existed) {
                        fs->writeText(path, previous);
                    } else {
                        fs->writeText(path, "");
                    }
                }));
        }
        return ToolResult::success(Json{{"path", path}, {"bytes", content.size()}, {"created", !existed}});
    }
};

class CreateScriptTool : public Tool {
public:
    std::string name() const override { return "create_script"; }
    std::string description() const override {
        return "Creates a Lua gameplay script in scripts/<name>.lua and optionally attaches it to an object.";
    }
    Json parametersSchema() const override {
        return Json{
            {"type", "object"},
            {"properties",
             Json{{"name", stringSchema("Script name (no extension)")},
                  {"content", stringSchema("Lua source code")},
                  {"attachTo", stringSchema("Entity id (hex) to attach the script to")}}},
            {"required", Json::array({"name", "content"})}};
    }
    AiPermissionMode minimumMode() const override { return AiPermissionMode::AutonomousProject; }
    bool needsProjectFiles() const override { return true; }
    ToolResult execute(ToolContext& context, const Json& args) override {
        const std::string base = args.value("name", "");
        if (base.find('/') != std::string::npos) {
            return ToolResult::failure("script name must not contain '/'");
        }
        const std::string path = "scripts/" + base + ".lua";
        std::string sanitized;
        if (!sanitizeProjectPath(path, &sanitized)) {
            return ToolResult::failure("invalid script name");
        }
        const std::string content = args.value("content", "");
        if (content.empty()) {
            return ToolResult::failure("script content is empty");
        }
        if (!context.projectFiles->writeText(path, content)) {
            return ToolResult::failure("failed to write " + path);
        }
        Json data{{"path", path}, {"bytes", content.size()}};
        if (has(args, "attachTo")) {
            EntityId target = kInvalidEntity;
            if (idFromHex(args["attachTo"].get<std::string>(), &target)) {
                if (Entity* entity = context.scene->find(target)) {
                    const Json before = entity->toJson();
                    ScriptComponent script;
                    script.scriptPath = path;
                    entity->script = script;
                    if (context.undo != nullptr) {
                        context.undo->record(editEntityCommand(*context.scene, target, before, "AI attach script"));
                    }
                    data["attachedTo"] = entityHex(target);
                }
            }
        }
        return ToolResult::success(data);
    }
};

}  // namespace

ToolRegistry createDefaultToolRegistry() {
    ToolRegistry registry;
    registry.add(std::make_unique<CreateObjectTool>());
    registry.add(std::make_unique<SetTransformTool>());
    registry.add(std::make_unique<RenameObjectTool>());
    registry.add(std::make_unique<DeleteObjectTool>());
    registry.add(std::make_unique<DuplicateObjectTool>());
    registry.add(std::make_unique<ListObjectsTool>());
    registry.add(std::make_unique<DescribeSceneTool>());
    registry.add(std::make_unique<CreateMaterialTool>());
    registry.add(std::make_unique<SetMaterialPropertyTool>());
    registry.add(std::make_unique<AssignMaterialTool>());
    registry.add(std::make_unique<AddLightTool>());
    registry.add(std::make_unique<SetLightPropertyTool>());
    registry.add(std::make_unique<SetEnvironmentTool>());
    registry.add(std::make_unique<GenerateTerrainTool>());
    registry.add(std::make_unique<ScatterVegetationTool>());
    registry.add(std::make_unique<CreateCameraTool>());
    registry.add(std::make_unique<CreatePlayerControllerTool>());
    registry.add(std::make_unique<AttachScriptTool>());
    registry.add(std::make_unique<SetPhysicsPropertyTool>());
    registry.add(std::make_unique<ReadProjectFileTool>());
    registry.add(std::make_unique<ListProjectFilesTool>());
    registry.add(std::make_unique<WriteProjectFileTool>());
    registry.add(std::make_unique<CreateScriptTool>());
    BURHAN_INFO(kTag, "registered " << registry.size() << " AI tools");
    return registry;
}

}  // namespace burhan
