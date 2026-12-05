// Indirection layer over the OpenGL ES 3.0 entry points.
//
// The renderer never calls gl* symbols directly. Instead the host (Android EGL
// context) resolves them once through eglGetProcAddress into a GlApi table.
// That gives three properties the engine needs:
//   1. no link-time dependency on libGLESv3, so engine logic builds & tests on host;
//   2. a mock table can record the exact GL call sequence in unit tests;
//   3. a future Vulkan backend can hide behind the same Renderer interface.
#pragma once

#include <cstdint>
#include <string>

#include "rendering/gl_types.hpp"

namespace burhan {

// Single list of every entry point the engine resolves. Adding a GL call means adding
// it here and to the GlApi struct: the loader, the completeness check, the diagnostics
// and the test mock all derive from this list.
#define BURHAN_GL_FUNCTION_LIST(X) \
    X(Enable)                      \
    X(Disable)                     \
    X(ClearColor)                  \
    X(Clear)                       \
    X(Viewport)                    \
    X(Scissor)                     \
    X(DepthFunc)                   \
    X(DepthMask)                   \
    X(BlendFunc)                   \
    X(CullFace)                    \
    X(FrontFace)                   \
    X(PolygonOffset)               \
    X(PixelStorei)                 \
    X(GetError)                    \
    X(Finish)                      \
    X(GetString)                   \
    X(GetIntegerv)                 \
    X(GenVertexArrays)             \
    X(BindVertexArray)             \
    X(DeleteVertexArrays)          \
    X(GenBuffers)                  \
    X(BindBuffer)                  \
    X(BufferData)                  \
    X(BufferSubData)               \
    X(DeleteBuffers)               \
    X(EnableVertexAttribArray)     \
    X(VertexAttribPointer)         \
    X(VertexAttribDivisor)         \
    X(DrawArrays)                  \
    X(DrawElements)                \
    X(DrawElementsInstanced)       \
    X(CreateShader)                \
    X(ShaderSource)                \
    X(CompileShader)               \
    X(GetShaderiv)                 \
    X(GetShaderInfoLog)            \
    X(DeleteShader)                \
    X(CreateProgram)               \
    X(AttachShader)                \
    X(LinkProgram)                 \
    X(GetProgramiv)                \
    X(GetProgramInfoLog)           \
    X(DeleteProgram)               \
    X(UseProgram)                  \
    X(GetUniformLocation)          \
    X(Uniform1i)                   \
    X(Uniform1f)                   \
    X(Uniform2f)                   \
    X(Uniform3f)                   \
    X(Uniform4f)                   \
    X(Uniform3fv)                  \
    X(Uniform4fv)                  \
    X(UniformMatrix3fv)            \
    X(UniformMatrix4fv)            \
    X(GetUniformBlockIndex)        \
    X(UniformBlockBinding)         \
    X(BindBufferBase)              \
    X(BindBufferRange)             \
    X(GenTextures)                 \
    X(BindTexture)                 \
    X(DeleteTextures)              \
    X(ActiveTexture)               \
    X(TexImage2D)                  \
    X(TexParameteri)               \
    X(GenerateMipmap)              \
    X(GenFramebuffers)             \
    X(BindFramebuffer)             \
    X(DeleteFramebuffers)          \
    X(FramebufferTexture2D)        \
    X(GenRenderbuffers)            \
    X(BindRenderbuffer)            \
    X(DeleteRenderbuffers)         \
    X(RenderbufferStorage)        \
    X(RenderbufferStorageMultisample) \
    X(FramebufferRenderbuffer)     \
    X(CheckFramebufferStatus)      \
    X(BlitFramebuffer)             \
    X(DrawBuffers)                 \
    X(ReadPixels)

// Optional GL_EXT_disjoint_timer_query entry points (P2-BART-2.1). These are resolved under their
// EXT-suffixed names and are deliberately NOT part of BURHAN_GL_FUNCTION_LIST: a device without the
// extension must still start. Absence only disables GPU timing; see rhi/gl_device.cpp for the probe.
#define BURHAN_GL_TIMER_QUERY_FUNCTION_LIST(X) \
    X(GenQueries)                              \
    X(DeleteQueries)                           \
    X(BeginQuery)                              \
    X(EndQuery)                                \
    X(GetQueryiv)                              \
    X(GetQueryObjectiv)                        \
    X(GetQueryObjectui64v)

struct GlTimerQueryApi {
    void (*GenQueries)(gl::Sizei, gl::Uint*) = nullptr;
    void (*DeleteQueries)(gl::Sizei, const gl::Uint*) = nullptr;
    void (*BeginQuery)(gl::Enum, gl::Uint) = nullptr;
    void (*EndQuery)(gl::Enum) = nullptr;
    void (*GetQueryiv)(gl::Enum, gl::Enum, gl::Int*) = nullptr;
    void (*GetQueryObjectiv)(gl::Uint, gl::Enum, gl::Int*) = nullptr;
    void (*GetQueryObjectui64v)(gl::Uint, gl::Enum, uint64_t*) = nullptr;

    // True only when every optional timer entry point resolved.
    bool complete() const {
#define BURHAN_TIMER_CHECK(name) \
        if (this->name == nullptr) { \
            return false; \
        }
        BURHAN_GL_TIMER_QUERY_FUNCTION_LIST(BURHAN_TIMER_CHECK)
#undef BURHAN_TIMER_CHECK
        return true;
    }
};

struct GlApi {
    // state
    void (*Enable)(gl::Enum) = nullptr;
    void (*Disable)(gl::Enum) = nullptr;
    void (*ClearColor)(gl::Float, gl::Float, gl::Float, gl::Float) = nullptr;
    void (*Clear)(gl::Bitfield) = nullptr;
    void (*Viewport)(gl::Int, gl::Int, gl::Sizei, gl::Sizei) = nullptr;
    void (*Scissor)(gl::Int, gl::Int, gl::Sizei, gl::Sizei) = nullptr;
    void (*DepthFunc)(gl::Enum) = nullptr;
    void (*DepthMask)(gl::Boolean) = nullptr;
    void (*BlendFunc)(gl::Enum, gl::Enum) = nullptr;
    void (*CullFace)(gl::Enum) = nullptr;
    void (*FrontFace)(gl::Enum) = nullptr;
    void (*PolygonOffset)(gl::Float, gl::Float) = nullptr;
    void (*PixelStorei)(gl::Enum, gl::Int) = nullptr;
    gl::Enum (*GetError)() = nullptr;
    void (*Finish)() = nullptr;
    const gl::Ubyte* (*GetString)(gl::Enum) = nullptr;
    void (*GetIntegerv)(gl::Enum, gl::Int*) = nullptr;

    // vertex arrays & buffers
    void (*GenVertexArrays)(gl::Sizei, gl::Uint*) = nullptr;
    void (*BindVertexArray)(gl::Uint) = nullptr;
    void (*DeleteVertexArrays)(gl::Sizei, const gl::Uint*) = nullptr;
    void (*GenBuffers)(gl::Sizei, gl::Uint*) = nullptr;
    void (*BindBuffer)(gl::Enum, gl::Uint) = nullptr;
    void (*BufferData)(gl::Enum, gl::Uintptr, const void*, gl::Enum) = nullptr;
    void (*BufferSubData)(gl::Enum, intptr_t, gl::Uintptr, const void*) = nullptr;
    void (*DeleteBuffers)(gl::Sizei, const gl::Uint*) = nullptr;
    void (*EnableVertexAttribArray)(gl::Uint) = nullptr;
    void (*VertexAttribPointer)(gl::Uint, gl::Int, gl::Enum, gl::Boolean, gl::Sizei, const void*) = nullptr;
    void (*VertexAttribDivisor)(gl::Uint, gl::Uint) = nullptr;

    // drawing
    void (*DrawArrays)(gl::Enum, gl::Int, gl::Sizei) = nullptr;
    void (*DrawElements)(gl::Enum, gl::Sizei, gl::Enum, const void*) = nullptr;
    void (*DrawElementsInstanced)(gl::Enum, gl::Sizei, gl::Enum, const void*, gl::Sizei) = nullptr;

    // shaders
    gl::Uint (*CreateShader)(gl::Enum) = nullptr;
    void (*ShaderSource)(gl::Uint, gl::Sizei, const gl::Char* const*, const gl::Int*) = nullptr;
    void (*CompileShader)(gl::Uint) = nullptr;
    void (*GetShaderiv)(gl::Uint, gl::Enum, gl::Int*) = nullptr;
    void (*GetShaderInfoLog)(gl::Uint, gl::Sizei, gl::Sizei*, gl::Char*) = nullptr;
    void (*DeleteShader)(gl::Uint) = nullptr;
    gl::Uint (*CreateProgram)() = nullptr;
    void (*AttachShader)(gl::Uint, gl::Uint) = nullptr;
    void (*LinkProgram)(gl::Uint) = nullptr;
    void (*GetProgramiv)(gl::Uint, gl::Enum, gl::Int*) = nullptr;
    void (*GetProgramInfoLog)(gl::Uint, gl::Sizei, gl::Sizei*, gl::Char*) = nullptr;
    void (*DeleteProgram)(gl::Uint) = nullptr;
    void (*UseProgram)(gl::Uint) = nullptr;

    // uniforms
    gl::Int (*GetUniformLocation)(gl::Uint, const gl::Char*) = nullptr;
    void (*Uniform1i)(gl::Int, gl::Int) = nullptr;
    void (*Uniform1f)(gl::Int, gl::Float) = nullptr;
    void (*Uniform2f)(gl::Int, gl::Float, gl::Float) = nullptr;
    void (*Uniform3f)(gl::Int, gl::Float, gl::Float, gl::Float) = nullptr;
    void (*Uniform4f)(gl::Int, gl::Float, gl::Float, gl::Float, gl::Float) = nullptr;
    void (*Uniform3fv)(gl::Int, gl::Sizei, const gl::Float*) = nullptr;
    void (*Uniform4fv)(gl::Int, gl::Sizei, const gl::Float*) = nullptr;
    void (*UniformMatrix3fv)(gl::Int, gl::Sizei, gl::Boolean, const gl::Float*) = nullptr;
    void (*UniformMatrix4fv)(gl::Int, gl::Sizei, gl::Boolean, const gl::Float*) = nullptr;
    // Uniform buffer objects (P1.8): one block bind replaces a run of per-uniform uploads.
    gl::Uint (*GetUniformBlockIndex)(gl::Uint, const gl::Char*) = nullptr;
    void (*UniformBlockBinding)(gl::Uint, gl::Uint, gl::Uint) = nullptr;
    void (*BindBufferBase)(gl::Enum, gl::Uint, gl::Uint) = nullptr;
    void (*BindBufferRange)(gl::Enum, gl::Uint, gl::Uint, intptr_t, gl::Uintptr) = nullptr;

    // textures
    void (*GenTextures)(gl::Sizei, gl::Uint*) = nullptr;
    void (*BindTexture)(gl::Enum, gl::Uint) = nullptr;
    void (*DeleteTextures)(gl::Sizei, const gl::Uint*) = nullptr;
    void (*ActiveTexture)(gl::Enum) = nullptr;
    void (*TexImage2D)(gl::Enum, gl::Int, gl::Int, gl::Sizei, gl::Sizei, gl::Int, gl::Enum, gl::Enum,
                       const void*) = nullptr;
    void (*TexParameteri)(gl::Enum, gl::Enum, gl::Int) = nullptr;
    void (*GenerateMipmap)(gl::Enum) = nullptr;

    // framebuffers
    void (*GenFramebuffers)(gl::Sizei, gl::Uint*) = nullptr;
    void (*BindFramebuffer)(gl::Enum, gl::Uint) = nullptr;
    void (*DeleteFramebuffers)(gl::Sizei, const gl::Uint*) = nullptr;
    void (*FramebufferTexture2D)(gl::Enum, gl::Enum, gl::Enum, gl::Uint, gl::Int) = nullptr;
    void (*GenRenderbuffers)(gl::Sizei, gl::Uint*) = nullptr;
    void (*BindRenderbuffer)(gl::Enum, gl::Uint) = nullptr;
    void (*DeleteRenderbuffers)(gl::Sizei, const gl::Uint*) = nullptr;
    void (*RenderbufferStorage)(gl::Enum, gl::Enum, gl::Sizei, gl::Sizei) = nullptr;
    void (*RenderbufferStorageMultisample)(gl::Enum, gl::Sizei, gl::Enum, gl::Sizei, gl::Sizei) = nullptr;
    void (*FramebufferRenderbuffer)(gl::Enum, gl::Enum, gl::Enum, gl::Uint) = nullptr;
    gl::Enum (*CheckFramebufferStatus)(gl::Enum) = nullptr;
    void (*BlitFramebuffer)(gl::Int, gl::Int, gl::Int, gl::Int, gl::Int, gl::Int, gl::Int, gl::Int,
                            gl::Bitfield, gl::Enum) = nullptr;
    void (*DrawBuffers)(gl::Sizei, const gl::Enum*) = nullptr;
    void (*ReadPixels)(gl::Int, gl::Int, gl::Sizei, gl::Sizei, gl::Enum, gl::Enum, void*) = nullptr;

    // Optional GPU timer queries. Never consulted by complete(); check timerQuery.complete().
    GlTimerQueryApi timerQuery;

    // True when every entry point the renderer needs is resolved.
    bool complete() const;
    // Names of the missing entry points (empty when complete()).
    void missing(int* count, const char** firstMissing) const;
};

using GlProcLoader = void* (*)(const char* name);

// Fills `api` by resolving every used entry point through `loader`.
// Returns false when at least one symbol could not be resolved.
bool loadGlApi(GlApi* api, GlProcLoader loader);

// Resolves the optional timer-query entry points into api->timerQuery. Returns false, and leaves
// timerQuery incomplete, when any of them is missing. Callers treat that as "no GPU timing".
bool loadGlTimerQueryApi(GlApi* api, GlProcLoader loader);

// Vendor / renderer / version strings for the editor's device info panel.
struct GlDeviceInfo {
    std::string vendor;
    std::string renderer;
    std::string version;
    int maxTextureSize = 0;
    bool valid = false;
};

GlDeviceInfo queryGlDeviceInfo(const GlApi& api);

}  // namespace burhan
