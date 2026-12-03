#pragma once

// A shader program, owned by the RHI device rather than by this class.
//
// Before P0.2d this class compiled, linked and deleted GL objects itself, which made every pass depend on
// a GL context and kept the renderer out of the null backend. It is now a thin, copy-free handle plus the
// typed uniform helpers the renderer calls; ownership, caching and error reporting live in rhi::Device.

#include <string>

#include <glm/glm.hpp>

#include "rhi/rhi.hpp"

namespace burhan {

class Shader {
public:
    Shader() = default;
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    bool build(rhi::Device& device, const std::string& vertexSource, const std::string& fragmentSource,
               std::string* error, const char* debugName = "");
    void destroy();

    bool valid() const { return static_cast<bool>(handle_); }
    rhi::ShaderHandle handle() const { return handle_; }

    void bind(rhi::Device& device) const;
    // Binds a named std140 block in this program to a binding point. False if it is absent.
    bool bindUniformBlock(rhi::Device& device, const char* blockName, uint32_t binding) const;

    void setInt(rhi::Device& device, const char* name, int value) const;
    void setFloat(rhi::Device& device, const char* name, float value) const;
    void setVec2(rhi::Device& device, const char* name, const glm::vec2& value) const;
    void setVec3(rhi::Device& device, const char* name, const glm::vec3& value) const;
    void setVec4(rhi::Device& device, const char* name, const glm::vec4& value) const;
    void setMat3(rhi::Device& device, const char* name, const glm::mat3& value) const;
    void setMat4(rhi::Device& device, const char* name, const glm::mat4& value) const;
    void setVec4Array(rhi::Device& device, const char* name, const glm::vec4* values, int count) const;

private:
    rhi::Device* device_ = nullptr;
    rhi::ShaderHandle handle_{};
};

}  // namespace burhan
