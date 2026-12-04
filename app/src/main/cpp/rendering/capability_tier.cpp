#include "rendering/capability_tier.hpp"

#include <algorithm>

namespace burhan {
namespace {

constexpr int kMinShadowMapSize = 256;
// Base colour, normal, metallic-roughness and emissive: the four samplers one PBR draw binds.
constexpr int kMaterialTextureUnits = 4;
// SSAO occupies sampler unit 8 (above materials 0-3 and cascade slots 4-7).
constexpr int kSsaoTextureUnit = 8;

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
    if (msaaSamplesFrom != 0) {
        if (!text.empty()) {
            text += "; ";
        }
        text += "MSAA " + std::to_string(msaaSamplesFrom) + "x -> " +
                std::to_string(msaaSamplesTo) + "x";
    }
    if (shadowCascadesFrom != 0) {
        if (!text.empty()) {
            text += "; ";
        }
        text += "shadow cascades " + std::to_string(shadowCascadesFrom) + " -> " +
                std::to_string(shadowCascadesTo);
    }
    if (ssaoDisabled) {
        if (!text.empty()) {
            text += "; ";
        }
        text += "SSAO disabled (needs depth textures and at least 9 texture units)";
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

    // SSAO reads scene depth through a sampler2D and needs at least nine units: materials 0-3,
    // shadow cascades 4-7, AO texture on unit 8. No depth textures at all means no AO pass either.
    if (settings->ssaoEnabled && !capabilities.depthTextures) {
        settings->ssaoEnabled = false;
        clamp.ssaoDisabled = true;
        appendLine(notes, "capability tier: SSAO disabled, no depth texture support");
    }
    if (settings->ssaoEnabled && capabilities.maxTextureUnits > 0 &&
        capabilities.maxTextureUnits <= kSsaoTextureUnit) {
        settings->ssaoEnabled = false;
        clamp.ssaoDisabled = true;
        appendLine(notes, "capability tier: SSAO disabled, needs at least 9 texture units");
    }
    // Radius/strength/bias are plain tuning floats; clamping them is a safety net, not a capability
    // report, so it leaves no notes behind.
    settings->ssaoRadius = std::clamp(settings->ssaoRadius, 0.05f, 4.0f);
    settings->ssaoStrength = std::clamp(settings->ssaoStrength, 0.0f, 1.0f);
    settings->ssaoBias = std::clamp(settings->ssaoBias, 0.0f, 0.25f);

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
    if (settings->msaaSamples > 1) {
        const int requested = settings->msaaSamples;
        int allowed = std::max(1, capabilities.maxSamples);
        // Only power-of-two sample counts are useful across GL implementations.
        int clamped = 1;
        for (int candidate = 2; candidate <= allowed && candidate <= requested; candidate *= 2) {
            clamped = candidate;
        }
        if (clamped != requested) {
            settings->msaaSamples = clamped;
            clamp.msaaSamplesFrom = requested;
            clamp.msaaSamplesTo = clamped;
            appendLine(notes, "capability tier: MSAA " + std::to_string(requested) + "x -> " +
                                  std::to_string(clamped) + "x (max samples)");
        }
    }

    // Shadow cascades live on sampler units 4-7, so the device must have material samplers plus
    // one unit per cascade. Never raise the requested count; clamp down to the supported set.
    if (capabilities.maxTextureUnits > 0 && settings->shadowCascades > 1) {
        const int cascadeBudget = std::max(1, capabilities.maxTextureUnits - kMaterialTextureUnits);
        int allowed = 1;
        for (int candidate : {4, 2, 1}) {
            if (candidate <= cascadeBudget && candidate <= settings->shadowCascades) {
                allowed = candidate;
                break;
            }
        }
        if (allowed != settings->shadowCascades) {
            const int requested = settings->shadowCascades;
            settings->shadowCascades = allowed;
            clamp.shadowCascadesFrom = requested;
            clamp.shadowCascadesTo = allowed;
            appendLine(notes, "capability tier: shadow cascades " + std::to_string(requested) +
                                  " -> " + std::to_string(allowed) + " (texture units)");
        }
    }

    // Lights share sampler units with the active shadow cascades (units 4-7). Account for both so
    // a 4-cascade request on a small device cannot silently over-subscribe the sampler budget.
    const int shadowSamplers =
        settings->shadowsEnabled ? std::max(1, settings->shadowCascades) : 0;
    const int ssaoSamplers = settings->ssaoEnabled ? 1 : 0;
    const int lightBudget = std::max(0, capabilities.maxTextureUnits - kMaterialTextureUnits -
                                        shadowSamplers - ssaoSamplers);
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
