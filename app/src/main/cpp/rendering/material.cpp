#include "rendering/material.hpp"

namespace burhan {

Json PbrMaterial::toJson() const {
    Json j;
    j["name"] = name;
    j["baseColor"] = {baseColor.x, baseColor.y, baseColor.z};
    j["metallic"] = metallic;
    j["roughness"] = roughness;
    j["emissive"] = {emissive.x, emissive.y, emissive.z};
    j["emissiveStrength"] = emissiveStrength;
    j["opacity"] = opacity;
    j["doubleSided"] = doubleSided;
    j["baseColorTexture"] = idToHex(baseColorTexture);
    j["normalTexture"] = idToHex(normalTexture);
    j["metallicRoughnessTexture"] = idToHex(metallicRoughnessTexture);
    j["emissiveTexture"] = idToHex(emissiveTexture);
    return j;
}

namespace {
glm::vec3 readVec3(const Json& j, const char* key, glm::vec3 fallback) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() < 3) {
        return fallback;
    }
    return glm::vec3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
}

AssetId readAssetId(const Json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_string()) {
        return 0;
    }
    AssetId id = 0;
    if (!idFromHex(it->get<std::string>(), &id)) {
        return 0;
    }
    return id;
}
}  // namespace

PbrMaterial PbrMaterial::fromJson(const Json& j) {
    PbrMaterial m;
    m.name = jsonValue<std::string>(j, "name", m.name);
    m.baseColor = readVec3(j, "baseColor", m.baseColor);
    m.metallic = jsonValue<float>(j, "metallic", m.metallic);
    m.roughness = jsonValue<float>(j, "roughness", m.roughness);
    m.emissive = readVec3(j, "emissive", m.emissive);
    m.emissiveStrength = jsonValue<float>(j, "emissiveStrength", m.emissiveStrength);
    m.opacity = jsonValue<float>(j, "opacity", m.opacity);
    m.doubleSided = jsonValue<bool>(j, "doubleSided", m.doubleSided);
    m.baseColorTexture = readAssetId(j, "baseColorTexture");
    m.normalTexture = readAssetId(j, "normalTexture");
    m.metallicRoughnessTexture = readAssetId(j, "metallicRoughnessTexture");
    m.emissiveTexture = readAssetId(j, "emissiveTexture");
    m.normalize();
    return m;
}

void PbrMaterial::normalize() {
    baseColor = glm::clamp(baseColor, glm::vec3(0.0f), glm::vec3(1.0f));
    metallic = clampf(metallic, 0.0f, 1.0f);
    roughness = clampf(roughness, 0.045f, 1.0f);
    emissive = glm::clamp(emissive, glm::vec3(0.0f), glm::vec3(1.0f));
    emissiveStrength = clampf(emissiveStrength, 0.0f, 20.0f);
    opacity = clampf(opacity, 0.0f, 1.0f);
}

}  // namespace burhan
