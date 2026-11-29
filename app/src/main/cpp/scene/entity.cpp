#include "scene/entity.hpp"

namespace burhan {
namespace {
glm::vec3 vec3From(const Json& j, const char* key, glm::vec3 fallback) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() < 3) {
        return fallback;
    }
    return glm::vec3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
}

Json vec3To(const glm::vec3& v) { return Json::array({v.x, v.y, v.z}); }

AssetId assetFrom(const Json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_string()) {
        return 0;
    }
    AssetId id = 0;
    return idFromHex(it->get<std::string>(), &id) ? id : 0;
}

Json assetTo(AssetId id) { return id == 0 ? Json(std::string()) : Json(idToHex(id)); }
}  // namespace

Json MeshRendererComponent::toJson() const {
    return Json{{"meshAsset", assetTo(meshAsset)},
                {"materialAsset", assetTo(materialAsset)},
                {"castShadow", castShadow},
                {"visible", visible}};
}

MeshRendererComponent MeshRendererComponent::fromJson(const Json& j) {
    MeshRendererComponent c;
    c.meshAsset = assetFrom(j, "meshAsset");
    c.materialAsset = assetFrom(j, "materialAsset");
    c.castShadow = jsonValue<bool>(j, "castShadow", c.castShadow);
    c.visible = jsonValue<bool>(j, "visible", c.visible);
    return c;
}

Json CameraComponent::toJson() const {
    return Json{{"fovY", fovYDegrees}, {"near", nearZ}, {"far", farZ}, {"primary", primary}};
}

CameraComponent CameraComponent::fromJson(const Json& j) {
    CameraComponent c;
    c.fovYDegrees = clampf(jsonValue<float>(j, "fovY", c.fovYDegrees), 10.0f, 140.0f);
    c.nearZ = std::max(0.001f, jsonValue<float>(j, "near", c.nearZ));
    c.farZ = std::max(c.nearZ + 0.1f, jsonValue<float>(j, "far", c.farZ));
    c.primary = jsonValue<bool>(j, "primary", c.primary);
    return c;
}

Json LightComponent::toJson() const {
    return Json{{"type", static_cast<int>(type)},       {"color", vec3To(color)},
                {"intensity", intensity},               {"range", range},
                {"spotAngle", spotAngleDegrees},        {"castShadow", castShadow}};
}

LightComponent LightComponent::fromJson(const Json& j) {
    LightComponent c;
    const int type = jsonValue<int>(j, "type", 1);
    c.type = type == 0 ? LightType::Directional : (type == 2 ? LightType::Spot : LightType::Point);
    c.color = glm::clamp(vec3From(j, "color", c.color), glm::vec3(0.0f), glm::vec3(1.0f));
    c.intensity = clampf(jsonValue<float>(j, "intensity", c.intensity), 0.0f, 100000.0f);
    c.range = clampf(jsonValue<float>(j, "range", c.range), 0.01f, 10000.0f);
    c.spotAngleDegrees = clampf(jsonValue<float>(j, "spotAngle", c.spotAngleDegrees), 1.0f, 179.0f);
    c.castShadow = jsonValue<bool>(j, "castShadow", c.castShadow);
    return c;
}

Json RigidBodyComponent::toJson() const {
    return Json{{"bodyType", static_cast<int>(bodyType)},
                {"shape", static_cast<int>(shape)},
                {"mass", mass},
                {"friction", friction},
                {"restitution", restitution},
                {"halfExtents", vec3To(halfExtents)},
                {"radius", radius},
                {"useGravity", useGravity},
                {"layer", layer},
                {"layerMask", layerMask}};
}

RigidBodyComponent RigidBodyComponent::fromJson(const Json& j) {
    RigidBodyComponent c;
    const int body = jsonValue<int>(j, "bodyType", 0);
    c.bodyType = body == 1 ? BodyType::DynamicBody : (body == 2 ? BodyType::KinematicBody : BodyType::StaticBody);
    c.shape = jsonValue<int>(j, "shape", 0) == 1 ? ColliderShape::Sphere : ColliderShape::Box;
    c.mass = clampf(jsonValue<float>(j, "mass", c.mass), 0.001f, 100000.0f);
    c.friction = clampf(jsonValue<float>(j, "friction", c.friction), 0.0f, 2.0f);
    c.restitution = clampf(jsonValue<float>(j, "restitution", c.restitution), 0.0f, 1.0f);
    c.halfExtents = glm::max(vec3From(j, "halfExtents", c.halfExtents), glm::vec3(0.001f));
    c.radius = clampf(jsonValue<float>(j, "radius", c.radius), 0.001f, 10000.0f);
    c.useGravity = jsonValue<bool>(j, "useGravity", c.useGravity);
    c.layer = jsonValue<uint32_t>(j, "layer", c.layer);
    c.layerMask = jsonValue<uint32_t>(j, "layerMask", c.layerMask);
    return c;
}

Json ScriptComponent::toJson() const {
    return Json{{"scriptPath", scriptPath}, {"enabled", enabled}};
}

ScriptComponent ScriptComponent::fromJson(const Json& j) {
    ScriptComponent c;
    c.scriptPath = jsonValue<std::string>(j, "scriptPath", c.scriptPath);
    c.enabled = jsonValue<bool>(j, "enabled", c.enabled);
    return c;
}

Json AudioSourceComponent::toJson() const {
    return Json{{"clipAsset", assetTo(clipAsset)}, {"volume", volume}, {"pitch", pitch},
                {"loop", loop},                    {"playOnAwake", playOnAwake},
                {"spatial", spatial},              {"minDistance", minDistance},
                {"maxDistance", maxDistance}};
}

AudioSourceComponent AudioSourceComponent::fromJson(const Json& j) {
    AudioSourceComponent c;
    c.clipAsset = assetFrom(j, "clipAsset");
    c.volume = clampf(jsonValue<float>(j, "volume", c.volume), 0.0f, 1.0f);
    c.pitch = clampf(jsonValue<float>(j, "pitch", c.pitch), 0.25f, 4.0f);
    c.loop = jsonValue<bool>(j, "loop", c.loop);
    c.playOnAwake = jsonValue<bool>(j, "playOnAwake", c.playOnAwake);
    c.spatial = jsonValue<bool>(j, "spatial", c.spatial);
    c.minDistance = clampf(jsonValue<float>(j, "minDistance", c.minDistance), 0.01f, 1000.0f);
    c.maxDistance = clampf(jsonValue<float>(j, "maxDistance", c.maxDistance), c.minDistance, 10000.0f);
    return c;
}

Json Entity::toJson() const {
    Json j;
    j["id"] = idToHex(id);
    j["name"] = name;
    j["enabled"] = enabled;
    j["position"] = vec3To(transform.position);
    j["rotation"] = vec3To(transform.eulerDegrees());
    j["scale"] = vec3To(transform.scale);
    if (parent != kInvalidEntity) {
        j["parent"] = idToHex(parent);
    }
    if (mesh) {
        j["mesh"] = mesh->toJson();
    }
    if (camera) {
        j["camera"] = camera->toJson();
    }
    if (light) {
        j["light"] = light->toJson();
    }
    if (rigidBody) {
        j["rigidBody"] = rigidBody->toJson();
    }
    if (script) {
        j["script"] = script->toJson();
    }
    if (audio) {
        j["audio"] = audio->toJson();
    }
    return j;
}

Entity Entity::fromJson(const Json& j) {
    Entity e;
    const auto idIt = j.find("id");
    if (idIt != j.end() && idIt->is_string()) {
        idFromHex(idIt->get<std::string>(), &e.id);
    }
    e.name = jsonValue<std::string>(j, "name", e.name);
    e.enabled = jsonValue<bool>(j, "enabled", true);
    e.transform.position = vec3From(j, "position", glm::vec3(0.0f));
    e.transform.setEulerDegrees(vec3From(j, "rotation", glm::vec3(0.0f)));
    e.transform.scale = vec3From(j, "scale", glm::vec3(1.0f));
    const auto parentIt = j.find("parent");
    if (parentIt != j.end() && parentIt->is_string()) {
        idFromHex(parentIt->get<std::string>(), &e.parent);
    }
    const auto meshIt = j.find("mesh");
    if (meshIt != j.end() && meshIt->is_object()) {
        e.mesh = MeshRendererComponent::fromJson(*meshIt);
    }
    const auto camIt = j.find("camera");
    if (camIt != j.end() && camIt->is_object()) {
        e.camera = CameraComponent::fromJson(*camIt);
    }
    const auto lightIt = j.find("light");
    if (lightIt != j.end() && lightIt->is_object()) {
        e.light = LightComponent::fromJson(*lightIt);
    }
    const auto rbIt = j.find("rigidBody");
    if (rbIt != j.end() && rbIt->is_object()) {
        e.rigidBody = RigidBodyComponent::fromJson(*rbIt);
    }
    const auto scriptIt = j.find("script");
    if (scriptIt != j.end() && scriptIt->is_object()) {
        e.script = ScriptComponent::fromJson(*scriptIt);
    }
    const auto audioIt = j.find("audio");
    if (audioIt != j.end() && audioIt->is_object()) {
        e.audio = AudioSourceComponent::fromJson(*audioIt);
    }
    return e;
}

}  // namespace burhan
