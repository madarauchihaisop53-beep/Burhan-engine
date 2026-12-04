#pragma once

// SSAO support logic — BURHAN ENGINE P1.10.
//
// Header-only on purpose, like bart.hpp: `CMakeLists.txt` is a protected path and the host build
// compiles every header through the test translation units, so this logic is available to Android,
// host tests and future backends with no build-system change. No GL, no RHI types beyond glm: the
// sampling kernel and the quality resolution are plain functions of their inputs.
//
// Design rules:
//   * Deterministic. The kernel is generated from a fixed seed; the same build emits the same
//     kernel on every run, so two devices with the same tier draw the same samples.
//   * Hemisphere, not sphere: samples live in tangent space with z >= 0 and are cosine-weighted so
//     they cluster near the surface normal instead of wasting taps behind it.
//   * Progressive spacing. Early taps are short (contact detail), late taps reach the radius
//     (broad occlusion); linear spacing spends taps where the range check throws them away.
//   * Quality is a tier, not a slider: host code resolves Low/Medium/High once per frame and passes
//     the tap count down as a uniform. Changing quality never rebuilds targets or programs.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>

#include <glm/glm.hpp>

namespace burhan {
namespace ssao {

constexpr int kMaxSamples = 32;
constexpr int kLowSamples = 8;
constexpr int kMediumSamples = 16;
constexpr int kHighSamples = 32;

// 0 = auto, 1 = Low, 2 = Medium, 3 = High. Auto resolves to Medium: it is the tier that is safe on
// any device that cleared the capability gate, and the capability tier rewrites it at startup when
// it knows the sampler budget.
constexpr int kAutoQuality = 0;
constexpr int kLow = 1;
constexpr int kMedium = 2;
constexpr int kHigh = 3;

// Fixed seed: kernel values are part of the shipped shader contract (the fragment shader treats
// the array as an opaque table), so they must not drift between runs or builds.
inline constexpr uint32_t kKernelSeed = 0xB055A0U;

struct KernelTable {
    std::array<glm::vec4, kMaxSamples> samples{};
};

// Cosine-weighted hemisphere directions, z >= 0, scaled by lerped(0.1, 1.0, (i/31)^2) so the first
// taps hug the surface and the last taps span the radius. Deterministic across runs and platforms.
inline KernelTable kernelSamples() {
    std::mt19937 rng(kKernelSeed);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    KernelTable table;
    constexpr float kTwoPi = 6.2831853071795864769f;
    for (int i = 0; i < kMaxSamples; ++i) {
        const float u = unit(rng);
        const float v = unit(rng);
        const float r = std::sqrt(u);
        const float theta = kTwoPi * v;
        glm::vec3 dir(r * std::cos(theta), r * std::sin(theta), std::sqrt(std::max(0.0f, 1.0f - u)));
        const float t = static_cast<float>(i) / static_cast<float>(kMaxSamples - 1);
        const float scale = 0.1f + (1.0f - 0.1f) * t * t;
        dir *= scale;
        table.samples[static_cast<size_t>(i)] = glm::vec4(dir, 1.0f);
    }
    return table;
}

inline int samplesForQuality(int quality) {
    switch (quality) {
        case kLow: return kLowSamples;
        case kMedium: return kMediumSamples;
        case kHigh: return kHighSamples;
        default: return kMediumSamples;
    }
}

inline const char* qualityName(int quality) {
    switch (quality) {
        case kLow: return "low";
        case kMedium: return "medium";
        case kHigh: return "high";
        default: return "auto";
    }
}

// Resolves the effective per-frame tier from the requested settings value (0 = auto). BART may
// reduce the tier by one under thermal/scale pressure; it never reduces Low, and it never raises
// the requested tier. Out-of-range inputs clamp: this runs on stored settings, so garbage from a
// config file must degrade, not crash or run with zero taps.
inline int resolveQuality(int requested, bool bartReduce) {
    int resolved = requested;
    if (resolved <= kAutoQuality) {
        resolved = kMedium;  // unresolved auto: the capability tier is the one that may pick otherwise
    }
    resolved = std::clamp(resolved, kLow, kHigh);
    if (bartReduce && resolved > kLow) {
        --resolved;
    }
    return resolved;
}

}  // namespace ssao
}  // namespace burhan
