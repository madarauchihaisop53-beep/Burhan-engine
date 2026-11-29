#include "math/frustum.hpp"

#include <array>

namespace burhan {
namespace {
Plane normalizePlane(const glm::vec4& p) {
    Plane out;
    const glm::vec3 n(p.x, p.y, p.z);
    const float len = glm::length(n);
    if (len > 1e-6f) {
        out.normal = n / len;
        out.d = p.w / len;
    }
    return out;
}
}  // namespace

void Frustum::fromViewProjection(const glm::mat4& vp) {
    // Column-major GLM: row(i, j) == vp[j][i].
    auto row = [&vp](int i) {
        return glm::vec4(vp[0][i], vp[1][i], vp[2][i], vp[3][i]);
    };
    const glm::vec4 r0 = row(0);
    const glm::vec4 r1 = row(1);
    const glm::vec4 r2 = row(2);
    const glm::vec4 r3 = row(3);

    planes_[Left] = normalizePlane(r3 + r0);
    planes_[Right] = normalizePlane(r3 - r0);
    planes_[Bottom] = normalizePlane(r3 + r1);
    planes_[Top] = normalizePlane(r3 - r1);
    planes_[Near] = normalizePlane(r3 + r2);
    planes_[Far] = normalizePlane(r3 - r2);
}

bool Frustum::containsSphere(const glm::vec3& center, float radius) const {
    for (const auto& plane : planes_) {
        if (plane.distance(center) < -radius) {
            return false;
        }
    }
    return true;
}

bool Frustum::containsAABB(const AABB& box) const {
    if (!box.valid) {
        return false;
    }
    // Positive-vertex test: if the far corner along each plane normal is outside,
    // the entire box is outside.
    for (const auto& plane : planes_) {
        const glm::vec3 positive(plane.normal.x >= 0.0f ? box.max.x : box.min.x,
                                 plane.normal.y >= 0.0f ? box.max.y : box.min.y,
                                 plane.normal.z >= 0.0f ? box.max.z : box.min.z);
        if (plane.distance(positive) < 0.0f) {
            return false;
        }
    }
    return true;
}

}  // namespace burhan
