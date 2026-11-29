// Directional shadow map (single cascade).
// The light frustum is fitted to the visible scene bounds every frame, which keeps
// texel density usable on mobile GPUs with 1024x1024 or 2048x2048 maps.
#pragma once

#include <string>

#include "math/math.hpp"
#include "rendering/gl_api.hpp"

namespace burhan {

struct DirectionalLight {
    glm::vec3 direction{-0.45f, -0.8f, -0.35f};  // pointing from light towards the scene
    glm::vec3 color{1.0f, 0.97f, 0.92f};
    float intensity = 3.2f;
    bool castShadow = true;
};

struct PointLight {
    glm::vec3 position{0.0f};
    glm::vec3 color{1.0f};
    float range = 10.0f;
    float intensity = 4.0f;
};

class ShadowMap {
public:
    bool create(const GlApi& gl, int size, std::string* error);
    void destroy(const GlApi& gl);

    // Binds the framebuffer and sets the viewport to the shadow resolution.
    void beginPass(const GlApi& gl) const;
    void endPass(const GlApi& gl) const;

    bool valid() const { return framebuffer_ != 0; }
    gl::Handle depthTexture() const { return depthTexture_; }
    int size() const { return size_; }

    // Orthographic light-space matrix covering `bounds` for the given direction.
    static glm::mat4 lightMatrix(const AABB& bounds, const glm::vec3& lightDirection);

private:
    gl::Handle framebuffer_ = 0;
    gl::Handle depthTexture_ = 0;
    int size_ = 0;
};

}  // namespace burhan
