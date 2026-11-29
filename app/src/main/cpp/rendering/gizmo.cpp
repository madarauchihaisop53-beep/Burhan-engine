#include "rendering/gizmo.hpp"

#include <algorithm>

namespace burhan {
namespace {
constexpr float kPickTolerance = 0.09f;  // fraction of handle scale
}

glm::vec3 axisDirection(int axis) {
    switch (axis) {
        case kGizmoAxisX: return {1.0f, 0.0f, 0.0f};
        case kGizmoAxisY: return {0.0f, 1.0f, 0.0f};
        case kGizmoAxisZ: return {0.0f, 0.0f, 1.0f};
        default: return {0.0f, 1.0f, 0.0f};
    }
}

float gizmoHandleScaleForCamera(const glm::vec3& origin, const glm::vec3& cameraPosition, float fovYDegrees) {
    const float dist = glm::length(cameraPosition - origin);
    const float scale = dist * std::tan(clampf(fovYDegrees, 10.0f, 120.0f) * 0.5f * kDegToRad) * 0.32f;
    return clampf(scale, 0.05f, 1000.0f);
}

GizmoPick pickGizmoAxis(const Ray& ray, const glm::vec3& origin, GizmoMode mode, float handleScale,
                        const glm::mat4& view) {
    GizmoPick pick;
    if (mode == GizmoMode::Select) {
        return pick;
    }
    const float tolerance = handleScale * kPickTolerance;

    if (mode == GizmoMode::Rotate) {
        float bestAngleDelta = 1e9f;
        for (int axis = 0; axis < 3; ++axis) {
            float angle = 0.0f;
            if (!gizmoAngleOnPlane(ray, origin, axis, &angle)) {
                continue;
            }
            // Distance from the ring radius in the plane of the ring.
            const glm::vec3 dir(std::cos(angle), 0.0f, std::sin(angle));
            RayHit hit;
            if (!intersectRayPlane(ray, origin, axisDirection(axis), &hit)) {
                continue;
            }
            const glm::vec3 local = hit.point - origin;
            const glm::vec3 tangent = glm::cross(axisDirection(axis), dir);
            const float radial = glm::dot(local, dir);
            const float tangential = glm::dot(local, glm::normalize(tangent + 1e-6f));
            const float radialError = std::fabs(radial - handleScale);
            const float screenError = std::sqrt(radialError * radialError + tangential * tangential);
            if (screenError < tolerance * 2.0f && screenError < bestAngleDelta) {
                bestAngleDelta = screenError;
                pick.axis = axis;
            }
        }
        return pick;
    }

    float best = 1e9f;
    for (int axis = 0; axis < 3; ++axis) {
        const glm::vec3 axisDir = axisDirection(axis);
        const float distance = distanceRayToLine(ray, origin, axisDir);
        // Points behind the camera or far past the handle should not grab attention.
        float t = 0.0f;
        if (!closestPointOnLine(ray, origin, axisDir, &t)) {
            continue;
        }
        if (t < -handleScale * 0.25f || t > handleScale * 1.15f) {
            continue;
        }
        if (distance < tolerance && distance < best) {
            best = distance;
            pick.axis = axis;
        }
    }
    (void)view;
    return pick;
}

bool dragTranslateAxis(const Ray& ray, const glm::vec3& origin, int axis, float grabOffset,
                       glm::vec3* outPosition) {
    const glm::vec3 axisDir = axisDirection(axis);
    float t = 0.0f;
    if (!closestPointOnLine(ray, origin, axisDir, &t)) {
        return false;
    }
    if (outPosition != nullptr) {
        *outPosition = origin + axisDir * (t - grabOffset);
    }
    return true;
}

bool dragTranslatePlane(const Ray& ray, const glm::vec3& origin, const glm::vec3& planeNormal,
                        const glm::vec3& grabPoint, glm::vec3* outPosition) {
    RayHit hit;
    if (!intersectRayPlane(ray, origin, glm::normalize(planeNormal), &hit)) {
        return false;
    }
    if (outPosition != nullptr) {
        *outPosition = origin + (hit.point - grabPoint);
    }
    return true;
}

bool gizmoAngleOnPlane(const Ray& ray, const glm::vec3& origin, int axis, float* outAngle) {
    const glm::vec3 axisDir = axisDirection(axis);
    RayHit hit;
    if (!intersectRayPlane(ray, origin, axisDir, &hit)) {
        return false;
    }
    glm::vec3 local = hit.point - origin;
    local -= axisDir * glm::dot(local, axisDir);
    if (glm::length(local) < 1e-5f) {
        return false;
    }
    // Build a stable basis per axis so the angle is measured consistently.
    glm::vec3 u;
    glm::vec3 v;
    switch (axis) {
        case kGizmoAxisX: u = {0.0f, 0.0f, 1.0f}; v = {0.0f, 1.0f, 0.0f}; break;
        case kGizmoAxisY: u = {1.0f, 0.0f, 0.0f}; v = {0.0f, 0.0f, 1.0f}; break;
        default: u = {1.0f, 0.0f, 0.0f}; v = {0.0f, 1.0f, 0.0f}; break;
    }
    if (outAngle != nullptr) {
        *outAngle = std::atan2(glm::dot(local, v), glm::dot(local, u));
    }
    return true;
}

bool dragRotateAxis(const Ray& ray, const glm::vec3& origin, int axis, float grabAngleRadians,
                    float* outDeltaDegrees) {
    float angle = 0.0f;
    if (!gizmoAngleOnPlane(ray, origin, axis, &angle)) {
        return false;
    }
    float delta = angle - grabAngleRadians;
    while (delta > kPi) {
        delta -= kTwoPi;
    }
    while (delta < -kPi) {
        delta += kTwoPi;
    }
    if (outDeltaDegrees != nullptr) {
        *outDeltaDegrees = delta * kRadToDeg;
    }
    return true;
}

bool dragScaleAxis(const Ray& ray, const glm::vec3& origin, int axis, float grabDistance,
                   const glm::vec3& startScale, glm::vec3* outScale) {
    if (grabDistance < 1e-5f) {
        return false;
    }
    glm::vec3 result = startScale;
    if (axis == kGizmoAxisCenter) {
        // Uniform scale follows how far the pointer is from the object centre.
        const glm::vec3 toCenter = origin - ray.origin;
        const float along = std::max(0.0f, glm::dot(toCenter, ray.direction));
        const float pointerDistance = glm::length(ray.origin + ray.direction * along - origin);
        const float ratio = pointerDistance / grabDistance;
        result *= clampf(ratio, 0.02f, 50.0f);
    } else {
        const glm::vec3 axisDir = axisDirection(axis);
        float t = 0.0f;
        if (!closestPointOnLine(ray, origin, axisDir, &t)) {
            return false;
        }
        const float ratio = t / grabDistance;
        const float clamped = clampf(ratio, 0.02f, 50.0f);
        result[axis] = startScale[axis] * clamped;
    }
    if (outScale != nullptr) {
        *outScale = result;
    }
    return true;
}

}  // namespace burhan
