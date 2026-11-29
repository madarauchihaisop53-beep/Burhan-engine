// Gizmo mathematics: axis picking and constrained dragging.
//
// These are pure functions over a Ray, so they are unit-testable without a GL
// context. The editor session calls them when the user touches the viewport.
#pragma once

#include "math/math.hpp"
#include "math/ray.hpp"

namespace burhan {

enum class GizmoMode : int { Select = 0, Translate = 1, Rotate = 2, Scale = 3 };

constexpr int kGizmoAxisNone = -1;
constexpr int kGizmoAxisX = 0;
constexpr int kGizmoAxisY = 1;
constexpr int kGizmoAxisZ = 2;
constexpr int kGizmoAxisCenter = 3;

struct GizmoPick {
    int axis = kGizmoAxisNone;
    bool valid() const { return axis != kGizmoAxisNone; }
};

// `handleScale` is the world-space length of the gizmo (usually derived from camera
// distance so it keeps a constant screen size).
GizmoPick pickGizmoAxis(const Ray& ray, const glm::vec3& origin, GizmoMode mode, float handleScale,
                        const glm::mat4& view);

// Translation along one axis. `grabOffset` is the distance along the axis between the
// object origin and the initial hit point, so the handle does not jump on touch down.
bool dragTranslateAxis(const Ray& ray, const glm::vec3& origin, int axis, float grabOffset,
                       glm::vec3* outPosition);
// Free translation on the camera-facing plane through the object origin.
bool dragTranslatePlane(const Ray& ray, const glm::vec3& origin, const glm::vec3& planeNormal,
                        const glm::vec3& grabPoint, glm::vec3* outPosition);
// Rotation around `axis`: returns the delta angle in degrees between the grab angle and
// the current ray hit on the plane perpendicular to the axis.
bool dragRotateAxis(const Ray& ray, const glm::vec3& origin, int axis, float grabAngleRadians,
                    float* outDeltaDegrees);
// Uniform or per-axis scaling driven by the distance ratio along the handle.
bool dragScaleAxis(const Ray& ray, const glm::vec3& origin, int axis, float grabDistance,
                   const glm::vec3& startScale, glm::vec3* outScale);

glm::vec3 axisDirection(int axis);
// Angle of the ray/plane hit around the gizmo axis (radians, 0..2pi).
bool gizmoAngleOnPlane(const Ray& ray, const glm::vec3& origin, int axis, float* outAngle);
float gizmoHandleScaleForCamera(const glm::vec3& origin, const glm::vec3& cameraPosition, float fovYDegrees);

}  // namespace burhan
