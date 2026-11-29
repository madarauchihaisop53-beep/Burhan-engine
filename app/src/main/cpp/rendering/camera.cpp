#include "rendering/camera.hpp"

#include <algorithm>

namespace burhan {

Camera::Camera() = default;

void Camera::setViewport(int width, int height) {
    width_ = std::max(1, width);
    height_ = std::max(1, height);
}

float Camera::aspect() const { return static_cast<float>(width_) / static_cast<float>(height_); }

void Camera::setPerspective(float fovYDegrees, float nearZ, float farZ) {
    fovY_ = clampf(fovYDegrees, 10.0f, 140.0f);
    nearZ_ = std::max(0.001f, nearZ);
    farZ_ = std::max(nearZ_ + 1.0f, farZ);
}

void Camera::setOrbit(const glm::vec3& target, float distance, float yawDegrees, float pitchDegrees) {
    target_ = target;
    distance_ = std::max(0.5f, distance);
    yaw_ = yawDegrees;
    pitch_ = clampf(pitchDegrees, -89.0f, 89.0f);
}

void Camera::orbit(float deltaYawDegrees, float deltaPitchDegrees) {
    yaw_ += deltaYawDegrees;
    pitch_ = clampf(pitch_ + deltaPitchDegrees, -89.0f, 89.0f);
}

void Camera::setPoseOverride(const glm::vec3& position, const glm::quat& rotation, float fovYDegrees, float nearZ,
                             float farZ) {
    poseOverride_ = true;
    overridePosition_ = position;
    overrideRotation_ = rotation;
    overrideFovY_ = clampf(fovYDegrees, 10.0f, 140.0f);
    overrideNearZ_ = std::max(0.001f, nearZ);
    overrideFarZ_ = std::max(overrideNearZ_ + 0.1f, farZ);
}

void Camera::clearPoseOverride() { poseOverride_ = false; }

glm::vec3 Camera::position() const {
    if (poseOverride_) {
        return overridePosition_;
    }
    const float yawRad = yaw_ * kDegToRad;
    const float pitchRad = pitch_ * kDegToRad;
    const glm::vec3 offset(std::cos(pitchRad) * std::sin(yawRad),
                           std::sin(pitchRad),
                           std::cos(pitchRad) * std::cos(yawRad));
    return target_ + offset * distance_;
}

glm::vec3 Camera::forward() const { return glm::normalize(target_ - position()); }

glm::vec3 Camera::right() const { return glm::normalize(glm::cross(forward(), glm::vec3(0.0f, 1.0f, 0.0f))); }

glm::vec3 Camera::up() const { return glm::normalize(glm::cross(right(), forward())); }

void Camera::pan(float deltaX, float deltaY) {
    const float worldPerPixel = 2.0f * distance_ * std::tan(fovY_ * 0.5f * kDegToRad) /
                                static_cast<float>(std::max(1, height_));
    target_ -= right() * (deltaX * worldPerPixel);
    target_ += up() * (deltaY * worldPerPixel);
}

void Camera::dolly(float amount) {
    // Exponential zoom keeps touch sensitivity consistent at every distance.
    distance_ = clampf(distance_ * std::exp(-amount * 0.12f), 0.35f, 4000.0f);
}

void Camera::focusOn(const glm::vec3& point, float radius) {
    target_ = point;
    distance_ = clampf(radius * 3.2f, 1.0f, 4000.0f);
}

glm::mat4 Camera::viewMatrix() const {
    if (poseOverride_) {
        const glm::vec3 forward = overrideRotation_ * glm::vec3(0.0f, 0.0f, -1.0f);
        const glm::vec3 up = overrideRotation_ * glm::vec3(0.0f, 1.0f, 0.0f);
        return glm::lookAt(overridePosition_, overridePosition_ + forward, up);
    }
    return glm::lookAt(position(), target_, glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 Camera::projectionMatrix() const {
    if (poseOverride_) {
        return glm::perspective(overrideFovY_ * kDegToRad, aspect(), overrideNearZ_, overrideFarZ_);
    }
    return glm::perspective(fovY_ * kDegToRad, aspect(), nearZ_, farZ_);
}

glm::mat4 Camera::viewProjectionMatrix() const { return projectionMatrix() * viewMatrix(); }

Frustum Camera::frustum() const {
    Frustum f;
    f.fromViewProjection(viewProjectionMatrix());
    return f;
}

Ray Camera::screenRay(float pixelX, float pixelY) const {
    const glm::vec2 ndc((pixelX / static_cast<float>(width_)) * 2.0f - 1.0f,
                        1.0f - (pixelY / static_cast<float>(height_)) * 2.0f);
    return makeRayFromViewport(viewMatrix(), projectionMatrix(), ndc);
}

Json Camera::toJson() const {
    Json j;
    j["target"] = {target_.x, target_.y, target_.z};
    j["distance"] = distance_;
    j["yaw"] = yaw_;
    j["pitch"] = pitch_;
    j["fovY"] = fovY_;
    j["near"] = nearZ_;
    j["far"] = farZ_;
    return j;
}

void Camera::fromJson(const Json& j) {
    const auto target = j.find("target");
    if (target != j.end() && target->is_array() && target->size() >= 3) {
        target_ = glm::vec3((*target)[0].get<float>(), (*target)[1].get<float>(), (*target)[2].get<float>());
    }
    distance_ = clampf(jsonValue<float>(j, "distance", distance_), 0.35f, 4000.0f);
    yaw_ = jsonValue<float>(j, "yaw", yaw_);
    pitch_ = clampf(jsonValue<float>(j, "pitch", pitch_), -89.0f, 89.0f);
    setPerspective(jsonValue<float>(j, "fovY", fovY_), jsonValue<float>(j, "near", nearZ_),
                   jsonValue<float>(j, "far", farZ_));
}

}  // namespace burhan
