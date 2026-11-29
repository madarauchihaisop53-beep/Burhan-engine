// View frustum extracted from a view-projection matrix; used by the renderer for
// CPU frustum culling and by the editor for picking/debug overlays.
#pragma once

#include "math/math.hpp"

namespace burhan {

struct Plane {
    // ax + by + cz + d = 0, normalized so distance() is in world units.
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    float d = 0.0f;

    float distance(const glm::vec3& p) const { return glm::dot(normal, p) + d; }
};

class Frustum {
public:
    enum Side { Left = 0, Right, Bottom, Top, Near, Far, Count };

    void fromViewProjection(const glm::mat4& viewProj);

    bool containsSphere(const glm::vec3& center, float radius) const;
    bool containsAABB(const AABB& box) const;
    const Plane& plane(Side side) const { return planes_[side]; }

private:
    Plane planes_[Count];
};

}  // namespace burhan
