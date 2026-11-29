// Physically based material (metallic/roughness work flow).
// Property values are authored in the editor, serialized to JSON and turned into
// shader uniforms by the renderer.
#pragma once

#include <string>

#include "core/json.hpp"
#include "core/uuid.hpp"
#include "math/math.hpp"

namespace burhan {

struct PbrMaterial {
    std::string name = "Material";
    glm::vec3 baseColor{0.82f, 0.82f, 0.84f};
    float metallic = 0.0f;
    float roughness = 0.55f;
    glm::vec3 emissive{0.0f};
    float emissiveStrength = 0.0f;
    glm::vec3 specularTint{1.0f};
    float opacity = 1.0f;
    bool doubleSided = false;

    AssetId baseColorTexture = 0;
    AssetId normalTexture = 0;
    AssetId metallicRoughnessTexture = 0;
    AssetId emissiveTexture = 0;

    Json toJson() const;
    static PbrMaterial fromJson(const Json& json);
    // Clamps to physically sensible ranges after an editor/AI edit.
    void normalize();
};

}  // namespace burhan
