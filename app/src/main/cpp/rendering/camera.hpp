// Perspective camera with orbit / pan / dolly controls used by the editor viewport.
#pragma once

#include <string>

#include "core/json.hpp"
#include "math/frustum.hpp"
#include "math/math.hpp"
#include "math/ray.hpp"

namespace burhan {

class Camera {
public:
    Camera();

    void setViewport(int width, int height);
    int viewportWidth() const { return width_; }
    int viewportHeight() const { return height_; }
    float aspect() const;

    void setPerspective(float fovYDegrees, float nearZ, float farZ);
    float fovYDegrees() const { return fovY_; }
    float nearZ() const { return nearZ_; }
    float farZ() const { return farZ_; }

    void setOrbit(const glm::vec3& target, float distance, float yawDegrees, float pitchDegrees);
    void orbit(float deltaYawDegrees, float deltaPitchDegrees);
    void pan(float deltaX, float deltaY);
    void dolly(float amount);  // positive = closer
    void focusOn(const glm::vec3& point, float radius);

    const glm::vec3& orbitTarget() const { return target_; }
    float distance() const { return distance_; }
    float yawDegrees() const { return yaw_; }
    float pitchDegrees() const { return pitch_; }

    glm::vec3 position() const;
    glm::vec3 forward() const;
    glm::vec3 right() const;
    glm::vec3 up() const;

    glm::mat4 viewMatrix() const;
    glm::mat4 projectionMatrix() const;
    glm::mat4 viewProjectionMatrix() const;
    Frustum frustum() const;

    // Maps pixel coordinates (origin top-left, Android convention) to a world ray.
    Ray screenRay(float pixelX, float pixelY) const;

    // Play mode renders from a scene camera: when an override pose is set the
    // matrices come from that transform instead of the orbit controls.
    void setPoseOverride(const glm::vec3& position, const glm::quat& rotation, float fovYDegrees, float nearZ,
                         float farZ);
    void clearPoseOverride();
    bool hasPoseOverride() const { return poseOverride_; }

    Json toJson() const;
    void fromJson(const Json& json);

private:
    int width_ = 1280;
    int height_ = 720;
    float fovY_ = 55.0f;
    float nearZ_ = 0.05f;
    float farZ_ = 500.0f;
    glm::vec3 target_{0.0f, 1.0f, 0.0f};
    float distance_ = 12.0f;
    float yaw_ = 45.0f;
    float pitch_ = 25.0f;

    bool poseOverride_ = false;
    glm::vec3 overridePosition_{0.0f};
    glm::quat overrideRotation_{1.0f, 0.0f, 0.0f, 0.0f};
    float overrideFovY_ = 60.0f;
    float overrideNearZ_ = 0.05f;
    float overrideFarZ_ = 500.0f;
};

}  // namespace burhan
