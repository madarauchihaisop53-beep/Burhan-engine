#include "rendering/shadow_map.hpp"

#include "core/log.hpp"

namespace burhan {

bool ShadowMap::create(const GlApi& gl, int size, std::string* error) {
    destroy(gl);
    size = size < 256 ? 256 : (size > 4096 ? 4096 : size);
    size_ = size;

    gl.GenTextures(1, &depthTexture_);
    gl.BindTexture(gl::kTexture2D, depthTexture_);
    gl.TexImage2D(gl::kTexture2D, 0, static_cast<gl::Int>(gl::kDepthComponent24), size, size, 0,
                  gl::kDepthComponent, gl::kUnsignedInt, nullptr);
    gl.TexParameteri(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::Int>(gl::kLinear));
    gl.TexParameteri(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::Int>(gl::kLinear));
    // Compare mode turns the depth texture into a real shadow sampler in GLSL ES 3.0.
    gl.TexParameteri(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::Int>(gl::kCompareRefToTexture));
    gl.TexParameteri(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::Int>(gl::kLequal));
    gl.TexParameteri(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::Int>(gl::kClampToEdge));
    gl.TexParameteri(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::Int>(gl::kClampToEdge));

    gl.GenFramebuffers(1, &framebuffer_);
    gl.BindFramebuffer(gl::kFramebuffer, framebuffer_);
    gl.FramebufferTexture2D(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, depthTexture_, 0);
    const gl::Enum status = gl.CheckFramebufferStatus(gl::kFramebuffer);
    gl.BindFramebuffer(gl::kFramebuffer, 0);
    gl.BindTexture(gl::kTexture2D, 0);

    if (status != gl::kFramebufferComplete) {
        if (error != nullptr) {
            *error = "shadow framebuffer incomplete (status " + std::to_string(status) + ")";
        }
        destroy(gl);
        return false;
    }
    return true;
}

void ShadowMap::destroy(const GlApi& gl) {
    if (framebuffer_ != 0) {
        gl.DeleteFramebuffers(1, &framebuffer_);
        framebuffer_ = 0;
    }
    if (depthTexture_ != 0) {
        gl.DeleteTextures(1, &depthTexture_);
        depthTexture_ = 0;
    }
    size_ = 0;
}

void ShadowMap::beginPass(const GlApi& gl) const {
    gl.BindFramebuffer(gl::kFramebuffer, framebuffer_);
    gl.Viewport(0, 0, size_, size_);
}

void ShadowMap::endPass(const GlApi& gl) const { gl.BindFramebuffer(gl::kFramebuffer, 0); }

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
