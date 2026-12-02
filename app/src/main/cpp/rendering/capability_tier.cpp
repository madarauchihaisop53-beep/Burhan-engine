#include "rendering/capability_tier.hpp"

#include <algorithm>

namespace burhan {
namespace {

constexpr int kMinShadowMapSize = 256;
// Base colour, normal, metallic-roughness and emissive: the four samplers one PBR draw binds.
constexpr int kMaterialTextureUnits = 4;

void appendLine(std::string* notes, const std::string& line) {
    if (notes == nullptr) {
        return;
    }
    if (!notes->empty()) {
        notes->push_back('\n');
    }
    notes->append(line);
}

}  // namespace

std::string CapabilityClamp::describe() const {
    std::string text;
    if (shadowsDisabled) {
        text += "shadows off (device reports no depth textures)";
    }
    if (shadowMapSizeFrom != 0) {
        if (!text.empty()) {
            text += "; ";
        }
        text += "shadow map " + std::to_string(shadowMapSizeFrom) + " -> " +
                std::to_string(shadowMapSizeTo);
    }
    if (pointLightsFrom != 0) {
        if (!text.empty()) {
            text += "; ";
        }
        text += "point lights " + std::to_string(pointLightsFrom) + " -> " +
                std::to_string(pointLightsTo);
    }
    return text;
}

CapabilityClamp applyCapabilityTier(const rhi::Capabilities& capabilities, RenderSettings* settings,
                                    std::string* notes) {
    CapabilityClamp clamp;
    if (settings == nullptr) {
        return clamp;
    }
    if (notes != nullptr) {
        notes->clear();
    }

    if (settings->shadowsEnabled && !capabilities.depthTextures) {
        settings->shadowsEnabled = false;
        clamp.shadowsDisabled = true;
        appendLine(notes, "capability tier: shadows disabled, no depth texture support");
    }

    if (capabilities.maxTextureSize > 0 && settings->shadowMapSize > capabilities.maxTextureSize) {
        const int requested = settings->shadowMapSize;
        settings->shadowMapSize = std::max(kMinShadowMapSize, capabilities.maxTextureSize);
        clamp.shadowMapSizeFrom = requested;
        clamp.shadowMapSizeTo = settings->shadowMapSize;
        appendLine(notes, "capability tier: shadow map " + std::to_string(requested) + " -> " +
                              std::to_string(settings->shadowMapSize) + " (max texture size)");
    }

    // Leave the four material samplers alone even on a starved device: dropping a point light is a
    // visible decision, silently failing to bind a texture is a broken material.
    const int lightBudget = std::max(0, capabilities.maxTextureUnits - kMaterialTextureUnits);
    if (capabilities.maxTextureUnits > 0 && settings->maxPointLights > lightBudget) {
        const int requested = settings->maxPointLights;
        settings->maxPointLights = lightBudget;
        clamp.pointLightsFrom = requested;
        clamp.pointLightsTo = lightBudget;
        appendLine(notes, "capability tier: point lights " + std::to_string(requested) + " -> " +
                              std::to_string(lightBudget) + " (texture units)");
    }
    return clamp;
}

}  // namespace burhan
