// Ray utilities shared by editor picking, gizmo axis dragging and physics raycasts.
#pragma once

#include "math/math.hpp"

namespace burhan {

struct Ray {
    glm::vec3 origin{0.0f};
    glm::vec3 direction{0.0f, 0.0f, -1.0f};  // normalized

    glm::vec3 at(float t) const { return origin + direction * t; }
};

struct RayHit {
    bool hit = false;
    float t = 0.0f;
    glm::vec3 point{0.0f};
};

Ray makeRayFromViewport(const glm::mat4& view, const glm::mat4& projection, glm::vec2 normalizedDevice);

bool intersectRayAABB(const Ray& ray, const AABB& box, RayHit* out);
bool intersectRaySphere(const Ray& ray, const glm::vec3& center, float radius, RayHit* out);
bool intersectRayPlane(const Ray& ray, const glm::vec3& planePoint, const glm::vec3& planeNormal, RayHit* out);
// Shortest distance between an infinite line (origin, dir) and a ray; used to pick
// gizmo axes with a screen-space tolerance derived from world size.
float distanceRayToLine(const Ray& ray, const glm::vec3& lineOrigin, const glm::vec3& lineDir);
// Closest parameter on a line to a given ray (gizmo drag projection).
bool closestPointOnLine(const Ray& ray, const glm::vec3& lineOrigin, const glm::vec3& lineDir, float* outT);

}  // namespace burhan
