#include "math/ray.hpp"

#include <limits>

namespace burhan {

Ray makeRayFromViewport(const glm::mat4& view, const glm::mat4& projection, glm::vec2 ndc) {
    const glm::mat4 invVP = glm::inverse(projection * view);
    glm::vec4 nearPoint = invVP * glm::vec4(ndc.x, ndc.y, -1.0f, 1.0f);
    glm::vec4 farPoint = invVP * glm::vec4(ndc.x, ndc.y, 1.0f, 1.0f);
    if (std::fabs(nearPoint.w) < 1e-8f || std::fabs(farPoint.w) < 1e-8f) {
        return Ray{};
    }
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;
    Ray ray;
    ray.origin = glm::vec3(nearPoint);
    ray.direction = glm::normalize(glm::vec3(farPoint - nearPoint));
    return ray;
}

bool intersectRayAABB(const Ray& ray, const AABB& box, RayHit* out) {
    if (!box.valid) {
        return false;
    }
    float tmin = -std::numeric_limits<float>::infinity();
    float tmax = std::numeric_limits<float>::infinity();
    for (int axis = 0; axis < 3; ++axis) {
        const float o = ray.origin[axis];
        const float d = ray.direction[axis];
        if (std::fabs(d) < 1e-8f) {
            if (o < box.min[axis] || o > box.max[axis]) {
                return false;
            }
            continue;
        }
        float t1 = (box.min[axis] - o) / d;
        float t2 = (box.max[axis] - o) / d;
        if (t1 > t2) {
            const float tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        tmin = t1 > tmin ? t1 : tmin;
        tmax = t2 < tmax ? t2 : tmax;
        if (tmin > tmax) {
            return false;
        }
    }
    if (tmax < 0.0f) {
        return false;
    }
    const float t = tmin >= 0.0f ? tmin : tmax;
    if (out != nullptr) {
        out->hit = true;
        out->t = t;
        out->point = ray.at(t);
    }
    return true;
}

bool intersectRaySphere(const Ray& ray, const glm::vec3& center, float radius, RayHit* out) {
    const glm::vec3 oc = ray.origin - center;
    const float a = glm::dot(ray.direction, ray.direction);
    const float b = 2.0f * glm::dot(oc, ray.direction);
    const float c = glm::dot(oc, oc) - radius * radius;
    const float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) {
        return false;
    }
    const float sq = std::sqrt(disc);
    float t = (-b - sq) / (2.0f * a);
    if (t < 0.0f) {
        t = (-b + sq) / (2.0f * a);
    }
    if (t < 0.0f) {
        return false;
    }
    if (out != nullptr) {
        out->hit = true;
        out->t = t;
        out->point = ray.at(t);
    }
    return true;
}

bool intersectRayPlane(const Ray& ray, const glm::vec3& planePoint, const glm::vec3& planeNormal, RayHit* out) {
    const float denom = glm::dot(planeNormal, ray.direction);
    if (std::fabs(denom) < 1e-8f) {
        return false;
    }
    const float t = glm::dot(planePoint - ray.origin, planeNormal) / denom;
    if (t < 0.0f) {
        return false;
    }
    if (out != nullptr) {
        out->hit = true;
        out->t = t;
        out->point = ray.at(t);
    }
    return true;
}

float distanceRayToLine(const Ray& ray, const glm::vec3& lineOrigin, const glm::vec3& lineDir) {
    const glm::vec3 u = ray.direction;
    const glm::vec3 v = glm::normalize(lineDir);
    const glm::vec3 w = ray.origin - lineOrigin;
    const float a = glm::dot(u, u);
    const float b = glm::dot(u, v);
    const float c = glm::dot(v, v);
    const float d = glm::dot(u, w);
    const float e = glm::dot(v, w);
    const float denom = a * c - b * b;
    if (std::fabs(denom) < 1e-8f) {
        // Parallel: distance from the ray origin to the line.
        return glm::length(w - v * e);
    }
    float sc = (b * e - c * d) / denom;
    const float tc = (a * e - b * d) / denom;
    if (sc < 0.0f) {
        sc = 0.0f;  // closest point is behind the ray origin
    }
    const glm::vec3 pRay = ray.origin + u * sc;
    // Gizmo axes are infinite in both directions, so negative tc is valid.
    const glm::vec3 pLine = lineOrigin + v * tc;
    return glm::length(pRay - pLine);
}

bool closestPointOnLine(const Ray& ray, const glm::vec3& lineOrigin, const glm::vec3& lineDir, float* outT) {
    const glm::vec3 u = ray.direction;
    const glm::vec3 v = glm::normalize(lineDir);
    const glm::vec3 w = lineOrigin - ray.origin;
    const float a = glm::dot(u, u);
    const float b = glm::dot(u, v);
    const float c = glm::dot(v, v);
    const float d = glm::dot(u, w);
    const float e = glm::dot(v, w);
    const float denom = a * c - b * b;
    if (std::fabs(denom) < 1e-8f) {
        return false;
    }
    const float t = (b * d - a * e) / denom;
    if (outT != nullptr) {
        *outT = t;
    }
    return true;
}

}  // namespace burhan
