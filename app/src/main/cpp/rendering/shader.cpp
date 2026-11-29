#include "rendering/shader.hpp"

#include <vector>

#include "core/log.hpp"

namespace burhan {
namespace {

std::string stageLog(const GlApi& gl, gl::Handle shader) {
    gl::Int length = 0;
    gl.GetShaderiv(shader, gl::kInfoLogLength, &length);
    if (length <= 0) {
        return {};
    }
    std::vector<char> buffer(static_cast<size_t>(length) + 1, '\0');
    gl::Sizei written = 0;
    gl.GetShaderInfoLog(shader, length, &written, buffer.data());
    return std::string(buffer.data(), static_cast<size_t>(written > 0 ? written : 0));
}

std::string programLog(const GlApi& gl, gl::Handle program) {
    gl::Int length = 0;
    gl.GetProgramiv(program, gl::kInfoLogLength, &length);
    if (length <= 0) {
        return {};
    }
    std::vector<char> buffer(static_cast<size_t>(length) + 1, '\0');
    gl::Sizei written = 0;
    gl.GetProgramInfoLog(program, length, &written, buffer.data());
    return std::string(buffer.data(), static_cast<size_t>(written > 0 ? written : 0));
}

}  // namespace

gl::Handle compileShaderStage(const GlApi& gl, gl::Enum type, const std::string& source, std::string* error) {
    const gl::Handle shader = gl.CreateShader(type);
    if (shader == 0) {
        if (error != nullptr) {
            *error = "glCreateShader failed";
        }
        return 0;
    }
    const char* sourcePtr = source.c_str();
    const gl::Int sourceLength = static_cast<gl::Int>(source.size());
    gl.ShaderSource(shader, 1, &sourcePtr, &sourceLength);
    gl.CompileShader(shader);

    gl::Int compiled = 0;
    gl.GetShaderiv(shader, gl::kCompileStatus, &compiled);
    if (compiled == 0) {
        if (error != nullptr) {
            *error = stageLog(gl, shader);
        }
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

bool Shader::build(const GlApi& gl, const std::string& vertexSource, const std::string& fragmentSource,
                   std::string* error) {
    destroy(gl);
    std::string stageError;
    const gl::Handle vs = compileShaderStage(gl, gl::kVertexShader, vertexSource, &stageError);
    if (vs == 0) {
        if (error != nullptr) {
            *error = "vertex shader: " + stageError;
        }
        return false;
    }
    const gl::Handle fs = compileShaderStage(gl, gl::kFragmentShader, fragmentSource, &stageError);
    if (fs == 0) {
        if (error != nullptr) {
            *error = "fragment shader: " + stageError;
        }
        gl.DeleteShader(vs);
        return false;
    }

    const gl::Handle program = gl.CreateProgram();
    gl.AttachShader(program, vs);
    gl.AttachShader(program, fs);
    gl.LinkProgram(program);
    gl.DeleteShader(vs);
    gl.DeleteShader(fs);

    gl::Int linked = 0;
    gl.GetProgramiv(program, gl::kLinkStatus, &linked);
    if (linked == 0) {
        if (error != nullptr) {
            *error = "link: " + programLog(gl, program);
        }
        gl.DeleteProgram(program);
        return false;
    }
    program_ = program;
    uniformCache_.clear();
    return true;
}

void Shader::destroy(const GlApi& gl) {
    if (program_ != 0) {
        gl.DeleteProgram(program_);
        program_ = 0;
    }
    uniformCache_.clear();
}

void Shader::bind(const GlApi& gl) const { gl.UseProgram(program_); }

gl::Int Shader::uniform(const GlApi& gl, const char* name) const {
    const auto it = uniformCache_.find(name);
    if (it != uniformCache_.end()) {
        return it->second;
    }
    const gl::Int location = gl.GetUniformLocation(program_, name);
    uniformCache_.emplace(name, location);
    return location;
}

void Shader::setInt(const GlApi& gl, const char* name, gl::Int value) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0) {
        gl.Uniform1i(loc, value);
    }
}

void Shader::setFloat(const GlApi& gl, const char* name, float value) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0) {
        gl.Uniform1f(loc, value);
    }
}

void Shader::setVec2(const GlApi& gl, const char* name, const glm::vec2& value) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0) {
        gl.Uniform2f(loc, value.x, value.y);
    }
}

void Shader::setVec3(const GlApi& gl, const char* name, const glm::vec3& value) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0) {
        gl.Uniform3fv(loc, 1, glm::value_ptr(value));
    }
}

void Shader::setVec4(const GlApi& gl, const char* name, const glm::vec4& value) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0) {
        gl.Uniform4f(loc, value.x, value.y, value.z, value.w);
    }
}

void Shader::setMat3(const GlApi& gl, const char* name, const glm::mat3& value) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0) {
        gl.UniformMatrix3fv(loc, 1, 0, glm::value_ptr(value));
    }
}

void Shader::setMat4(const GlApi& gl, const char* name, const glm::mat4& value) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0) {
        gl.UniformMatrix4fv(loc, 1, 0, glm::value_ptr(value));
    }
}

void Shader::setVec4Array(const GlApi& gl, const char* name, const glm::vec4* values, int count) const {
    const gl::Int loc = uniform(gl, name);
    if (loc >= 0 && count > 0) {
        gl.Uniform4fv(loc, count, glm::value_ptr(values[0]));
    }
}

}  // namespace burhan
