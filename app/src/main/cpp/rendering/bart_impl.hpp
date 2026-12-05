// BART implementation. Included by bart.hpp; all symbols are inline so no protected build-list
// change is required. Keep the algorithms deterministic: the same telemetry and image must produce
// the same decision on every backend and in every test run.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace burhan {
namespace bart {
namespace detail {

inline float clamp01(float value) { return std::clamp(value, 0.0f, 1.0f); }

inline int roundToInt(float value) { return static_cast<int>(std::lround(value)); }

inline float luminance(float r, float g, float b) {
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

inline float sampleClamped(const uint8_t* source, int width, int height, int channels, int x, int y,
                           int channel) {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return static_cast<float>(source[(static_cast<size_t>(y) * width + x) * channels + channel]);
}

// Catmull-Rom weights. Negative lobes restore edge contrast; clamping the result to the local
// 4-tap range prevents ringing from becoming visible halos.
inline void catmullRomWeights(float t, float* w) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    w[0] = -0.5f * t3 + t2 - 0.5f * t;
    w[1] = 1.5f * t3 - 2.5f * t2 + 1.0f;
    w[2] = -1.5f * t3 + 2.0f * t2 + 0.5f * t;
    w[3] = 0.5f * t3 - 0.5f * t2;
}

// Bilinear fetch with clamp-to-edge addressing, matching GL LINEAR filtering on a clamped sampler.
// `u`/`v` are normalised texture coordinates; texel centres sit at (i + 0.5) / size.
inline float bilinearClampedFloat(const float* source, int width, int height, int channel, float u,
                                  float v) {
    u = std::clamp(u, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    const float px = u * static_cast<float>(width) - 0.5f;
    const float py = v * static_cast<float>(height) - 0.5f;
    const float floorX = std::floor(px);
    const float floorY = std::floor(py);
    const float tx = px - floorX;
    const float ty = py - floorY;
    const int x0 = std::clamp(static_cast<int>(floorX), 0, width - 1);
    const int x1 = std::clamp(static_cast<int>(floorX) + 1, 0, width - 1);
    const int y0 = std::clamp(static_cast<int>(floorY), 0, height - 1);
    const int y1 = std::clamp(static_cast<int>(floorY) + 1, 0, height - 1);
    const auto at = [&](int x, int y) {
        return source[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3u +
                      static_cast<size_t>(channel)];
    };
    const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
    const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
    return top + (bottom - top) * ty;
}

inline std::vector<uint8_t> downsampleArea(const uint8_t* source, int sourceWidth, int sourceHeight,
                                           int channels, int destinationWidth, int destinationHeight) {
    std::vector<uint8_t> output(static_cast<size_t>(destinationWidth) * destinationHeight * channels, 0);
    for (int y = 0; y < destinationHeight; ++y) {
        const int y0 = y * sourceHeight / destinationHeight;
        const int y1 = std::max(y0 + 1, (y + 1) * sourceHeight / destinationHeight);
        for (int x = 0; x < destinationWidth; ++x) {
            const int x0 = x * sourceWidth / destinationWidth;
            const int x1 = std::max(x0 + 1, (x + 1) * sourceWidth / destinationWidth);
            for (int c = 0; c < channels; ++c) {
                float sum = 0.0f;
                int count = 0;
                for (int sy = y0; sy < y1; ++sy) {
                    for (int sx = x0; sx < x1; ++sx) {
                        sum += sampleClamped(source, sourceWidth, sourceHeight, channels, sx, sy, c);
                        ++count;
                    }
                }
                output[(static_cast<size_t>(y) * destinationWidth + x) * channels + c] =
                    static_cast<uint8_t>(std::lround(sum / static_cast<float>(std::max(1, count))));
            }
        }
    }
    return output;
}

}  // namespace detail

inline const char* tierName(CapabilityTier tier) {
    switch (tier) {
        case CapabilityTier::Unknown: return "unknown";
        case CapabilityTier::Low: return "low";
        case CapabilityTier::Medium: return "medium";
        case CapabilityTier::High: return "high";
        case CapabilityTier::Ultra: return "ultra";
    }
    return "unknown";
}

inline const char* thermalName(ThermalState state) {
    switch (state) {
        case ThermalState::Unknown: return "unknown";
        case ThermalState::Nominal: return "nominal";
        case ThermalState::Warm: return "warm";
        case ThermalState::Throttling: return "throttling";
        case ThermalState::Critical: return "critical";
    }
    return "unknown";
}

inline const char* reconstructionName(ReconstructionBackend backend) {
    switch (backend) {
        case ReconstructionBackend::None: return "none";
        case ReconstructionBackend::Spatial: return "spatial";
        case ReconstructionBackend::Temporal: return "temporal";
        case ReconstructionBackend::LocalAi: return "local-ai";
    }
    return "none";
}

inline CapabilityTier classify(const HardwareProfile& profile) {
    const bool noInformation = profile.renderer.empty() && profile.vendor.empty() &&
                               profile.maxTextureSize == 0 && profile.maxTextureUnits == 0 &&
                               profile.maxSamples == 0 && !profile.hdrColor && !profile.depthTextures &&
                               !profile.instancing && profile.memoryBudgetBytes == 0;
    if (noInformation) {
        return CapabilityTier::Unknown;
    }
    int score = 0;
    if (profile.maxTextureSize >= 8192) {
        score += 2;
    } else if (profile.maxTextureSize >= 4096) {
        score += 1;
    }
    if (profile.maxTextureUnits >= 16) {
        score += 2;
    } else if (profile.maxTextureUnits >= 8) {
        score += 1;
    }
    if (profile.maxSamples >= 4) {
        ++score;
    }
    if (profile.hdrColor) {
        ++score;
    }
    if (profile.depthTextures) {
        ++score;
    }
    if (profile.instancing) {
        ++score;
    }
    if (profile.memoryBudgetBytes >= 4ull * 1024ull * 1024ull * 1024ull) {
        score += 2;
    } else if (profile.memoryBudgetBytes >= 2ull * 1024ull * 1024ull * 1024ull) {
        ++score;
    }
    if (profile.cpuCores >= 8) {
        ++score;
    }
    if (score >= 10) {
        return CapabilityTier::Ultra;
    }
    if (score >= 7) {
        return CapabilityTier::High;
    }
    if (score >= 5) {
        return CapabilityTier::Medium;
    }
    return CapabilityTier::Low;
}

inline QualityDecision AdaptiveController::update(const FrameTelemetry& telemetry, double budgetMs) {
    QualityDecision decision;
    const double budget = budgetMs > 0.0 ? budgetMs : settings_.targetFrameMs;
    const double target = budget > 0.0 ? budget : 16.67;
    const ThermalState thermal = thermal_ != nullptr && thermal_->thermalState() != ThermalState::Unknown
                                      ? thermal_->thermalState()
                                      : telemetry.thermal;

    // Frame-time input (P2-BART-2.1). Resolution scale only relieves GPU-bound work, so a fresh valid
    // GPU sample is the input. CPU submission time is used only when no valid GPU sample exists. The
    // previous max(cpu, gpu, present) let the vsync interval and CPU-only hitches drive scale down.
    // A GPU-bound frame therefore ignores CPU time, and a CPU-bound frame with valid GPU timing is
    // not resolution-limited. That is deliberate and is reported via frameTimeSource.
    const bool gpuUsable = telemetry.gpuState == GpuSampleState::Valid && telemetry.gpuFrameMs > 0.0;
    double measured = 0.0;
    const char* source = "none";
    if (gpuUsable) {
        measured = telemetry.gpuFrameMs;
        source = "gpu";
    } else if (telemetry.cpuFrameMs > 0.0) {
        measured = telemetry.cpuFrameMs;
        source = "cpu";
    }
    if (measured <= 0.0) {
        measured = state_.filteredFrameMs > 0.0 ? state_.filteredFrameMs : target;
    }
    decision.frameTimeSource = source;
    if (state_.filteredFrameMs <= 0.0) {
        state_.filteredFrameMs = measured;
    } else {
        // Asymmetric filter: react quickly to a bad frame, recover slowly so a single hitch cannot
        // cause a resolution pump.
        const double alpha = measured > state_.filteredFrameMs ? 0.35 : 0.08;
        state_.filteredFrameMs += alpha * (measured - state_.filteredFrameMs);
    }
    if (gpuUsable) {
        if (state_.filteredGpuMs <= 0.0) {
            state_.filteredGpuMs = telemetry.gpuFrameMs;
        } else {
            const double alpha = telemetry.gpuFrameMs > state_.filteredGpuMs ? 0.35 : 0.08;
            state_.filteredGpuMs += alpha * (telemetry.gpuFrameMs - state_.filteredGpuMs);
        }
    }

    ++state_.framesSinceChange;
    // Thermal pressure (P2-BART-2.2). Level 2 = Critical, level 1 = Throttling. Warm, and a headroom
    // forecast at or above the platform's SEVERE threshold, are guards: they block recovery but never
    // cut on their own. Headroom is advisory until it is validated on a device.
    const ThermalHeadroom headroom = thermal_ != nullptr ? thermal_->thermalHeadroom() : ThermalHeadroom{};
    const bool headroomPredictsSevere = headroom.valid && headroom.value >= 1.0f;
    const int pressureLevel = thermal == ThermalState::Critical      ? 2
                              : thermal == ThermalState::Throttling ? 1
                                                                    : 0;
    const bool thermalThrottle = pressureLevel > 0;
    const bool thermalGuard = thermalThrottle || thermal == ThermalState::Warm || headroomPredictsSevere;
    if (thermalThrottle) {
        ++state_.thermalThrottles;
    }
    // Hysteresis: recovery waits for thermalClearFrames without any guard. Once that clears, the
    // episode is over and a future pressure episode may cut immediately again.
    if (thermalGuard) {
        state_.framesSinceThermalGuard = 0;
    } else if (state_.framesSinceThermalGuard < AdaptiveState::kNoThermalHistory) {
        ++state_.framesSinceThermalGuard;
    }
    const bool recoveryHeld = state_.framesSinceThermalGuard < settings_.thermalClearFrames;
    if (!recoveryHeld) {
        state_.thermalActedLevel = 0;
    }

    if (!toggles_.adaptiveResolution) {
        state_.scale = 1.0f;
        decision.reason = "adaptive resolution disabled";
    } else {
        float nextScale = state_.scale;
        const char* reason = "steady";
        bool recoveryHeldThisFrame = false;
        const double warmBudget = thermal == ThermalState::Warm ? target * 0.95 : target;
        const double overBudget = state_.filteredFrameMs > warmBudget * (1.0 + settings_.deadband);
        const double severelyOver = state_.filteredFrameMs > warmBudget * 1.25;
        const double underBudget = state_.filteredFrameMs < target * (1.0 - settings_.deadband) * 0.85;

        // Floors bound thermal reductions. A decrease can never raise the scale, so a scale already
        // below the floor (from an earlier Critical episode) is held, not lifted.
        const float thermalFloor = pressureLevel == 2   ? settings_.minScale
                                   : pressureLevel == 1 ? std::max(settings_.minScale, settings_.thermalFloorScale)
                                                        : settings_.minScale;
        const float step = std::max(settings_.thermalScalePenalty, settings_.scaleStep);

        // Cooldown applies to thermal cuts as it does to every other change. The only exception is
        // an escalation (Throttling -> Critical, or first pressure in an episode) that has not yet
        // been answered.
        const bool escalation = pressureLevel > state_.thermalActedLevel;
        const bool cooldownElapsed = state_.framesSinceChange >= settings_.cooldownFrames;
        const bool thermalCutDue = thermalThrottle && (escalation || cooldownElapsed);

        // CPU/GPU reasoning: resolution only relieves GPU-bound work. A thermal cut without a valid
        // GPU sample still happens (thermal throttling reduces CPU and GPU clocks alike), but the
        // reason says that relief may be limited.
        const char* pressureName = pressureLevel == 2 ? "thermal critical" : "thermal throttling";
        if (thermalCutDue) {
            nextScale = std::min(state_.scale, std::max(thermalFloor, state_.scale - step));
            state_.thermalActedLevel = pressureLevel;
            reason = gpuUsable ? pressureName : (pressureLevel == 2 ? "thermal critical (cpu-bound: relief limited)"
                                                                    : "thermal throttling (cpu-bound: relief limited)");
        } else if (thermalThrottle) {
            reason = gpuUsable ? "thermal pressure: cooldown" : "thermal pressure: cooldown (cpu-bound)";
        } else if (overBudget && (cooldownElapsed || severelyOver)) {
            // Reached only when no thermal pressure is active, so the budget path uses minScale.
            nextScale = std::min(state_.scale, std::max(settings_.minScale, state_.scale - settings_.scaleStep));
            reason = "frame budget exceeded";
        } else if (underBudget && cooldownElapsed && recoveryHeld) {
            reason = "thermal recovery held";
            recoveryHeldThisFrame = true;
        } else if (underBudget && cooldownElapsed) {
            nextScale = std::min(settings_.maxScale, state_.scale + settings_.scaleStep);
            reason = "frame budget headroom";
        }

        if (std::fabs(nextScale - state_.scale) > 0.0001f) {
            nextScale = std::clamp(nextScale, settings_.minScale, settings_.maxScale);
            if (nextScale > state_.scale) {
                ++state_.scaleIncreases;
            } else {
                ++state_.scaleDecreases;
            }
            state_.scale = nextScale;
            state_.framesSinceChange = 0;
            ++state_.adaptations;
            decision.reason = reason;
        } else if (thermalThrottle || recoveryHeldThisFrame) {
            decision.reason = reason;
        }
    }

    const float scale = toggles_.adaptiveResolution ? state_.scale : 1.0f;
    decision.renderScale = scale;
    decision.lodBias = toggles_.perceptualDetail ? (1.0f - scale) * 2.0f + (thermalThrottle ? 0.5f : 0.0f)
                                                 : 0.0f;
    decision.shadowResolutionScale =
        toggles_.hardwareOptimization ? std::clamp(scale + 0.25f, 0.5f, 1.0f) : 1.0f;
    decision.textureMipBias = toggles_.hardwareOptimization && scale < 0.75f ? 1 : 0;
    decision.reducedShadows = toggles_.hardwareOptimization && (thermalThrottle || scale < 0.75f);
    decision.reducedPost = toggles_.hardwareOptimization &&
                           (thermal == ThermalState::Critical || scale < 0.65f);
    decision.reducedSsao = toggles_.hardwareOptimization &&
                           (thermal == ThermalState::Critical || scale < 0.65f);
    decision.temporalHistoryValid = toggles_.temporalReconstruction &&
                                    (telemetry.frameIndex == lastFrameIndex_ + 1 || lastFrameIndex_ == 0) &&
                                    !thermalThrottle;
    historyValid_ = decision.temporalHistoryValid;
    lastFrameIndex_ = telemetry.frameIndex;
    return decision;
}

inline PerceptualDecision perceptualDetail(const PerceptualInput& input,
                                           const PerceptualSettings& settings) {
    PerceptualDecision decision;
    if (!input.visible) {
        decision.draw = false;
        decision.castShadow = false;
        decision.detailScale = 0.0f;
        decision.shadowScale = 0.0f;
        decision.reason = "culled";
        return decision;
    }
    if (input.selected) {
        decision.reason = "selected: full detail";
        return decision;
    }

    const float importance = detail::clamp01(input.importance);
    int lod = std::max(0, static_cast<int>(std::lround(settings.lodBias)));
    float distanceFactor = 0.0f;
    if (input.distanceToCamera > settings.focusRadius) {
        const float range = std::max(1.0f, settings.maxDistance - settings.focusRadius);
        distanceFactor = detail::clamp01((input.distanceToCamera - settings.focusRadius) / range);
        lod += detail::roundToInt(distanceFactor * static_cast<float>(settings.maxLod));
    }
    if (input.trianglePixels < settings.minTrianglePixels) {
        lod += 2;
    }
    if (input.projectedPixels < 64.0f) {
        ++lod;
    }
    if (input.screenRadius < settings.minScreenRadius) {
        ++lod;
    }
    // Importance protects gameplay-relevant objects from aggressive geometric reduction.
    lod = detail::roundToInt(static_cast<float>(lod) * (1.0f - 0.6f * importance));
    lod = std::clamp(lod, 0, std::max(0, settings.maxLod));

    decision.lod = lod;
    decision.detailScale = detail::clamp01(1.0f - 0.2f * static_cast<float>(lod) - 0.5f * distanceFactor);
    decision.shadowScale = std::clamp(1.0f - 0.25f * static_cast<float>(lod), 0.25f, 1.0f);
    decision.castShadow = input.projectedPixels >= 4.0f && importance > 0.1f;
    if (lod == 0) {
        decision.reason = "full detail";
    } else if (input.trianglePixels < settings.minTrianglePixels) {
        decision.reason = "subpixel triangles";
    } else if (distanceFactor > 0.0f) {
        decision.reason = "distance detail";
    } else {
        decision.reason = "screen-space detail";
    }
    return decision;
}

inline ReconstructionBackend resolveBackend(ReconstructionBackend requested,
                                            const TechniqueToggles& toggles,
                                            const AiBackendStatus& ai,
                                            bool temporalInputsAvailable, std::string* reason) {
    auto setReason = [&](const std::string& text) {
        if (reason != nullptr) {
            *reason = text;
        }
    };
    if (requested == ReconstructionBackend::None) {
        setReason("reconstruction disabled");
        return ReconstructionBackend::None;
    }
    if (requested == ReconstructionBackend::LocalAi) {
        if (toggles.aiReconstruction && ai.compiled && ai.modelLoaded) {
            setReason("local AI model active");
            return ReconstructionBackend::LocalAi;
        }
        if (toggles.spatialReconstruction) {
            setReason(ai.unavailableReason.empty() ? "local AI unavailable; spatial fallback"
                                                   : ai.unavailableReason + "; spatial fallback");
            return ReconstructionBackend::Spatial;
        }
        setReason("local AI unavailable and spatial reconstruction disabled");
        return ReconstructionBackend::None;
    }
    if (requested == ReconstructionBackend::Temporal) {
        if (toggles.temporalReconstruction && temporalInputsAvailable) {
            setReason("temporal accumulation active");
            return ReconstructionBackend::Temporal;
        }
        if (toggles.spatialReconstruction) {
            setReason(temporalInputsAvailable
                          ? "temporal disabled; spatial fallback"
                          : "no valid depth/history target yet; spatial fallback");
            return ReconstructionBackend::Spatial;
        }
        setReason("temporal inputs unavailable and spatial reconstruction disabled");
        return ReconstructionBackend::None;
    }
    if (toggles.spatialReconstruction) {
        setReason("edge-aware spatial reconstruction");
        return ReconstructionBackend::Spatial;
    }
    setReason("spatial reconstruction disabled");
    return ReconstructionBackend::None;
}

inline double meanSquaredError(const uint8_t* reference, const uint8_t* candidate, size_t bytes) {
    if (reference == nullptr || candidate == nullptr || bytes == 0) {
        return 0.0;
    }
    double squared = 0.0;
    for (size_t i = 0; i < bytes; ++i) {
        const double difference = static_cast<double>(reference[i]) - static_cast<double>(candidate[i]);
        squared += difference * difference;
    }
    return squared / static_cast<double>(bytes);
}

inline double psnr(double mse) {
    if (mse <= 0.0) {
        return 99.0;  // identical buffers; capped so logs/JSON remain finite
    }
    return 10.0 * std::log10((255.0 * 255.0) / mse);
}

inline ImageMetrics imageMetrics(const uint8_t* reference, const uint8_t* candidate, int width,
                                 int height, int channels) {
    ImageMetrics metrics;
    if (reference == nullptr || candidate == nullptr || width <= 0 || height <= 0 || channels <= 0) {
        return metrics;
    }
    const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    const size_t bytes = pixels * static_cast<size_t>(channels);
    metrics.mse = meanSquaredError(reference, candidate, bytes);
    metrics.psnr = psnr(metrics.mse);
    double sum = 0.0;
    double sumSquares = 0.0;
    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t* p = reference + i * static_cast<size_t>(channels);
        const float y = channels >= 3 ? detail::luminance(p[0], p[1], p[2]) : static_cast<float>(p[0]);
        sum += y;
        sumSquares += static_cast<double>(y) * y;
    }
    metrics.meanLuminance = sum / static_cast<double>(pixels);
    metrics.luminanceVariance =
        std::max(0.0, sumSquares / static_cast<double>(pixels) -
                          metrics.meanLuminance * metrics.meanLuminance);
    return metrics;
}

inline std::vector<uint8_t> makeReferenceImage(int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    std::vector<uint8_t> image(static_cast<size_t>(width) * height * 4u, 255u);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t offset = (static_cast<size_t>(y) * width + x) * 4u;
            const int gradientR = width > 1 ? x * 255 / (width - 1) : 0;
            const int gradientG = height > 1 ? y * 255 / (height - 1) : 0;
            const bool checker = ((x / 8) + (y / 8)) % 2 == 0;
            // A central high-frequency detail patch (text-like) over smooth gradients: the same
            // image is used for every scale, so detail loss and aliasing are directly measurable.
            const bool detailPatch = x > width / 3 && x < (width * 2) / 3 && y > height / 3 &&
                                     y < (height * 2) / 3;
            const int detail = detailPatch ? (((x + y) % 2) == 0 ? 240 : 24) : 0;
            image[offset + 0] = static_cast<uint8_t>(gradientR);
            image[offset + 1] = static_cast<uint8_t>(gradientG);
            image[offset + 2] =
                static_cast<uint8_t>(detailPatch ? detail : (checker ? 48 : 192));
            image[offset + 3] = 255;
        }
    }
    return image;
}

inline std::vector<uint8_t> upscaleSpatial(const uint8_t* source, int sourceWidth, int sourceHeight,
                                           int channels, int destinationWidth, int destinationHeight,
                                           float sharpness) {
    if (source == nullptr || sourceWidth <= 0 || sourceHeight <= 0 || destinationWidth <= 0 ||
        destinationHeight <= 0 || channels <= 0 || channels > 4) {
        return {};
    }
    // Separable bicubic reconstruction: conventional, deterministic, and runnable on the CPU for
    // tests/benchmarks. The GPU shader implements the same filter; this is the reference for it.
    std::vector<float> horizontal(static_cast<size_t>(destinationWidth) * sourceHeight * channels, 0.0f);
    for (int y = 0; y < sourceHeight; ++y) {
        for (int x = 0; x < destinationWidth; ++x) {
            const float sourceX = (static_cast<float>(x) + 0.5f) * static_cast<float>(sourceWidth) /
                                      static_cast<float>(destinationWidth) -
                                  0.5f;
            const int base = static_cast<int>(std::floor(sourceX));
            const float t = sourceX - static_cast<float>(base);
            float weights[4];
            detail::catmullRomWeights(t, weights);
            for (int c = 0; c < channels; ++c) {
                float value = 0.0f;
                for (int tap = 0; tap < 4; ++tap) {
                    value += weights[tap] *
                             detail::sampleClamped(source, sourceWidth, sourceHeight, channels,
                                                   base + tap - 1, y, c);
                }
                horizontal[(static_cast<size_t>(y) * destinationWidth + x) * channels + c] = value;
            }
        }
    }
    std::vector<uint8_t> output(static_cast<size_t>(destinationWidth) * destinationHeight * channels, 0);
    for (int y = 0; y < destinationHeight; ++y) {
        const float sourceY = (static_cast<float>(y) + 0.5f) * static_cast<float>(sourceHeight) /
                                  static_cast<float>(destinationHeight) -
                              0.5f;
        const int base = static_cast<int>(std::floor(sourceY));
        const float t = sourceY - static_cast<float>(base);
        float weights[4];
        detail::catmullRomWeights(t, weights);
        for (int x = 0; x < destinationWidth; ++x) {
            for (int c = 0; c < channels; ++c) {
                float value = 0.0f;
                for (int tap = 0; tap < 4; ++tap) {
                    const int sy = std::clamp(base + tap - 1, 0, sourceHeight - 1);
                    value += weights[tap] *
                             horizontal[(static_cast<size_t>(sy) * destinationWidth + x) * channels + c];
                }
                output[(static_cast<size_t>(y) * destinationWidth + x) * channels + c] =
                    static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 255.0f)));
            }
        }
    }

    const float amount = std::clamp(sharpness, 0.0f, 1.0f) * 0.6f;
    if (amount > 0.0f) {
        const std::vector<uint8_t> baseImage = output;
        for (int y = 0; y < destinationHeight; ++y) {
            for (int x = 0; x < destinationWidth; ++x) {
                for (int c = 0; c < channels; ++c) {
                    const float center =
                        detail::sampleClamped(baseImage.data(), destinationWidth, destinationHeight,
                                              channels, x, y, c);
                    const float blur =
                        (detail::sampleClamped(baseImage.data(), destinationWidth, destinationHeight,
                                               channels, x - 1, y, c) +
                         detail::sampleClamped(baseImage.data(), destinationWidth, destinationHeight,
                                               channels, x + 1, y, c) +
                         detail::sampleClamped(baseImage.data(), destinationWidth, destinationHeight,
                                               channels, x, y - 1, c) +
                         detail::sampleClamped(baseImage.data(), destinationWidth, destinationHeight,
                                               channels, x, y + 1, c)) *
                        0.25f;
                    const float sharpened = center + amount * (center - blur);
                    output[(static_cast<size_t>(y) * destinationWidth + x) * channels + c] =
                        static_cast<uint8_t>(std::lround(std::clamp(sharpened, 0.0f, 255.0f)));
                }
            }
        }
    }
    return output;
}

inline std::vector<float> upscaleSpatialLinear(const float* source, int sourceWidth, int sourceHeight,
                                              int destinationWidth, int destinationHeight,
                                              float sharpness) {
    if (source == nullptr || sourceWidth <= 0 || sourceHeight <= 0 || destinationWidth <= 0 ||
        destinationHeight <= 0) {
        return {};
    }
    const float sw = static_cast<float>(sourceWidth);
    const float sh = static_cast<float>(sourceHeight);
    const float srcTexelX = 1.0f / sw;
    const float srcTexelY = 1.0f / sh;
    const float outTexelX = 1.0f / static_cast<float>(destinationWidth);
    const float outTexelY = 1.0f / static_cast<float>(destinationHeight);
    const float amount = detail::clamp01(sharpness) * 0.6f;
    const auto luma = [](const float* c) { return detail::luminance(c[0], c[1], c[2]); };

    std::vector<float> output(static_cast<size_t>(destinationWidth) * destinationHeight * 3u, 0.0f);
    for (int y = 0; y < destinationHeight; ++y) {
        for (int x = 0; x < destinationWidth; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(destinationWidth);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(destinationHeight);

            // Catmull-Rom reconstruction over the 4x4 texel-centre taps (shader lines 25-48).
            const float px = u * sw - 0.5f;
            const float py = v * sh - 0.5f;
            const float baseX = std::floor(px);
            const float baseY = std::floor(py);
            float wx[4];
            float wy[4];
            detail::catmullRomWeights(px - baseX, wx);
            detail::catmullRomWeights(py - baseY, wy);

            float color[3] = {0.0f, 0.0f, 0.0f};
            for (int c = 0; c < 3; ++c) {
                float value = 0.0f;
                for (int ty = 0; ty < 4; ++ty) {
                    float row = 0.0f;
                    for (int tx = 0; tx < 4; ++tx) {
                        const float su = (baseX + static_cast<float>(tx - 1) + 0.5f) * srcTexelX;
                        const float sv = (baseY + static_cast<float>(ty - 1) + 0.5f) * srcTexelY;
                        row += wx[tx] * detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, su, sv);
                    }
                    value += wy[ty] * row;
                }
                color[c] = value;
            }

            // Cross-neighbourhood clamp (shader lines 50-65): bounds ringing in source space.
            float minColor[3];
            float maxColor[3];
            for (int c = 0; c < 3; ++c) {
                const float centre = detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u, v);
                const float xp = detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u + srcTexelX, v);
                const float xn = detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u - srcTexelX, v);
                const float yp = detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u, v + srcTexelY);
                const float yn = detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u, v - srcTexelY);
                minColor[c] = std::min(std::min(centre, std::min(xp, xn)), std::min(yp, yn));
                maxColor[c] = std::max(std::max(centre, std::max(xp, xn)), std::max(yp, yn));
                color[c] = std::clamp(color[c], minColor[c], maxColor[c]);
            }

            // Restrained local contrast (shader lines 67-80). The floor replaces the old [0,1] clamp:
            // linear HDR above 1.0 is kept for the tone map; only negative light is removed.
            if (amount > 0.0f) {
                float blur[3];
                for (int c = 0; c < 3; ++c) {
                    blur[c] = (detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u + outTexelX, v) +
                               detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u - outTexelX, v) +
                               detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u, v + outTexelY) +
                               detail::bilinearClampedFloat(source, sourceWidth, sourceHeight, c, u, v - outTexelY)) *
                              0.25f;
                }
                float sharpened[3];
                for (int c = 0; c < 3; ++c) {
                    sharpened[c] = color[c] + amount * (color[c] - blur[c]);
                }
                // Chroma preservation: apply only the luma change to every channel.
                const float lumaDelta = luma(sharpened) - luma(color);
                for (int c = 0; c < 3; ++c) {
                    color[c] = std::max(color[c] + lumaDelta, 0.0f);
                }
            }

            const size_t offset = (static_cast<size_t>(y) * destinationWidth + x) * 3u;
            output[offset + 0] = color[0];
            output[offset + 1] = color[1];
            output[offset + 2] = color[2];
        }
    }
    return output;
}

inline std::vector<BenchmarkResult> runReconstructionBenchmark(int width, int height) {
    width = std::max(8, width);
    height = std::max(8, height);
    const std::vector<uint8_t> reference = makeReferenceImage(width, height);
    const std::array<float, 4> scales{1.0f, 0.75f, 0.5f, 0.35f};
    std::vector<BenchmarkResult> results;
    results.reserve(scales.size());
    for (float scale : scales) {
        const int sourceWidth = std::max(1, detail::roundToInt(static_cast<float>(width) * scale));
        const int sourceHeight = std::max(1, detail::roundToInt(static_cast<float>(height) * scale));
        const std::vector<uint8_t> source =
            scale >= 1.0f ? reference
                          : detail::downsampleArea(reference.data(), width, height, 4, sourceWidth,
                                                   sourceHeight);
        const std::vector<uint8_t> reconstructed =
            upscaleSpatial(source.data(), sourceWidth, sourceHeight, 4, width, height,
                           scale >= 1.0f ? 0.0f : 0.25f);
        BenchmarkResult result;
        result.name = scale >= 1.0f ? "original" : "bart_spatial_" + std::to_string(scale);
        result.sourceWidth = sourceWidth;
        result.sourceHeight = sourceHeight;
        result.outputWidth = width;
        result.outputHeight = height;
        result.sourcePixels = static_cast<double>(sourceWidth) * sourceHeight;
        result.outputPixels = static_cast<double>(width) * height;
        result.estimatedGpuWorkRatio = result.sourcePixels / result.outputPixels;
        result.quality = imageMetrics(reference.data(), reconstructed.data(), width, height, 4);
        result.bytesSampled = static_cast<uint64_t>(source.size() + reconstructed.size());
        results.push_back(result);
    }
    return results;
}

}  // namespace bart
}  // namespace burhan