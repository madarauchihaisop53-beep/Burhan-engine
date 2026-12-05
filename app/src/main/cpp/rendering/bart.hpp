// BART — BURHAN ADAPTIVE REALITY TECHNOLOGY.
//
// BART is the engine's adaptive graphics system. It is deliberately *not* a post-process effect:
// bloom belongs to the post chain, and BART-99 (extreme asset compression/reconstruction) is a
// separate research programme. BART decides, every frame, how much rendering work is worth doing to
// preserve perceived quality on the hardware that is actually present.
//
// The system is header-only on purpose. `CMakeLists.txt` and `tests/CMakeLists.txt` are protected
// paths in this repository, and the host build script already compiles every header through the
// test translation units. Keeping the implementation here makes BART available to Android, host
// tests and future backends without silently requiring a build-system approval.
//
// Design rules:
//   * The RHI is the only GPU surface. BART never includes GL/Vulkan/Metal headers.
//   * Every technique can be toggled independently and has a conventional fallback.
//   * AI reconstruction is an optional backend. No model is shipped, no inference is claimed and
//     the non-AI path is fully functional on its own.
//   * Decisions are deterministic functions of measured state; the same inputs give the same
//     output, so the benchmark harness can compare BART off against BART on.
//   * Nothing here pretends to measure thermals. A thermal provider is injected by the platform;
//     when it is absent, thermal throttling is reported as unknown and not applied.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace burhan {
namespace bart {

// ---------------------------------------------------------------------------------------------
// Capability tiers
// ---------------------------------------------------------------------------------------------

enum class CapabilityTier : uint8_t {
    Unknown = 0,
    Low = 1,
    Medium = 2,
    High = 3,
    Ultra = 4,
};

const char* tierName(CapabilityTier tier);

struct HardwareProfile {
    std::string renderer;
    std::string vendor;
    int maxTextureSize = 0;
    int maxTextureUnits = 0;
    int maxSamples = 0;
    bool hdrColor = false;
    bool depthTextures = false;
    bool instancing = false;
    uint64_t memoryBudgetBytes = 0;  // 0 = unknown, not "no memory"
    int cpuCores = 1;
};

// Tiering is based on measured capability, not a device name. A Galaxy A17 5G can land in whatever
// tier its real capabilities justify; it is a compatibility target, not a ceiling.
CapabilityTier classify(const HardwareProfile& profile);

// ---------------------------------------------------------------------------------------------
// Frame telemetry + thermal input
// ---------------------------------------------------------------------------------------------

enum class ThermalState : uint8_t {
    Unknown = 0,
    Nominal,
    Warm,
    Throttling,
    Critical,
};

const char* thermalName(ThermalState state);

// Validity of the GPU frame time BART is given (P2-BART-2.1). Only Valid feeds the controller; every
// other state falls back to CPU submission time, and the state is reported so the fallback is visible.
enum class GpuSampleState : uint8_t {
    Unsupported,  // the platform cannot time GPU work (no EXT_disjoint_timer_query)
    Missing,      // supported, but no sample has completed yet
    Valid,        // completed, not disturbed by a disjoint event, and recent
    Disjoint,     // a GPU disjoint event invalidated the sample; its value is discarded
    Invalid,      // completed but implausible (zero or beyond the plausibility bound)
    Stale,        // was valid, but is older than kGpuSampleMaxAgeFrames
};

inline const char* gpuSampleStateName(GpuSampleState state) {
    switch (state) {
        case GpuSampleState::Unsupported: return "unsupported";
        case GpuSampleState::Missing: return "missing";
        case GpuSampleState::Valid: return "valid";
        case GpuSampleState::Disjoint: return "disjoint";
        case GpuSampleState::Invalid: return "invalid";
        case GpuSampleState::Stale: return "stale";
    }
    return "unsupported";
}

// A valid GPU sample older than this many frames is stale. The timer retires results about two
// frames after they are issued, so 8 leaves room for a busy ring without trusting old data.
inline constexpr uint64_t kGpuSampleMaxAgeFrames = 8;

struct FrameTelemetry {
    double cpuFrameMs = 0.0;       // CPU submission time of the previous frame
    // GPU time of the latest sample, in ms. Set by the renderer only, and only when gpuState is Valid;
    // otherwise negative. Nothing else may write this field, so an unverified value cannot reach
    // the controller.
    double gpuFrameMs = -1.0;
    GpuSampleState gpuState = GpuSampleState::Unsupported;
    uint64_t gpuSampleFrame = 0;   // frame index of the sample behind gpuState
    // Present/vsync interval. Telemetry only: it is the display rate, not a cost, and the controller
    // does not use it.
    double presentMs = -1.0;       // negative = not available
    uint64_t frameIndex = 0;
    ThermalState thermal = ThermalState::Unknown;
};

// Advisory, dimensionless thermal headroom (P2-BART-2.2). `value` is a non-negative normalised
// figure that the platform defines; 1.0 is its SEVERE-throttling threshold. It is NOT a temperature
// and must never be converted to one. `forecastSeconds` is the horizon the platform was asked about.
struct ThermalHeadroom {
    bool valid = false;
    float value = 0.0f;
    int forecastSeconds = 0;
};

// The platform implements this. The engine never guesses a temperature. Thermal status is platform
// throttling state; it is not battery, GPU or SoC temperature.
class ThermalProvider {
public:
    virtual ~ThermalProvider() = default;
    virtual ThermalState thermalState() const = 0;
    // Optional. Providers without a headroom signal keep the default (invalid), which the controller
    // treats as "no forecast", not as zero headroom.
    virtual ThermalHeadroom thermalHeadroom() const { return {}; }
};

// ---------------------------------------------------------------------------------------------
// Technique toggles
// ---------------------------------------------------------------------------------------------

struct TechniqueToggles {
    bool adaptiveResolution = true;
    bool perceptualDetail = true;
    bool spatialReconstruction = true;
    bool temporalReconstruction = false;  // experimental; requires history and motion vectors
    // Optional local AI reconstruction. Defaults off because no inference runtime/model is shipped.
    bool aiReconstruction = false;
    bool assetEnhancement = true;
    bool hardwareOptimization = true;
};

struct AdaptiveSettings {
    float targetFrameMs = 16.67f;
    float minScale = 0.5f;            // never render below this fraction of native per axis
    float maxScale = 1.0f;            // >1 allowed only if the caller explicitly asks (supersampling)
    float scaleStep = 0.05f;
    float deadband = 0.08f;           // ignore small errors instead of oscillating
    int cooldownFrames = 8;           // frames between changes
    float thermalScalePenalty = 0.15f;
    // Thermal governor (P2-BART-2.2). Throttling never cuts below thermalFloorScale; Critical may go
    // down to minScale. Pressure must be absent (and no guard active) for thermalClearFrames before
    // any recovery step, which is the hysteresis that stops throttle/recover oscillation.
    float thermalFloorScale = 0.70f;
    int thermalClearFrames = 90;
    float temporalHistoryWeight = 0.90f;
};

struct AdaptiveState {
    float scale = 1.0f;
    int framesSinceChange = 0;
    double filteredFrameMs = 0.0;
    double filteredGpuMs = 0.0;
    uint64_t adaptations = 0;
    uint64_t thermalThrottles = 0;
    uint64_t scaleIncreases = 0;
    uint64_t scaleDecreases = 0;
    // Thermal governor memory (P2-BART-2.2). `framesSinceThermalGuard` saturates at
    // kNoThermalHistory so a session that never saw thermal pressure is never held back.
    // `thermalActedLevel` is the highest pressure level already answered in this episode
    // (0 none, 1 Throttling, 2 Critical); a higher level may cut immediately, cooldown notwithstanding.
    static constexpr int kNoThermalHistory = 1 << 30;
    int framesSinceThermalGuard = kNoThermalHistory;
    int thermalActedLevel = 0;
};

// The chosen frame workload. `renderScale` applies to both axes; the renderer computes integer
// extents from it. `reconstructionScale` is the ratio the upscaler must invert.
struct QualityDecision {
    float renderScale = 1.0f;
    float lodBias = 0.0f;
    float shadowResolutionScale = 1.0f;
    int textureMipBias = 0;
    bool temporalHistoryValid = false;
    bool reducedShadows = false;
    bool reducedPost = false;
    // Under severe pressure BART lowers SSAO quality by one tier instead of dropping it outright:
    // contact occlusion degrades gracefully rather than vanishing.
    bool reducedSsao = false;
    const char* reason = "steady";
    // Which measurement drove this decision: "gpu" (a valid GPU sample), "cpu" (fallback) or "none".
    const char* frameTimeSource = "none";
};

class AdaptiveController {
public:
    AdaptiveController() = default;

    void configure(const AdaptiveSettings& settings, const TechniqueToggles& toggles) {
        settings_ = settings;
        toggles_ = toggles;
        settings_.minScale = std::clamp(settings_.minScale, 0.25f, 1.0f);
        settings_.maxScale = std::clamp(settings_.maxScale, settings_.minScale, 2.0f);
        settings_.scaleStep = std::clamp(settings_.scaleStep, 0.01f, 0.5f);
    }
    const AdaptiveSettings& settings() const { return settings_; }
    const TechniqueToggles& toggles() const { return toggles_; }
    void setThermalProvider(const ThermalProvider* provider) { thermal_ = provider; }
    const ThermalProvider* thermalProvider() const { return thermal_; }

    // Call once per frame with the previous frame's timing. `budgetMs` is authoritative; it lets
    // a 30 fps experience target 33.3 ms instead of fighting a 60 fps default.
    QualityDecision update(const FrameTelemetry& telemetry, double budgetMs);

    const AdaptiveState& state() const { return state_; }
    void reset() {
        state_ = {};
        historyValid_ = false;
    }

private:
    AdaptiveSettings settings_{};
    TechniqueToggles toggles_{};
    const ThermalProvider* thermal_ = nullptr;
    AdaptiveState state_{};
    bool historyValid_ = false;
    uint64_t lastFrameIndex_ = 0;
};

// ---------------------------------------------------------------------------------------------
// Perceptual detail management
// ---------------------------------------------------------------------------------------------

struct PerceptualSettings {
    // A triangle smaller than this in screen space stops paying for high-detail geometry.
    float minTrianglePixels = 4.0f;
    // Objects below this projected radius are candidates for LOD reduction.
    float minScreenRadius = 0.02f;
    // Detail is preserved inside this radius from the camera target, then falls off.
    float focusRadius = 12.0f;
    float maxDistance = 120.0f;
    float lodBias = 0.0f;
    int maxLod = 4;
};

struct PerceptualInput {
    float distanceToCamera = 0.0f;
    float screenRadius = 1.0f;   // projected radius in pixels
    float projectedPixels = 1.0f;  // approximate covered pixels (area)
    float trianglePixels = 1.0f;   // projected area / triangle count
    float importance = 1.0f;       // 0..1; selection/gameplay can raise it
    bool visible = true;
    bool selected = false;
};

struct PerceptualDecision {
    bool draw = true;
    int lod = 0;
    float detailScale = 1.0f;  // 1 = full detail, 0 = minimum
    float shadowScale = 1.0f;
    bool castShadow = true;
    const char* reason = "full detail";
};

// Screen-space-error-inspired detail selection, but bounded by perception: tiny projected triangles
// and distant low-importance objects cannot be seen, so their cost is not spent. Selected or
// important objects keep detail, so the method never removes what the user is actually looking at.
PerceptualDecision perceptualDetail(const PerceptualInput& input, const PerceptualSettings& settings);

// Integer LOD mesh helper: selects a mesh from a real, caller-provided LOD chain (index 0 is the
// authored mesh). Returns nullptr only when `lods` is empty or the entry is null.
template <typename T>
const T* selectLod(const std::vector<const T*>& lods, int lod) {
    if (lods.empty()) {
        return nullptr;
    }
    const int clamped = std::clamp(lod, 0, static_cast<int>(lods.size()) - 1);
    return lods[static_cast<size_t>(clamped)];
}

// ---------------------------------------------------------------------------------------------
// Reconstruction / upscaling
// ---------------------------------------------------------------------------------------------

enum class ReconstructionBackend : uint8_t {
    None = 0,
    Spatial,    // conventional edge-aware spatial upscaler; always available
    Temporal,   // conventional history accumulation; experimental, requires motion vectors
    LocalAi,    // optional external local inference; only usable when a model is actually present
};

const char* reconstructionName(ReconstructionBackend backend);

struct ReconstructionSettings {
    ReconstructionBackend backend = ReconstructionBackend::Spatial;
    float sharpness = 0.25f;   // 0..1, RCAS-style local contrast restoration after upscale
    float radius = 1.0f;       // source-texel sampling radius
    bool chromaPreservation = true;
    bool antiGhosting = true;
    float historyWeight = 0.90f;
};

// Local AI is never assumed. A caller must supply a real model path and report support. Until then
// every request for LocalAi resolves to a conventional backend and says so.
struct AiBackendStatus {
    bool compiled = false;
    bool modelLoaded = false;
    std::string modelPath;
    std::string unavailableReason = "no local inference runtime or model is present in this build";
};

ReconstructionBackend resolveBackend(ReconstructionBackend requested, const TechniqueToggles& toggles,
                                      const AiBackendStatus& ai, bool temporalInputsAvailable,
                                      std::string* reason);

// ---------------------------------------------------------------------------------------------
// Quality measurement
// ---------------------------------------------------------------------------------------------

// Mean squared error and PSNR over RGBA8 or float luminance buffers. Callers use the exact same
// frame for reference and candidate, so the numbers describe reconstruction error, not taste.
double meanSquaredError(const uint8_t* reference, const uint8_t* candidate, size_t bytes);
double psnr(double mse);

struct ImageMetrics {
    double mse = 0.0;
    double psnr = 0.0;
    double meanLuminance = 0.0;
    double luminanceVariance = 0.0;
};

ImageMetrics imageMetrics(const uint8_t* reference, const uint8_t* candidate, int width, int height,
                          int channels);

// A deterministic test image with edges, gradients and high-frequency detail. Both the benchmark
// and the unit tests use it so quality numbers are reproducible without a GPU or a scene file.
std::vector<uint8_t> makeReferenceImage(int width, int height);

// Conventional separable upscale used by the benchmark and available to any backend as a
// deterministic CPU reference. RGBA8, channel count 1..4, edge-clamped.
std::vector<uint8_t> upscaleSpatial(const uint8_t* source, int sourceWidth, int sourceHeight,
                                    int channels, int destinationWidth, int destinationHeight,
                                    float sharpness);

// Linear-HDR CPU reference of bart_spatial.frag (P2-BART-2.4). RGB float input and output, row-major.
// It follows the shader step for step: bilinear fetches with clamp-to-edge, Catmull-Rom taps at
// texel centres, the cross-neighbourhood clamp, the luma-preserving sharpen that samples the source
// at output-texel offsets, and a non-negative floor. There is NO upper clamp, so values above 1.0
// survive. Returns an empty vector for invalid arguments.
std::vector<float> upscaleSpatialLinear(const float* source, int sourceWidth, int sourceHeight,
                                        int destinationWidth, int destinationHeight,
                                        float sharpness);

// ---------------------------------------------------------------------------------------------
// Benchmark harness
// ---------------------------------------------------------------------------------------------

struct BenchmarkResult {
    std::string name;
    int sourceWidth = 0;
    int sourceHeight = 0;
    int outputWidth = 0;
    int outputHeight = 0;
    double sourcePixels = 0.0;
    double outputPixels = 0.0;
    double estimatedGpuWorkRatio = 0.0;  // (source/output)^2; a workload model, not a GPU timer
    ImageMetrics quality{};              // measured against the reference image
    uint64_t bytesSampled = 0;
};

// Deterministic original-vs-BART comparison: downsample-like spatial reconstruction of a
// synthetic reference, with the actual image metrics and a clearly-labelled workload model.
// GPU frame times must come from a device benchmark; this function does not invent them.
std::vector<BenchmarkResult> runReconstructionBenchmark(int width = 128, int height = 128);

}  // namespace bart
}  // namespace burhan
#include "rendering/bart_impl.hpp"
