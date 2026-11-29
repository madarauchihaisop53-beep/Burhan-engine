// Math foundation for BURHAN ENGINE.
// GLM provides the vector/matrix primitives; this header adds the engine-facing
// TSQ transform type, angle helpers and the small geometric utilities the renderer,
// physics and gizmos share.
#pragma once

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/quaternion.hpp>

#include <cmath>
#include <limits>

namespace burhan {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Position / quaternion rotation / scale. Serialized as euler degrees for humans
// and as a quaternion internally so hierarchy math stays stable.
struct Transform {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};

    glm::mat4 matrix() const {
        glm::mat4 m = glm::translate(glm::mat4(1.0f), position);
        m *= glm::mat4_cast(rotation);
        m = glm::scale(m, scale);
        return m;
    }

    glm::vec3 eulerDegrees() const {
        const glm::vec3 e = glm::eulerAngles(rotation);  // XYZ intrinsic, radians
        return glm::vec3(e.x * kRadToDeg, e.y * kRadToDeg, e.z * kRadToDeg);
    }

    void setEulerDegrees(const glm::vec3& degrees) {
        rotation = glm::quat(glm::vec3(degrees.x * kDegToRad, degrees.y * kDegToRad, degrees.z * kDegToRad));
    }

    static Transform identity() { return Transform{}; }
};

inline bool nearlyEqual(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

inline bool nearlyEqual(const glm::vec3& a, const glm::vec3& b, float eps = 1e-4f) {
    return nearlyEqual(a.x, b.x, eps) && nearlyEqual(a.y, b.y, eps) && nearlyEqual(a.z, b.z, eps);
}

struct AABB {
    glm::vec3 min{0.0f};
    glm::vec3 max{0.0f};
    bool valid = false;

    void grow(const glm::vec3& p) {
        if (!valid) {
            min = p;
            max = p;
            valid = true;
            return;
        }
        min = glm::min(min, p);
        max = glm::max(max, p);
    }

    glm::vec3 center() const { return (min + max) * 0.5f; }
    glm::vec3 extents() const { return (max - min) * 0.5f; }
    float radius() const { return glm::length(extents()); }
};

inline AABB transformAABB(const AABB& box, const glm::mat4& m) {
    AABB out;
    if (!box.valid) {
        return out;
    }
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 corner((i & 1) ? box.max.x : box.min.x,
                               (i & 2) ? box.max.y : box.min.y,
                               (i & 4) ? box.max.z : box.min.z);
        out.grow(glm::vec3(m * glm::vec4(corner, 1.0f)));
    }
    return out;
}

}  // namespace burhan
