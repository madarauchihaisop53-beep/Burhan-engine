// Physically based material (metallic/roughness work flow).
// Property values are authored in the editor, serialized to JSON and turned into
// shader uniforms by the renderer.
#pragma once

#include <string>

#include "core/json.hpp"
#include "core/uuid.hpp"
#include "math/math.hpp"

namespace burhan {

// How a texture is interpreted by the material. This is not cosmetic metadata: base colour and
// emissive are authored in sRGB, while normal and metallic/roughness maps are linear data. Uploading
// every texture as sRGB (the previous behaviour) corrupts normals, roughness and metalness.
enum class TextureRole : uint8_t {
    Unknown = 0,
    BaseColor = 1 << 0,
    Normal = 1 << 1,
    MetallicRoughness = 1 << 2,
    Emissive = 1 << 3,
};

inline TextureRole operator|(TextureRole a, TextureRole b) {
    return static_cast<TextureRole>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}
inline bool hasRole(TextureRole roles, TextureRole role) {
    return (static_cast<uint8_t>(roles) & static_cast<uint8_t>(role)) != 0;
}
inline bool textureRoleIsSrgb(TextureRole role) {
    return hasRole(role, TextureRole::BaseColor) || hasRole(role, TextureRole::Emissive);
}
inline const char* textureRoleName(TextureRole role) {
    switch (role) {
        case TextureRole::Unknown: return "unknown";
        case TextureRole::BaseColor: return "baseColor";
        case TextureRole::Normal: return "normal";
        case TextureRole::MetallicRoughness: return "metallicRoughness";
        case TextureRole::Emissive: return "emissive";
    }
    return "unknown";
}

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
