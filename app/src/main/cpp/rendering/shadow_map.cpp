#include "rendering/shadow_map.hpp"

#include "core/log.hpp"

namespace burhan {

bool ShadowMap::create(rhi::Device& device, int size, std::string* error) {
    destroy();
    size = size < 256 ? 256 : (size > 4096 ? 4096 : size);
    size_ = size;
    device_ = &device;

    rhi::TextureDesc depthDesc;
    depthDesc.extent = rhi::Extent{size, size};
    depthDesc.format = rhi::Format::Depth24;
    depthDesc.linear = true;
    depthDesc.repeat = false;
    depthDesc.repeatV = false;
    // Compare mode turns the depth texture into a real shadow sampler in GLSL ES 3.0.
    depthDesc.compareRefToTexture = true;
    depth_ = device.createTexture(depthDesc, error);
    if (!depth_) {
        destroy();
        return false;
    }

    rhi::FramebufferDesc framebufferDesc;
    framebufferDesc.depth = depth_;
    framebufferDesc.extent = rhi::Extent{size, size};
    framebuffer_ = device.createFramebuffer(framebufferDesc, error);
    if (!framebuffer_) {
        destroy();
        return false;
    }
    return true;
}

void ShadowMap::destroy() {
    if (device_ == nullptr) {
        return;
    }
    if (framebuffer_) {
        device_->destroyFramebuffer(framebuffer_);
        framebuffer_ = {};
    }
    if (depth_) {
        device_->destroyTexture(depth_);
        depth_ = {};
    }
    device_ = nullptr;
    size_ = 0;
}

void ShadowMap::beginPass(rhi::CmdList& commands) const {
    commands.bindFramebuffer(framebuffer_);
    commands.setViewport(0, 0, size_, size_);
}

void ShadowMap::endPass(rhi::CmdList& commands) const { commands.bindFramebuffer(rhi::FramebufferHandle{}); }

glm::mat4 ShadowMap::lightMatrix(const AABB& bounds, const glm::vec3& lightDirection) {
    AABB box = bounds;
    if (!box.valid) {
        box.min = glm::vec3(-10.0f);
        box.max = glm::vec3(10.0f);
        box.valid = true;
    }
    const glm::vec3 center = box.center();
    const float radius = std::max(box.radius(), 1.0f);
    const glm::vec3 dir = glm::length(lightDirection) > 1e-5f ? glm::normalize(lightDirection)
                                                              : glm::vec3(0.0f, -1.0f, 0.0f);
    const glm::vec3 eye = center - dir * (radius * 2.0f);
    const glm::vec3 up = std::fabs(glm::dot(dir, glm::vec3(0.0f, 1.0f, 0.0f))) > 0.99f
                             ? glm::vec3(0.0f, 0.0f, 1.0f)
                             : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::mat4 view = glm::lookAt(eye, center, up);
    // Snap the texel grid slightly to reduce shimmer when the camera moves.
    const glm::mat4 proj = glm::ortho(-radius, radius, -radius, radius, 0.05f, radius * 4.5f);
    return proj * view;
}

}  // namespace burhan
