#include "rendering/shader.hpp"

namespace burhan {
namespace {

rhi::UniformValue floatValue(rhi::UniformType type, const float* floats, int count = 1) {
    rhi::UniformValue value;
    value.type = type;
    value.count = count;
    value.floats = floats;
    return value;
}

}  // namespace

bool Shader::build(rhi::Device& device, const std::string& vertexSource,
                   const std::string& fragmentSource, std::string* error, const char* debugName) {
    destroy();
    device_ = &device;
    rhi::ShaderProgramDesc desc;
    desc.vertexSource = vertexSource.c_str();
    desc.fragmentSource = fragmentSource.c_str();
    desc.debugName = debugName;
    handle_ = device.createShaderProgram(desc, error);
    if (!handle_) {
        device_ = nullptr;
        return false;
    }
    return true;
}

void Shader::destroy() {
    if (device_ != nullptr && handle_) {
        device_->destroyShaderProgram(handle_);
    }
    device_ = nullptr;
    handle_ = {};
}

void Shader::bind(rhi::Device& device) const { device.bindShaderProgram(handle_); }

bool Shader::bindUniformBlock(rhi::Device& device, const char* blockName, uint32_t binding) const {
    if (!handle_) {
        return false;
    }
    return device.bindUniformBlock(handle_, blockName, binding);
}

void Shader::setInt(rhi::Device& device, const char* name, int value) const {
    rhi::UniformValue uniform;
    uniform.type = rhi::UniformType::Int;
    uniform.ints = &value;
    device.setUniform(handle_, name, uniform);
}

void Shader::setFloat(rhi::Device& device, const char* name, float value) const {
    device.setUniform(handle_, name, floatValue(rhi::UniformType::Float, &value));
}

void Shader::setVec2(rhi::Device& device, const char* name, const glm::vec2& value) const {
    device.setUniform(handle_, name, floatValue(rhi::UniformType::Vec2, &value.x));
}

void Shader::setVec3(rhi::Device& device, const char* name, const glm::vec3& value) const {
    device.setUniform(handle_, name, floatValue(rhi::UniformType::Vec3, &value.x));
}

void Shader::setVec4(rhi::Device& device, const char* name, const glm::vec4& value) const {
    device.setUniform(handle_, name, floatValue(rhi::UniformType::Vec4, &value.x));
}

void Shader::setMat3(rhi::Device& device, const char* name, const glm::mat3& value) const {
    device.setUniform(handle_, name, floatValue(rhi::UniformType::Mat3, &value[0][0]));
}

void Shader::setMat4(rhi::Device& device, const char* name, const glm::mat4& value) const {
    device.setUniform(handle_, name, floatValue(rhi::UniformType::Mat4, &value[0][0]));
}

void Shader::setVec4Array(rhi::Device& device, const char* name, const glm::vec4* values, int count) const {
    device.setUniform(handle_, name, floatValue(rhi::UniformType::Vec4Array, &values[0].x, count));
}

}  // namespace burhan
