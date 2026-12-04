#pragma once

// Device capabilities -> render settings.
//
// The RHI has queried capabilities since P0.2a, and until now nothing read them: a phone that cannot
// sample depth textures still scheduled a shadow pass, and a device with four texture units still asked
// for eight point lights. This is the first half of directive §6 ("detect capabilities, select
// supported paths"); the second half is measuring what the choice costs, which needs a device.

#include <string>

#include "rendering/renderer.hpp"
#include "rhi/rhi.hpp"

namespace burhan {

// What the tier changed, so the renderer can log it instead of silently rendering differently.
struct CapabilityClamp {
    bool shadowsDisabled = false;      // no depth textures: the shadow pass cannot run
    int shadowMapSizeFrom = 0;         // 0 when unchanged
    int shadowMapSizeTo = 0;
    int pointLightsFrom = 0;
    int pointLightsTo = 0;
    int msaaSamplesFrom = 0;
    int msaaSamplesTo = 0;
    int shadowCascadesFrom = 0;
    int shadowCascadesTo = 0;
    bool ssaoDisabled = false;      // no depth textures or not enough sampler units for AO (unit 8)

    bool any() const {
        return shadowsDisabled || shadowMapSizeFrom != 0 || pointLightsFrom != 0 ||
               msaaSamplesFrom != 0 || shadowCascadesFrom != 0 || ssaoDisabled;
    }
    std::string describe() const;
};

// Never raises a setting above what was asked for; only clamps down. `notes` receives one human-readable
// line per change (empty when the device can honour the request as-is).
CapabilityClamp applyCapabilityTier(const rhi::Capabilities& capabilities, RenderSettings* settings,
                                    std::string* notes);

}  // namespace burhan
