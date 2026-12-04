// P1.10 SSAO unit tests: the sampling kernel, tier resolution and capability rules.
// Renderer integration (pass ordering, toggle, stats) lives in test_renderer.cpp next to the other
// frame-graph tests, where the headless fixtures already exist.

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "platform/file_system.hpp"
#include "rendering/capability_tier.hpp"
#include "rendering/renderer.hpp"
#include "rendering/ssao.hpp"
#include "test_framework.hpp"

using namespace burhan;

TEST(ssao_kernel_is_deterministic_and_hemispheric) {
    const ssao::KernelTable a = ssao::kernelSamples();
    const ssao::KernelTable b = ssao::kernelSamples();
    for (int i = 0; i < ssao::kMaxSamples; ++i) {
        // Fixed seed: the kernel is part of the shader contract and must not drift between runs.
        EXPECT_TRUE(a.samples[i] == b.samples[i]);
        // Tangent-space hemisphere: z >= 0, and the progressive scale keeps taps inside the radius.
        EXPECT_TRUE(a.samples[i].z >= 0.0f);
        EXPECT_TRUE(glm::length(glm::vec3(a.samples[i])) <= 1.0f + 1e-6f);
    }
    // Progressive spacing: the first tap hugs the surface, the last spans the radius.
    const float first = glm::length(glm::vec3(a.samples[0]));
    const float last = glm::length(glm::vec3(a.samples[ssao::kMaxSamples - 1]));
    EXPECT_TRUE(first < 0.2f);
    EXPECT_TRUE(last > 0.8f);
}

TEST(ssao_kernel_covers_the_tangent_disc) {
    const ssao::KernelTable table = ssao::kernelSamples();
    // Enough angular spread that the hemisphere is actually covered, not a single ray family.
    int positiveX = 0;
    int negativeX = 0;
    int positiveY = 0;
    int negativeY = 0;
    for (const glm::vec4& sample : table.samples) {
        positiveX += sample.x > 0.0f ? 1 : 0;
        negativeX += sample.x < 0.0f ? 1 : 0;
        positiveY += sample.y > 0.0f ? 1 : 0;
        negativeY += sample.y < 0.0f ? 1 : 0;
    }
    EXPECT_TRUE(positiveX >= 8);
    EXPECT_TRUE(negativeX >= 8);
    EXPECT_TRUE(positiveY >= 8);
    EXPECT_TRUE(negativeY >= 8);
}

TEST(ssao_quality_tiers_map_to_tap_counts) {
    EXPECT_EQ(8, ssao::samplesForQuality(ssao::kLow));
    EXPECT_EQ(16, ssao::samplesForQuality(ssao::kMedium));
    EXPECT_EQ(32, ssao::samplesForQuality(ssao::kHigh));
    // Out-of-range input degrades to Medium, never to zero taps.
    EXPECT_EQ(16, ssao::samplesForQuality(999));
    EXPECT_EQ(16, ssao::samplesForQuality(-3));
    EXPECT_EQ(16, ssao::samplesForQuality(ssao::kAutoQuality));
    EXPECT_TRUE(std::string(ssao::qualityName(ssao::kLow)) == "low");
    EXPECT_TRUE(std::string(ssao::qualityName(ssao::kMedium)) == "medium");
    EXPECT_TRUE(std::string(ssao::qualityName(ssao::kHigh)) == "high");
    EXPECT_TRUE(std::string(ssao::qualityName(ssao::kAutoQuality)) == "auto");
}

TEST(ssao_quality_resolution_is_explicit_and_reduces_under_bart_pressure) {
    // Explicit tiers survive untouched; BART reduces by exactly one step, never below Low.
    EXPECT_EQ(ssao::kHigh, ssao::resolveQuality(ssao::kHigh, false));
    EXPECT_EQ(ssao::kMedium, ssao::resolveQuality(ssao::kHigh, true));
    EXPECT_EQ(ssao::kLow, ssao::resolveQuality(ssao::kMedium, true));
    EXPECT_EQ(ssao::kLow, ssao::resolveQuality(ssao::kLow, true));
    // Auto resolves to Medium without external knowledge; the renderer applies the capability tier.
    EXPECT_EQ(ssao::kMedium, ssao::resolveQuality(ssao::kAutoQuality, false));
    EXPECT_EQ(ssao::kLow, ssao::resolveQuality(ssao::kAutoQuality, true));
    // Garbage degrades instead of crashing: >High clamps to High, negatives behave as auto.
    EXPECT_EQ(ssao::kHigh, ssao::resolveQuality(99, false));
    EXPECT_EQ(ssao::kMedium, ssao::resolveQuality(-5, false));
}

TEST(capability_tier_ssao_disable_without_depth_textures) {
    rhi::Capabilities caps;
    caps.maxTextureSize = 4096;
    caps.maxTextureUnits = 16;
    caps.depthTextures = false;  // AO reads scene depth through a sampler2D: no depth, no AO.
    RenderSettings settings;
    settings.ssaoEnabled = true;
    std::string notes;
    const CapabilityClamp clamp = applyCapabilityTier(caps, &settings, &notes);
    EXPECT_TRUE(!settings.ssaoEnabled);
    EXPECT_TRUE(clamp.ssaoDisabled);
    EXPECT_TRUE(clamp.any());
    EXPECT_TRUE(notes.find("SSAO disabled") != std::string::npos);
    // Describe surfaces the AO loss next to the shadow loss, not silently.
    EXPECT_TRUE(clamp.describe().find("SSAO disabled") != std::string::npos);
}

TEST(capability_tier_ssao_disables_below_nine_texture_units) {
    rhi::Capabilities caps;
    caps.maxTextureSize = 4096;
    caps.maxTextureUnits = 8;  // materials 0-3 + cascades 4-7 leave nothing for AO (unit 8)
    caps.depthTextures = true;
    RenderSettings settings;
    settings.ssaoEnabled = true;
    std::string notes;
    const CapabilityClamp clamp = applyCapabilityTier(caps, &settings, &notes);
    EXPECT_TRUE(!settings.ssaoEnabled);
    EXPECT_TRUE(clamp.ssaoDisabled);
    EXPECT_TRUE(notes.find("9 texture units") != std::string::npos);

    // Point lights budget shrinks by the AO unit when SSAO stays on.
    rhi::Capabilities narrow;
    narrow.maxTextureSize = 4096;
    narrow.maxTextureUnits = 9;  // 4 material + 4 cascades... + 1 AO: zero light units
    narrow.depthTextures = true;
    RenderSettings lights;
    lights.ssaoEnabled = true;
    lights.shadowCascades = 2;  // 4 material + 2 samplers = units 4-5; AO takes unit 8; lights get 2
    std::string lightNotes;
    applyCapabilityTier(narrow, &lights, &lightNotes);
    EXPECT_TRUE(lights.maxPointLights == 2);

    // A capable device reports nothing about SSAO; explicit quality is never rewritten.
    rhi::Capabilities wide;
    wide.maxTextureSize = 8192;
    wide.maxTextureUnits = 16;
    wide.depthTextures = true;
    RenderSettings capable;
    capable.ssaoEnabled = true;
    capable.ssaoQuality = 3;
    std::string wideNotes;
    const CapabilityClamp wideClamp = applyCapabilityTier(wide, &capable, &wideNotes);
    EXPECT_TRUE(capable.ssaoEnabled);
    EXPECT_TRUE(capable.ssaoQuality == 3);
    EXPECT_TRUE(!wideClamp.ssaoDisabled);
    EXPECT_TRUE(wideNotes.empty());
}

TEST(capability_tier_clamps_ssao_tuning_floats) {
    rhi::Capabilities caps;
    caps.maxTextureSize = 4096;
    caps.maxTextureUnits = 16;
    caps.depthTextures = true;
    RenderSettings settings;
    settings.ssaoEnabled = true;
    settings.ssaoRadius = 99.0f;
    settings.ssaoStrength = -1.0f;
    settings.ssaoBias = 5.0f;
    std::string notes;
    applyCapabilityTier(caps, &settings, &notes);
    EXPECT_TRUE(settings.ssaoRadius <= 4.0f);
    EXPECT_TRUE(settings.ssaoStrength >= 0.0f);
    EXPECT_TRUE(settings.ssaoBias <= 0.25f);
    // Clamps on tuning floats are safety, not capability loss: no notes.
    EXPECT_TRUE(notes.empty());
}

TEST(ssao_shader_sources_stay_honest) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string ssao;
    std::string blur;
    std::string pbr;
    EXPECT_TRUE(fs.readText("ssao.frag", &ssao));
    EXPECT_TRUE(fs.readText("ssao_blur.frag", &blur));
    EXPECT_TRUE(fs.readText("pbr.frag", &pbr));
    // The AO pass really samples depth and really writes AO, not a constant.
    EXPECT_TRUE(ssao.find("uSceneDepth") != std::string::npos);
    EXPECT_TRUE(ssao.find("uInvProjection") != std::string::npos);
    EXPECT_TRUE(ssao.find("uKernel") != std::string::npos);
    EXPECT_TRUE(ssao.find("uSampleCount") != std::string::npos);
    EXPECT_TRUE(ssao.find("smoothstep") != std::string::npos);
    // The blur is depth-aware, not a plain box filter.
    EXPECT_TRUE(blur.find("uSceneDepth") != std::string::npos);
    EXPECT_TRUE(blur.find("uDepthSigma") != std::string::npos);
    EXPECT_TRUE(blur.find("exp(") != std::string::npos);
    // PBR multiplies AO into the ambient term only; direct light and emissive stay untouched.
    EXPECT_TRUE(pbr.find("uAoTex") != std::string::npos);
    EXPECT_TRUE(pbr.find("uAoEnabled") != std::string::npos);
    const size_t ao = pbr.find("texture(uAoTex");
    const size_t ambient = pbr.find("vec3 ambient = ambientDiffuse + ambientSpecular;");
    EXPECT_TRUE(ao != std::string::npos);
    EXPECT_TRUE(ambient != std::string::npos);
    EXPECT_TRUE(ao > ambient);  // applied to the ambient result, not baked into outgoing light
}
