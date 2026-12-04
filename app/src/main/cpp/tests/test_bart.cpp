#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "rendering/bart.hpp"
#include "rendering/bart_mesh.hpp"
#include "rendering/material.hpp"
#include "rendering/procedural.hpp"
#include "assets/asset_database.hpp"
#include "platform/file_system.hpp"
#include "test_framework.hpp"

using namespace burhan;
using namespace burhan::bart;
using burhan::bart::generateLod;
using burhan::bart::lodTargetRatio;
using burhan::bart::LodStats;

namespace {

class FixedThermal final : public ThermalProvider {
public:
    explicit FixedThermal(ThermalState state) : state_(state) {}
    ThermalState thermalState() const override { return state_; }
    void set(ThermalState state) { state_ = state; }

private:
    ThermalState state_;
};

HardwareProfile weakProfile() {
    HardwareProfile profile;
    profile.renderer = "test-low";
    profile.vendor = "test";
    profile.maxTextureSize = 4096;
    profile.maxTextureUnits = 8;
    profile.maxSamples = 2;
    profile.hdrColor = true;
    profile.depthTextures = true;
    profile.memoryBudgetBytes = 1ull * 1024ull * 1024ull * 1024ull;
    profile.cpuCores = 4;
    return profile;
}

}  // namespace

TEST(bart_capability_tiers_come_from_measured_hardware_not_device_names) {
    EXPECT_TRUE(classify(HardwareProfile{}) == CapabilityTier::Unknown);
    EXPECT_TRUE(classify(weakProfile()) == CapabilityTier::Low);

    HardwareProfile strong = weakProfile();
    strong.renderer = "not-a-known-phone";
    strong.maxTextureSize = 16384;
    strong.maxTextureUnits = 32;
    strong.maxSamples = 8;
    strong.instancing = true;
    strong.memoryBudgetBytes = 8ull * 1024ull * 1024ull * 1024ull;
    strong.cpuCores = 12;
    EXPECT_TRUE(classify(strong) == CapabilityTier::Ultra);
}

TEST(bart_adaptive_controller_respects_budget_deadband_and_cooldown) {
    AdaptiveController controller;
    AdaptiveSettings settings;
    settings.targetFrameMs = 16.67f;
    settings.cooldownFrames = 2;
    settings.deadband = 0.05f;
    settings.minScale = 0.5f;
    settings.maxScale = 1.0f;
    controller.configure(settings, TechniqueToggles{});

    FrameTelemetry slow;
    slow.cpuFrameMs = 30.0;  // severe: bypass the cooldown so the experience recovers
    slow.frameIndex = 1;
    const QualityDecision first = controller.update(slow, 16.67);
    EXPECT_TRUE(first.renderScale < 1.0f);
    EXPECT_TRUE(controller.state().scaleDecreases == 1);

    // Severe overload keeps dropping while the filtered frame is far above budget.
    slow.frameIndex = 2;
    const QualityDecision second = controller.update(slow, 16.67);
    EXPECT_TRUE(second.renderScale <= first.renderScale);

    // Once the filtered frame is merely over budget, the cooldown prevents oscillation.
    FrameTelemetry settling;
    settling.cpuFrameMs = 10.0;
    settling.frameIndex = 3;
    controller.update(settling, 16.67);
    settling.frameIndex = 4;
    const QualityDecision held = controller.update(settling, 16.67);
    EXPECT_TRUE(held.renderScale == controller.state().scale);

    // Recovery is allowed only after the cooldown and uses measured headroom.
    FrameTelemetry fast;
    fast.cpuFrameMs = 5.0;
    for (int frame = 5; frame < 60; ++frame) {
        fast.frameIndex = static_cast<uint64_t>(frame);
        controller.update(fast, 16.67);
    }
    EXPECT_TRUE(controller.state().scale > first.renderScale);
    EXPECT_TRUE(controller.state().scale <= 1.0f);
}

TEST(bart_thermal_pressure_forces_adaptation_even_inside_the_deadband) {
    FixedThermal thermal(ThermalState::Throttling);
    AdaptiveController controller;
    AdaptiveSettings settings;
    settings.cooldownFrames = 100;
    settings.thermalScalePenalty = 0.20f;
    controller.configure(settings, TechniqueToggles{});
    controller.setThermalProvider(&thermal);

    FrameTelemetry frame;
    frame.cpuFrameMs = 14.0;
    frame.frameIndex = 1;
    const QualityDecision decision = controller.update(frame, 16.67);
    EXPECT_TRUE(decision.renderScale <= 0.8f);
    EXPECT_TRUE(controller.state().thermalThrottles == 1);
    EXPECT_TRUE(decision.reducedShadows);

    thermal.set(ThermalState::Critical);
    frame.cpuFrameMs = 10.0;
    frame.frameIndex = 2;
    const QualityDecision critical = controller.update(frame, 16.67);
    EXPECT_TRUE(critical.renderScale < decision.renderScale);
    EXPECT_TRUE(critical.reducedPost);
    EXPECT_TRUE(critical.reducedSsao);
}

TEST(bart_technique_toggles_are_independent_and_never_simulate_ai) {
    TechniqueToggles toggles;
    toggles.aiReconstruction = false;
    std::string reason;
    AiBackendStatus ai;
    EXPECT_TRUE(resolveBackend(ReconstructionBackend::LocalAi, toggles, ai, false, &reason) ==
                ReconstructionBackend::Spatial);
    EXPECT_TRUE(reason.find("fallback") != std::string::npos);

    toggles.spatialReconstruction = false;
    toggles.temporalReconstruction = false;
    EXPECT_TRUE(resolveBackend(ReconstructionBackend::LocalAi, toggles, ai, false, &reason) ==
                ReconstructionBackend::None);

    toggles.spatialReconstruction = true;
    toggles.aiReconstruction = true;
    EXPECT_TRUE(resolveBackend(ReconstructionBackend::LocalAi, toggles, ai, false, &reason) ==
                ReconstructionBackend::Spatial);
    ai.compiled = true;
    ai.modelLoaded = false;
    EXPECT_TRUE(resolveBackend(ReconstructionBackend::LocalAi, toggles, ai, false, &reason) ==
                ReconstructionBackend::Spatial);
    ai.modelLoaded = true;
    ai.modelPath = "local-test-model";
    EXPECT_TRUE(resolveBackend(ReconstructionBackend::LocalAi, toggles, ai, false, &reason) ==
                ReconstructionBackend::LocalAi);

    EXPECT_TRUE(resolveBackend(ReconstructionBackend::Temporal, toggles, ai, false, &reason) ==
                ReconstructionBackend::Spatial);
    toggles.temporalReconstruction = true;
    EXPECT_TRUE(resolveBackend(ReconstructionBackend::Temporal, toggles, ai, true, &reason) ==
                ReconstructionBackend::Temporal);
}

TEST(bart_perceptual_detail_protects_selection_and_reduces_invisible_cost) {
    PerceptualSettings settings;
    PerceptualInput input;
    input.distanceToCamera = 2.0f;
    input.projectedPixels = 100000.0f;
    input.trianglePixels = 100.0f;
    EXPECT_TRUE(perceptualDetail(input, settings).lod == 0);

    PerceptualInput selected = input;
    selected.selected = true;
    selected.distanceToCamera = 1000.0f;
    selected.trianglePixels = 0.01f;
    EXPECT_TRUE(perceptualDetail(selected, settings).lod == 0);
    EXPECT_TRUE(perceptualDetail(selected, settings).castShadow);

    PerceptualInput distant;
    distant.distanceToCamera = 100.0f;
    distant.projectedPixels = 16.0f;
    distant.trianglePixels = 0.1f;
    distant.importance = 0.0f;
    const PerceptualDecision reduced = perceptualDetail(distant, settings);
    EXPECT_TRUE(reduced.lod > 0);
    EXPECT_TRUE(reduced.detailScale < 1.0f);
    EXPECT_TRUE(reduced.castShadow == false);

    std::vector<const int*> lods;
    const int lod0 = 10, lod1 = 11, lod2 = 12;
    lods = {&lod0, &lod1, &lod2};
    EXPECT_TRUE(selectLod(lods, 0) != nullptr && *selectLod(lods, 0) == 10);
    EXPECT_TRUE(selectLod(lods, 99) != nullptr && *selectLod(lods, 99) == 12);
    const int* missing = selectLod(lods, -1);
    EXPECT_TRUE(missing != nullptr && *missing == 10);
}

TEST(bart_spatial_reconstruction_is_deterministic_and_measures_quality) {
    const std::vector<uint8_t> reference = makeReferenceImage(64, 64);
    const std::vector<uint8_t> small = detail::downsampleArea(reference.data(), 64, 64, 4, 32, 32);
    const std::vector<uint8_t> first = upscaleSpatial(small.data(), 32, 32, 4, 64, 64, 0.25f);
    const std::vector<uint8_t> second = upscaleSpatial(small.data(), 32, 32, 4, 64, 64, 0.25f);
    EXPECT_TRUE(first.size() == reference.size());
    EXPECT_TRUE(first == second);

    const ImageMetrics same = imageMetrics(reference.data(), reference.data(), 64, 64, 4);
    EXPECT_TRUE(same.mse == 0.0);
    EXPECT_TRUE(same.psnr >= 99.0);
    const ImageMetrics reconstructed = imageMetrics(reference.data(), first.data(), 64, 64, 4);
    EXPECT_TRUE(reconstructed.psnr > 20.0);
    EXPECT_TRUE(reconstructed.mse > 0.0);

    // A 2x linear upscale must beat nearest-neighbour on a smooth natural-looking gradient;
    // high-frequency checker content is intentionally excluded because nearest can be exact there.
    std::vector<uint8_t> gradient(static_cast<size_t>(64) * 64 * 4, 255);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const size_t offset = (static_cast<size_t>(y) * 64 + x) * 4;
            gradient[offset + 0] = static_cast<uint8_t>(x * 4);
            gradient[offset + 1] = static_cast<uint8_t>(y * 4);
            gradient[offset + 2] = static_cast<uint8_t>((x + y) * 2);
        }
    }
    const std::vector<uint8_t> gradientSmall =
        detail::downsampleArea(gradient.data(), 64, 64, 4, 32, 32);
    const std::vector<uint8_t> gradientUp =
        upscaleSpatial(gradientSmall.data(), 32, 32, 4, 64, 64, 0.25f);
    std::vector<uint8_t> nearest(gradient.size(), 0);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const int sx = std::min(31, x / 2);
            const int sy = std::min(31, y / 2);
            for (int c = 0; c < 4; ++c) {
                nearest[(static_cast<size_t>(y) * 64 + x) * 4 + c] =
                    gradientSmall[(static_cast<size_t>(sy) * 32 + sx) * 4 + c];
            }
        }
    }
    const ImageMetrics gradientMetrics = imageMetrics(gradient.data(), gradientUp.data(), 64, 64, 4);
    EXPECT_TRUE(gradientMetrics.mse <
                imageMetrics(gradient.data(), nearest.data(), 64, 64, 4).mse);
}

// P2-BART-2.4: the linear-HDR reference must keep highlights above 1.0 (the shader no longer clamps
// them) while staying bounded and deterministic.
TEST(bart_spatial_reference_preserves_highlights_above_one) {
    // A bright 8x8 patch (HDR value 4.0) on a mid-grey field, reconstructed from a 4x-smaller source.
    const int sw = 8;
    const int sh = 8;
    std::vector<float> source(static_cast<size_t>(sw) * sh * 3u, 0.5f);
    for (int y = 2; y < 6; ++y) {
        for (int x = 2; x < 6; ++x) {
            const size_t o = (static_cast<size_t>(y) * sw + x) * 3u;
            source[o + 0] = source[o + 1] = source[o + 2] = 4.0f;
        }
    }
    // Without sharpening, the filter must not overshoot the brightest source texel (4.0): the
    // cross-neighbourhood clamp bounds it. The old [0,1] clamp would cap the peak at 1.0 instead.
    const std::vector<float> plain = upscaleSpatialLinear(source.data(), sw, sh, 32, 32, 0.0f);
    float plainPeak = 0.0f;
    for (float v : plain) {
        plainPeak = std::max(plainPeak, v);
    }
    EXPECT_TRUE(plainPeak > 1.0f);
    EXPECT_TRUE(plainPeak <= 4.0f + 1.0e-3f);

    // With sharpening, the only permitted overshoot is the sharpen term amount*(color - blur), and
    // color - blur <= 4 for non-negative input, so the peak is bounded by 4 * (1 + 0.6 * sharpness).
    const float sharpness = 0.25f;
    const std::vector<float> out = upscaleSpatialLinear(source.data(), sw, sh, 32, 32, sharpness);
    EXPECT_TRUE(out.size() == static_cast<size_t>(32) * 32 * 3u);
    float peak = 0.0f;
    float minimum = 1.0e9f;
    for (float v : out) {
        peak = std::max(peak, v);
        minimum = std::min(minimum, v);
    }
    EXPECT_TRUE(peak > 1.0f);
    EXPECT_TRUE(peak <= 4.0f * (1.0f + 0.6f * sharpness) + 1.0e-3f);
    EXPECT_TRUE(minimum >= 0.0f);
}

TEST(bart_spatial_reference_is_identity_on_flat_fields_and_deterministic) {
    // A flat field has no edges, so reconstruction must return it unchanged at any sharpness.
    std::vector<float> flat(static_cast<size_t>(16) * 16 * 3u, 0.0f);
    for (size_t i = 0; i < flat.size(); i += 3) {
        flat[i + 0] = 0.25f;
        flat[i + 1] = 2.5f;
        flat[i + 2] = 0.75f;
    }
    const std::vector<float> a = upscaleSpatialLinear(flat.data(), 16, 16, 32, 32, 1.0f);
    const std::vector<float> b = upscaleSpatialLinear(flat.data(), 16, 16, 32, 32, 1.0f);
    EXPECT_TRUE(a == b);
    float worst = 0.0f;
    for (size_t i = 0; i < a.size(); i += 3) {
        worst = std::max(worst, std::fabs(a[i + 0] - 0.25f));
        worst = std::max(worst, std::fabs(a[i + 1] - 2.5f));
        worst = std::max(worst, std::fabs(a[i + 2] - 0.75f));
    }
    EXPECT_TRUE(worst < 1.0e-4f);
}

TEST(bart_spatial_reference_rejects_invalid_arguments) {
    const float pixel[3] = {1.0f, 1.0f, 1.0f};
    EXPECT_TRUE(upscaleSpatialLinear(nullptr, 1, 1, 2, 2, 0.5f).empty());
    EXPECT_TRUE(upscaleSpatialLinear(pixel, 0, 1, 2, 2, 0.5f).empty());
    EXPECT_TRUE(upscaleSpatialLinear(pixel, 1, 1, 0, 2, 0.5f).empty());
}

TEST(bart_spatial_shader_keeps_linear_hdr_contract) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string spatial;
    EXPECT_TRUE(fs.readText("bart_spatial.frag", &spatial));
    // The old upper clamp clipped HDR before exposure and ACES in post.frag. It must not come back.
    EXPECT_TRUE(spatial.find("clamp(sharpened, 0.0, 1.0)") == std::string::npos);
    EXPECT_TRUE(spatial.find("max(sharpened, vec3(0.0))") != std::string::npos);
}

TEST(bart_benchmark_reports_measured_quality_and_modelled_work_separately) {
    const std::vector<BenchmarkResult> results = runReconstructionBenchmark(64, 64);
    EXPECT_TRUE(results.size() == 4);
    EXPECT_TRUE(results[0].quality.mse == 0.0);
    EXPECT_TRUE(results[0].estimatedGpuWorkRatio == 1.0);
    for (size_t i = 1; i < results.size(); ++i) {
        EXPECT_TRUE(results[i].estimatedGpuWorkRatio < 1.0);
        EXPECT_TRUE(results[i].outputPixels == 64.0 * 64.0);
        EXPECT_TRUE(results[i].bytesSampled > 0);
        EXPECT_TRUE(results[i].quality.psnr > 0.0);
        EXPECT_TRUE(results[i].quality.psnr < results[0].quality.psnr);
    }
    EXPECT_TRUE(results[1].quality.psnr > results[3].quality.psnr);
}

TEST(bart_adaptive_state_never_leaves_the_configured_range) {
    AdaptiveController controller;
    AdaptiveSettings settings;
    settings.minScale = 0.5f;
    settings.maxScale = 1.25f;
    settings.scaleStep = 0.5f;
    settings.cooldownFrames = 0;
    controller.configure(settings, TechniqueToggles{});
    FrameTelemetry frame;
    frame.cpuFrameMs = 200.0;
    for (int i = 0; i < 100; ++i) {
        frame.frameIndex = static_cast<uint64_t>(i + 1);
        const QualityDecision decision = controller.update(frame, 16.67);
        EXPECT_TRUE(decision.renderScale >= 0.5f);
        EXPECT_TRUE(decision.renderScale <= 1.25f);
    }
    EXPECT_TRUE(controller.state().scale == 0.5f);

    frame.cpuFrameMs = 1.0;
    for (int i = 0; i < 100; ++i) {
        frame.frameIndex = static_cast<uint64_t>(i + 101);
        controller.update(frame, 16.67);
    }
    EXPECT_TRUE(controller.state().scale == 1.25f);
}
TEST(bart_texture_roles_distinguish_color_from_data) {
    EXPECT_TRUE(textureRoleIsSrgb(TextureRole::BaseColor));
    EXPECT_TRUE(textureRoleIsSrgb(TextureRole::Emissive));
    EXPECT_FALSE(textureRoleIsSrgb(TextureRole::Normal));
    EXPECT_FALSE(textureRoleIsSrgb(TextureRole::MetallicRoughness));
    EXPECT_TRUE(textureRoleIsSrgb(TextureRole::BaseColor | TextureRole::Emissive));
    EXPECT_STREQ(std::string("baseColor"), std::string(textureRoleName(TextureRole::BaseColor)));
    EXPECT_STREQ(std::string("normal"), std::string(textureRoleName(TextureRole::Normal)));
}

TEST(bart_mesh_lod_generates_real_reduced_geometry) {
    MeshData source = procedural::uvSphere(1.0f, 48, 32);
    const uint32_t sourceTriangles = source.triangleCount();
    EXPECT_TRUE(sourceTriangles > 1000);
    LodStats stats;
    const MeshData lod1 = generateLod(source, 1, 0.5f, &stats);
    EXPECT_TRUE(stats.generated);
    EXPECT_TRUE(stats.lodTriangles > 0);
    EXPECT_TRUE(stats.lodTriangles < static_cast<int>(sourceTriangles));
    EXPECT_TRUE(stats.lodVertices < static_cast<int>(source.vertices.size()));
    EXPECT_TRUE(lod1.bounds.valid);
    EXPECT_TRUE(lod1.triangleCount() == static_cast<uint32_t>(stats.lodTriangles));
    // Bounds must not explode while welding: the LOD stays inside the original sphere bounds.
    EXPECT_TRUE(lod1.bounds.min.x >= source.bounds.min.x - 1e-4f);
    EXPECT_TRUE(lod1.bounds.max.x <= source.bounds.max.x + 1e-4f);
    for (const Vertex& vertex : lod1.vertices) {
        EXPECT_TRUE(std::isfinite(vertex.normal.x));
        EXPECT_TRUE(std::fabs(glm::length(vertex.normal) - 1.0f) < 1e-3f);
    }

    // Higher LODs reduce further, and impossible LODs report honestly rather than fabricating.
    LodStats highStats;
    const MeshData lod3 = generateLod(source, 3, lodTargetRatio(3), &highStats);
    EXPECT_TRUE(highStats.generated);
    EXPECT_TRUE(highStats.lodTriangles <= stats.lodTriangles);
    MeshData tetra;
    tetra.vertices = {{{0, 0, 0}}, {{1, 0, 0}}, {{0, 1, 0}}, {{0, 0, 1}}};
    tetra.indices = {0, 1, 2, 0, 1, 3, 0, 2, 3, 1, 2, 3};
    tetra.computeBounds();
    LodStats tiny;
    const MeshData unchanged = generateLod(tetra, 3, 0.05f, &tiny);
    EXPECT_FALSE(tiny.generated);
    EXPECT_TRUE(unchanged.triangleCount() == tetra.triangleCount());
}

// ---------------------------------------------------------------------------------------------
// GPU timing validity and the controller input (P2-BART-2.1)
// ---------------------------------------------------------------------------------------------

TEST(bart_controller_uses_a_valid_gpu_sample_instead_of_the_max_of_all_inputs) {
    AdaptiveController controller;
    AdaptiveSettings settings;
    settings.targetFrameMs = 16.67f;
    controller.configure(settings, TechniqueToggles{});

    // The GPU is the bottleneck: 20 ms GPU, 5 ms CPU, and a 100 ms present interval must not be
    // combined into a 100 ms input. The valid GPU sample is the only frame cost used.
    FrameTelemetry gpuBound;
    gpuBound.cpuFrameMs = 5.0;
    gpuBound.gpuFrameMs = 20.0;
    gpuBound.gpuState = GpuSampleState::Valid;
    gpuBound.presentMs = 100.0;
    const QualityDecision decision = controller.update(gpuBound, 16.67);
    EXPECT_STREQ(std::string("gpu"), std::string(decision.frameTimeSource));
    EXPECT_NEAR(20.0, controller.state().filteredFrameMs, 1e-9);

    // A CPU-bound frame with valid GPU timing is not resolution-limited: CPU time is ignored, and
    // the scale does not drop because of it.
    AdaptiveController cpuBound;
    cpuBound.configure(settings, TechniqueToggles{});
    FrameTelemetry cpuHeavy;
    cpuHeavy.cpuFrameMs = 40.0;
    cpuHeavy.gpuFrameMs = 4.0;
    cpuHeavy.gpuState = GpuSampleState::Valid;
    const QualityDecision cpuDecision = cpuBound.update(cpuHeavy, 16.67);
    EXPECT_STREQ(std::string("gpu"), std::string(cpuDecision.frameTimeSource));
    EXPECT_NEAR(4.0, cpuBound.state().filteredFrameMs, 1e-9);
    EXPECT_TRUE(cpuDecision.renderScale >= 1.0f);
}

TEST(bart_controller_falls_back_to_cpu_for_every_unusable_gpu_state) {
    // The renderer sets gpuFrameMs only for Valid, but the controller also refuses the value on any
    // other state, so a stray number cannot reach it. Each row must fall back to CPU time.
    const GpuSampleState unusable[] = {GpuSampleState::Unsupported, GpuSampleState::Missing,
                                       GpuSampleState::Disjoint, GpuSampleState::Invalid,
                                       GpuSampleState::Stale};
    for (GpuSampleState state : unusable) {
        AdaptiveController controller;
        AdaptiveSettings settings;
        settings.targetFrameMs = 16.67f;
        controller.configure(settings, TechniqueToggles{});
        FrameTelemetry telemetry;
        telemetry.cpuFrameMs = 7.0;
        telemetry.gpuFrameMs = state == GpuSampleState::Unsupported ? -1.0 : 50.0;
        telemetry.gpuState = state;
        const QualityDecision decision = controller.update(telemetry, 16.67);
        EXPECT_STREQ(std::string("cpu"), std::string(decision.frameTimeSource));
        EXPECT_NEAR(7.0, controller.state().filteredFrameMs, 1e-9);
        EXPECT_NEAR(0.0, controller.state().filteredGpuMs, 1e-9);
    }
}

TEST(bart_controller_never_takes_the_vsync_interval_as_a_frame_cost) {
    AdaptiveController controller;
    AdaptiveSettings settings;
    settings.targetFrameMs = 16.67f;
    controller.configure(settings, TechniqueToggles{});
    FrameTelemetry telemetry;
    telemetry.cpuFrameMs = 5.0;
    telemetry.presentMs = 100.0;  // a display interval, not a cost
    const QualityDecision decision = controller.update(telemetry, 16.67);
    EXPECT_STREQ(std::string("cpu"), std::string(decision.frameTimeSource));
    EXPECT_NEAR(5.0, controller.state().filteredFrameMs, 1e-9);
}

TEST(bart_gpu_telemetry_defaults_to_unavailable_and_has_stable_names) {
    FrameTelemetry telemetry;
    EXPECT_TRUE(telemetry.gpuState == GpuSampleState::Unsupported);
    EXPECT_NEAR(-1.0, telemetry.gpuFrameMs, 1e-12);
    EXPECT_STREQ(std::string("unsupported"), std::string(gpuSampleStateName(GpuSampleState::Unsupported)));
    EXPECT_STREQ(std::string("missing"), std::string(gpuSampleStateName(GpuSampleState::Missing)));
    EXPECT_STREQ(std::string("valid"), std::string(gpuSampleStateName(GpuSampleState::Valid)));
    EXPECT_STREQ(std::string("disjoint"), std::string(gpuSampleStateName(GpuSampleState::Disjoint)));
    EXPECT_STREQ(std::string("invalid"), std::string(gpuSampleStateName(GpuSampleState::Invalid)));
    EXPECT_STREQ(std::string("stale"), std::string(gpuSampleStateName(GpuSampleState::Stale)));
    EXPECT_TRUE(kGpuSampleMaxAgeFrames == 8);
    const QualityDecision decision;
    EXPECT_STREQ(std::string("none"), std::string(decision.frameTimeSource));
}
