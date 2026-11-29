// GLSL program wrapper: compiles, links and caches uniform locations.
// Compile/link failures are reported as real error strings (with the driver info log)
// so the editor Console shows what the GPU actually rejected.
#pragma once

#include <string>
#include <unordered_map>

#include "math/math.hpp"
#include "rendering/gl_api.hpp"

namespace burhan {

class Shader {
public:
    Shader() = default;
    ~Shader() = default;
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    bool build(const GlApi& gl, const std::string& vertexSource, const std::string& fragmentSource,
               std::string* error);
    void destroy(const GlApi& gl);

    bool valid() const { return program_ != 0; }
    gl::Handle handle() const { return program_; }

    void bind(const GlApi& gl) const;
    gl::Int uniform(const GlApi& gl, const char* name) const;

    void setInt(const GlApi& gl, const char* name, gl::Int value) const;
    void setFloat(const GlApi& gl, const char* name, float value) const;
    void setVec2(const GlApi& gl, const char* name, const glm::vec2& value) const;
    void setVec3(const GlApi& gl, const char* name, const glm::vec3& value) const;
    void setVec4(const GlApi& gl, const char* name, const glm::vec4& value) const;
    void setMat3(const GlApi& gl, const char* name, const glm::mat3& value) const;
    void setMat4(const GlApi& gl, const char* name, const glm::mat4& value) const;
    void setVec4Array(const GlApi& gl, const char* name, const glm::vec4* values, int count) const;

private:
    gl::Handle program_ = 0;
    mutable std::unordered_map<std::string, gl::Int> uniformCache_;
};

// Compiles one stage. Exposed for tests and for the shader-hot-reload path.
gl::Handle compileShaderStage(const GlApi& gl, gl::Enum type, const std::string& source, std::string* error);

}  // namespace burhan
