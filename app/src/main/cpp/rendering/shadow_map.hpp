// Directional shadow map (single cascade).
// The light frustum is fitted to the visible scene bounds every frame, which keeps
// texel density usable on mobile GPUs with 1024x1024 or 2048x2048 maps.
#pragma once

#include <string>

#include "math/math.hpp"
#include "rhi/cmd_list.hpp"
#include "rhi/rhi.hpp"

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
    // Spot data. `spotAngleDegrees >= 179` means a point light: no cone, same attenuation.
    glm::vec3 direction{0.0f, -1.0f, 0.0f};
    float spotAngleDegrees = 180.0f;
    float spotInnerAngleDegrees = 0.0f;  // 0 = derive from outer for a soft edge
};

class ShadowMap {
public:
    bool create(rhi::Device& device, int size, std::string* error);
    void destroy();

    // Binds the framebuffer and sets the viewport to the shadow resolution.
    void beginPass(rhi::CmdList& commands) const;
    void endPass(rhi::CmdList& commands) const;

    bool valid() const { return static_cast<bool>(framebuffer_); }
    rhi::TextureHandle depth() const { return depth_; }
    // Sampling goes through the command list, so the pass never binds textures itself.
    void bind(rhi::CmdList& commands, int unit) const { commands.bindTexture(unit, depth_); }
    int size() const { return size_; }

    // Orthographic light-space matrix covering `bounds` for the given direction.
    // `snapResolution` > 0 snaps the projection to that shadow-map texel grid, which removes
    // sub-texel shimmer as the camera moves; 0 keeps the previous unsnapped behavior.
    static glm::mat4 lightMatrix(const AABB& bounds, const glm::vec3& lightDirection,
                                 int snapResolution = 0);

private:
    rhi::Device* device_ = nullptr;
    rhi::TextureHandle depth_{};
    rhi::FramebufferHandle framebuffer_{};
    int size_ = 0;
};

}  // namespace burhan
