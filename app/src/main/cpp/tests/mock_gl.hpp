// Recording OpenGL ES mock.
//
// The renderer only talks to the GlApi table, so the test suite can execute the real
// renderer code paths (state setup, shadow pass, culling, draw submission) without a
// GPU and assert on the exact GL calls that were issued.
#pragma once

#include <cstring>
#include <string>
#include <vector>

#include "rendering/gl_api.hpp"

namespace burhan_test {

struct MockGl {
    static MockGl& instance() {
        static MockGl mock;
        return mock;
    }

    void reset() {
        *this = MockGl{};
    }

    std::vector<std::string> events;
    int drawElementsCalls = 0;
    int drawElementsInstancedCalls = 0;
    int drawArraysCalls = 0;
    int blendEnables = 0;
    int depthTestDisables = 0;
    int framebufferBindings = 0;
    int renderbufferStorageMultisampleCalls = 0;
    int blitFramebufferCalls = 0;
    int lastSampleCount = 0;
    int textureCreations = 0;
    int bufferCreations = 0;
    int shaderCompiles = 0;
    int programLinks = 0;
    int viewportWidth = 0;
    int viewportHeight = 0;
    int lastClearBits = 0;
    bool deleted = false;
    uint32_t nextId = 1;
    // RHI-level recording: what the backend actually asked the driver to do.
    int texImage2DCalls = 0;
    int lastTexImageInternalFormat = 0;
    int texParameteriCalls = 0;
    int textureDeletions = 0;
    int uniformBlockBindings = 0;
    int bufferBaseBindings = 0;
    int blendFuncCalls = 0;
    int lastBlendSrc = 0;
    int lastBlendDst = 0;
    int bufferDataCalls = 0;
    int bufferSubDataCalls = 0;
    int bufferDeletions = 0;
    size_t lastBufferDataBytes = 0;
    int finishCalls = 0;
    // GL_EXT_disjoint_timer_query model (P2-BART-2.1). Defaults describe a device that does not
    // advertise the extension; a test opts in by setting `extensions` and installing the table.
    std::string extensions = "OpenGL ES 3.0 Mock";
    int timerCounterBits = 36;
    bool timerCreateFails = false;
    int timerCreateLimit = -1;      // >= 0: only this many query objects can be created
    bool timerResultReady = true;
    uint64_t timerNanoseconds = 1500000;
    int timerDisjointPending = 0;   // set by a test; GetIntegerv(GPU_DISJOINT) reads and clears it
    int timerQueriesCreated = 0;
    int timerQueriesDeleted = 0;
    int timerBegins = 0;
    int timerEnds = 0;
    int timerResultReads = 0;
    int timerAvailabilityPolls = 0;
    int timerDisjointReads = 0;
    uint32_t nextTimerQuery = 1000;
};

namespace mock {

inline MockGl& m() { return MockGl::instance(); }

inline void Enable(burhan::gl::Enum cap) {
    m().events.push_back("enable:" + std::to_string(cap));
    (void)cap;
}
inline void Disable(burhan::gl::Enum cap) {
    m().events.push_back("disable:" + std::to_string(cap));
}
inline void ClearColor(float, float, float, float) {}
inline void Clear(burhan::gl::Bitfield bits) {
    m().lastClearBits = static_cast<int>(bits);
    m().events.push_back("clear:" + std::to_string(bits));
}
inline void Viewport(int, int, int width, int height) {
    m().viewportWidth = width;
    m().viewportHeight = height;
}
inline void Scissor(int, int, int, int) {}
inline void DepthFunc(burhan::gl::Enum func) {
    m().events.push_back("depthfunc:" + std::to_string(func));
}
inline void DepthMask(burhan::gl::Boolean flag) {
    m().events.push_back(std::string("depthmask:") + (flag != 0 ? "1" : "0"));
}
inline void BlendFunc(burhan::gl::Enum src, burhan::gl::Enum dst) {
    ++m().blendFuncCalls;
    m().lastBlendSrc = static_cast<int>(src);
    m().lastBlendDst = static_cast<int>(dst);
}
inline void CullFace(burhan::gl::Enum mode) {
    m().events.push_back("cull:" + std::to_string(mode));
}
inline void FrontFace(burhan::gl::Enum) {}
inline void PolygonOffset(float factor, float units) {
    m().events.push_back("polygonoffset:" + std::to_string(factor) + ":" + std::to_string(units));
}
inline void PixelStorei(burhan::gl::Enum, int) {}
inline burhan::gl::Enum GetError() { return burhan::gl::kNoError; }
inline void Finish() { ++m().finishCalls; }
inline const burhan::gl::Ubyte* GetString(burhan::gl::Enum name) {
    if (name == burhan::gl::kVendor) {
        return reinterpret_cast<const burhan::gl::Ubyte*>("MockVendor");
    }
    if (name == burhan::gl::kRenderer) {
        return reinterpret_cast<const burhan::gl::Ubyte*>("MockRenderer");
    }
    if (name == burhan::gl::kExtensions) {
        return reinterpret_cast<const burhan::gl::Ubyte*>(m().extensions.c_str());
    }
    return reinterpret_cast<const burhan::gl::Ubyte*>("OpenGL ES 3.0 Mock");
}
inline void GetIntegerv(burhan::gl::Enum name, int* value) {
    if (value != nullptr) {
        if (name == burhan::gl::kMaxTextureSize) {
            *value = 4096;
        } else if (name == burhan::gl::kMaxTextureImageUnits) {
            *value = 16;
        } else if (name == burhan::gl::kMaxSamples) {
            *value = 4;
        } else if (name == burhan::gl::kGpuDisjointExt) {
            *value = m().timerDisjointPending;
            m().timerDisjointPending = 0;
            ++m().timerDisjointReads;
        } else {
            *value = 0;
        }
    }
}
// GL_EXT_disjoint_timer_query entry points. Each records what the driver was asked to do.
inline void GenQueriesEXT(int count, uint32_t* ids) {
    for (int i = 0; i < count; ++i) {
        const bool limited = m().timerCreateLimit >= 0 && m().timerQueriesCreated >= m().timerCreateLimit;
        ids[i] = (m().timerCreateFails || limited) ? 0 : m().nextTimerQuery++;
        if (ids[i] != 0) {
            ++m().timerQueriesCreated;
        }
    }
}
inline void DeleteQueriesEXT(int count, const uint32_t* ids) {
    for (int i = 0; i < count; ++i) {
        if (ids[i] != 0) {
            ++m().timerQueriesDeleted;
        }
    }
}
inline void BeginQueryEXT(burhan::gl::Enum target, uint32_t) {
    if (target == burhan::gl::kTimeElapsedExt) {
        ++m().timerBegins;
        m().events.push_back("timer-begin");
    }
}
inline void EndQueryEXT(burhan::gl::Enum target) {
    if (target == burhan::gl::kTimeElapsedExt) {
        ++m().timerEnds;
        m().events.push_back("timer-end");
    }
}
inline void GetQueryivEXT(burhan::gl::Enum target, burhan::gl::Enum pname, int* value) {
    if (value != nullptr) {
        *value = (target == burhan::gl::kTimeElapsedExt && pname == burhan::gl::kQueryCounterBitsExt)
                     ? m().timerCounterBits
                     : 0;
    }
}
inline void GetQueryObjectivEXT(uint32_t, burhan::gl::Enum pname, int* value) {
    if (value != nullptr) {
        ++m().timerAvailabilityPolls;
        *value = (pname == burhan::gl::kQueryResultAvailableExt && m().timerResultReady) ? 1 : 0;
    }
}
inline void GetQueryObjectui64vEXT(uint32_t, burhan::gl::Enum pname, uint64_t* value) {
    if (value != nullptr) {
        ++m().timerResultReads;
        *value = pname == burhan::gl::kQueryResultExt ? m().timerNanoseconds : 0;
    }
}
inline void GenVertexArrays(int count, uint32_t* ids) {
    for (int i = 0; i < count; ++i) {
        ids[i] = m().nextId++;
    }
}
inline void BindVertexArray(uint32_t) {}
inline void DeleteVertexArrays(int, const uint32_t*) { m().deleted = true; }
inline void GenBuffers(int count, uint32_t* ids) {
    for (int i = 0; i < count; ++i) {
        ids[i] = m().nextId++;
        ++m().bufferCreations;
    }
}
inline void BindBuffer(burhan::gl::Enum, uint32_t) {}
inline void BufferData(burhan::gl::Enum, burhan::gl::Uintptr size, const void*, burhan::gl::Enum) {
    ++m().bufferDataCalls;
    m().lastBufferDataBytes = size;
}
inline void BufferSubData(burhan::gl::Enum, intptr_t, burhan::gl::Uintptr, const void*) {
    ++m().bufferSubDataCalls;
}
inline void DeleteBuffers(int, const uint32_t*) {
    m().deleted = true;
    ++m().bufferDeletions;
}
inline void EnableVertexAttribArray(uint32_t) {}
inline void VertexAttribPointer(uint32_t, int, burhan::gl::Enum, burhan::gl::Boolean, int, const void*) {}
inline void VertexAttribDivisor(uint32_t, uint32_t) {}
inline void DrawArrays(burhan::gl::Enum, int, int) { ++m().drawArraysCalls; }
inline void DrawElements(burhan::gl::Enum mode, int, burhan::gl::Enum, const void*) {
    ++m().drawElementsCalls;
    m().events.push_back(mode == burhan::gl::kLines ? "draw-lines" : "draw-triangles");
}
inline void DrawElementsInstanced(burhan::gl::Enum, int, burhan::gl::Enum, const void*, int) {
    ++m().drawElementsInstancedCalls;
}
inline uint32_t CreateShader(burhan::gl::Enum) {
    ++m().shaderCompiles;
    return m().nextId++;
}
inline void ShaderSource(uint32_t, int, const burhan::gl::Char* const*, const int*) {}
inline void CompileShader(uint32_t) {}
inline void GetShaderiv(uint32_t, burhan::gl::Enum pname, int* value) {
    if (value != nullptr) {
        *value = pname == burhan::gl::kInfoLogLength ? 0 : 1;  // compiled
    }
}
inline void GetShaderInfoLog(uint32_t, int, int* length, burhan::gl::Char*) {
    if (length != nullptr) {
        *length = 0;
    }
}
inline void DeleteShader(uint32_t) {}
inline uint32_t CreateProgram() {
    ++m().programLinks;
    return m().nextId++;
}
inline void AttachShader(uint32_t, uint32_t) {}
inline void LinkProgram(uint32_t) {}
inline void GetProgramiv(uint32_t, burhan::gl::Enum pname, int* value) {
    if (value != nullptr) {
        *value = pname == burhan::gl::kInfoLogLength ? 0 : 1;  // linked
    }
}
inline void GetProgramInfoLog(uint32_t, int, int* length, burhan::gl::Char*) {
    if (length != nullptr) {
        *length = 0;
    }
}
inline void DeleteProgram(uint32_t) {}
inline void UseProgram(uint32_t) {}
inline int GetUniformLocation(uint32_t, const burhan::gl::Char*) { return -1; }
inline void Uniform1i(int, int) {}
inline void Uniform1f(int, float) {}
inline void Uniform2f(int, float, float) {}
inline void Uniform3f(int, float, float, float) {}
inline void Uniform4f(int, float, float, float, float) {}
inline void Uniform3fv(int, int, const float*) {}
inline void Uniform4fv(int, int, const float*) {}
inline void UniformMatrix3fv(int, int, burhan::gl::Boolean, const float*) {}
inline void UniformMatrix4fv(int, int, burhan::gl::Boolean, const float*) {}
inline void GenTextures(int count, uint32_t* ids) {
    for (int i = 0; i < count; ++i) {
        ids[i] = m().nextId++;
        ++m().textureCreations;
    }
}
inline burhan::gl::Uint GetUniformBlockIndex(uint32_t, const char*) { return 0; }
inline void UniformBlockBinding(uint32_t, uint32_t, uint32_t) { ++m().uniformBlockBindings; }
inline void BindBufferBase(burhan::gl::Enum, uint32_t, uint32_t) { ++m().bufferBaseBindings; }
inline void BindBufferRange(burhan::gl::Enum, uint32_t, uint32_t, intptr_t, uintptr_t) {
    ++m().bufferBaseBindings;
}
inline void BindTexture(burhan::gl::Enum, uint32_t) {}
inline void DeleteTextures(int, const uint32_t*) {
    m().deleted = true;
    ++m().textureDeletions;
}
inline void ActiveTexture(burhan::gl::Enum) {}
inline void TexImage2D(burhan::gl::Enum, int, int internalFormat, int, int, int, burhan::gl::Enum,
                       burhan::gl::Enum, const void*) {
    ++m().texImage2DCalls;
    m().lastTexImageInternalFormat = internalFormat;
}
inline void TexParameteri(burhan::gl::Enum, burhan::gl::Enum, int) { ++m().texParameteriCalls; }
inline void GenerateMipmap(burhan::gl::Enum) {}
inline void GenFramebuffers(int count, uint32_t* ids) {
    for (int i = 0; i < count; ++i) {
        ids[i] = m().nextId++;
    }
}
inline void BindFramebuffer(burhan::gl::Enum, uint32_t) { ++m().framebufferBindings; }
inline void DeleteFramebuffers(int, const uint32_t*) { m().deleted = true; }
inline void FramebufferTexture2D(burhan::gl::Enum, burhan::gl::Enum, burhan::gl::Enum, uint32_t, int) {}
inline void GenRenderbuffers(int count, uint32_t* ids) {
    for (int i = 0; i < count; ++i) {
        ids[i] = m().nextId++;
    }
}
inline void BindRenderbuffer(burhan::gl::Enum, uint32_t) {}
inline void DeleteRenderbuffers(int, const uint32_t*) {}
inline void RenderbufferStorage(burhan::gl::Enum, burhan::gl::Enum, int, int) {}
inline void RenderbufferStorageMultisample(burhan::gl::Enum, int samples, burhan::gl::Enum, int, int) {
    ++m().renderbufferStorageMultisampleCalls;
    m().lastSampleCount = samples;
}
inline void FramebufferRenderbuffer(burhan::gl::Enum, burhan::gl::Enum, burhan::gl::Enum, uint32_t) {}
inline burhan::gl::Enum CheckFramebufferStatus(burhan::gl::Enum) { return burhan::gl::kFramebufferComplete; }
inline void BlitFramebuffer(int, int, int, int, int, int, int, int, burhan::gl::Bitfield, burhan::gl::Enum) {
    ++m().blitFramebufferCalls;
}
inline void DrawBuffers(int, const burhan::gl::Enum*) {}
inline void ReadPixels(int, int, int, int, burhan::gl::Enum, burhan::gl::Enum, void*) {}

}  // namespace mock

inline void installMockGl(burhan::GlApi* api);

// Loader that resolves every entry point to the mock implementation, exactly like the
// EGL loader does on device. Used to test the JNI-level NativeBridge end to end.
inline void* mockGlProcLoader(const char* name) {
    struct Entry {
        const char* name;
        void* pointer;
    };
    static const std::vector<Entry> table = [] {
        burhan::GlApi api{};
        installMockGl(&api);
        std::vector<Entry> entries;
#define BURHAN_MOCK_PROC(fn) entries.push_back({"gl" #fn, reinterpret_cast<void*>(api.fn)});
        BURHAN_GL_FUNCTION_LIST(BURHAN_MOCK_PROC)
#undef BURHAN_MOCK_PROC
        return entries;
    }();
    if (name == nullptr) {
        return nullptr;
    }
    for (const Entry& entry : table) {
        if (std::strcmp(entry.name, name) == 0) {
            return entry.pointer;
        }
    }
    return nullptr;
}

// Installs the optional timer-query table into `api`. Call after installMockGl, which resets state.
inline void installMockTimerQuery(burhan::GlApi* api) {
    api->timerQuery.GenQueries = mock::GenQueriesEXT;
    api->timerQuery.DeleteQueries = mock::DeleteQueriesEXT;
    api->timerQuery.BeginQuery = mock::BeginQueryEXT;
    api->timerQuery.EndQuery = mock::EndQueryEXT;
    api->timerQuery.GetQueryiv = mock::GetQueryivEXT;
    api->timerQuery.GetQueryObjectiv = mock::GetQueryObjectivEXT;
    api->timerQuery.GetQueryObjectui64v = mock::GetQueryObjectui64vEXT;
}

// Loader for the optional table only, resolving the EXT-suffixed names.
inline void* mockTimerProcLoader(const char* name) {
    if (name == nullptr) {
        return nullptr;
    }
    burhan::GlApi api{};
    installMockTimerQuery(&api);
    struct Entry {
        const char* name;
        void* pointer;
    };
    const Entry entries[] = {
        {"glGenQueriesEXT", reinterpret_cast<void*>(api.timerQuery.GenQueries)},
        {"glDeleteQueriesEXT", reinterpret_cast<void*>(api.timerQuery.DeleteQueries)},
        {"glBeginQueryEXT", reinterpret_cast<void*>(api.timerQuery.BeginQuery)},
        {"glEndQueryEXT", reinterpret_cast<void*>(api.timerQuery.EndQuery)},
        {"glGetQueryivEXT", reinterpret_cast<void*>(api.timerQuery.GetQueryiv)},
        {"glGetQueryObjectivEXT", reinterpret_cast<void*>(api.timerQuery.GetQueryObjectiv)},
        {"glGetQueryObjectui64vEXT", reinterpret_cast<void*>(api.timerQuery.GetQueryObjectui64v)},
    };
    for (const Entry& entry : entries) {
        if (std::strcmp(entry.name, name) == 0) {
            return entry.pointer;
        }
    }
    return nullptr;
}

inline void installMockGl(burhan::GlApi* api) {
    MockGl::instance().reset();
    api->Enable = mock::Enable;
    api->Disable = mock::Disable;
    api->ClearColor = mock::ClearColor;
    api->Clear = mock::Clear;
    api->Viewport = mock::Viewport;
    api->Scissor = mock::Scissor;
    api->DepthFunc = mock::DepthFunc;
    api->DepthMask = mock::DepthMask;
    api->BlendFunc = mock::BlendFunc;
    api->CullFace = mock::CullFace;
    api->FrontFace = mock::FrontFace;
    api->PolygonOffset = mock::PolygonOffset;
    api->PixelStorei = mock::PixelStorei;
    api->GetError = mock::GetError;
    api->Finish = mock::Finish;
    api->GetString = mock::GetString;
    api->GetIntegerv = mock::GetIntegerv;
    api->GenVertexArrays = mock::GenVertexArrays;
    api->BindVertexArray = mock::BindVertexArray;
    api->DeleteVertexArrays = mock::DeleteVertexArrays;
    api->GenBuffers = mock::GenBuffers;
    api->BindBuffer = mock::BindBuffer;
    api->BufferData = mock::BufferData;
    api->BufferSubData = mock::BufferSubData;
    api->DeleteBuffers = mock::DeleteBuffers;
    api->EnableVertexAttribArray = mock::EnableVertexAttribArray;
    api->VertexAttribPointer = mock::VertexAttribPointer;
    api->VertexAttribDivisor = mock::VertexAttribDivisor;
    api->DrawArrays = mock::DrawArrays;
    api->DrawElements = mock::DrawElements;
    api->DrawElementsInstanced = mock::DrawElementsInstanced;
    api->CreateShader = mock::CreateShader;
    api->ShaderSource = mock::ShaderSource;
    api->CompileShader = mock::CompileShader;
    api->GetShaderiv = mock::GetShaderiv;
    api->GetShaderInfoLog = mock::GetShaderInfoLog;
    api->DeleteShader = mock::DeleteShader;
    api->CreateProgram = mock::CreateProgram;
    api->AttachShader = mock::AttachShader;
    api->LinkProgram = mock::LinkProgram;
    api->GetProgramiv = mock::GetProgramiv;
    api->GetProgramInfoLog = mock::GetProgramInfoLog;
    api->DeleteProgram = mock::DeleteProgram;
    api->UseProgram = mock::UseProgram;
    api->GetUniformLocation = mock::GetUniformLocation;
    api->Uniform1i = mock::Uniform1i;
    api->Uniform1f = mock::Uniform1f;
    api->Uniform2f = mock::Uniform2f;
    api->Uniform3f = mock::Uniform3f;
    api->Uniform4f = mock::Uniform4f;
    api->Uniform3fv = mock::Uniform3fv;
    api->Uniform4fv = mock::Uniform4fv;
    api->UniformMatrix3fv = mock::UniformMatrix3fv;
    api->UniformMatrix4fv = mock::UniformMatrix4fv;
    api->GetUniformBlockIndex = mock::GetUniformBlockIndex;
    api->UniformBlockBinding = mock::UniformBlockBinding;
    api->BindBufferBase = mock::BindBufferBase;
    api->BindBufferRange = mock::BindBufferRange;
    api->GenTextures = mock::GenTextures;
    api->BindTexture = mock::BindTexture;
    api->DeleteTextures = mock::DeleteTextures;
    api->ActiveTexture = mock::ActiveTexture;
    api->TexImage2D = mock::TexImage2D;
    api->TexParameteri = mock::TexParameteri;
    api->GenerateMipmap = mock::GenerateMipmap;
    api->GenFramebuffers = mock::GenFramebuffers;
    api->BindFramebuffer = mock::BindFramebuffer;
    api->DeleteFramebuffers = mock::DeleteFramebuffers;
    api->FramebufferTexture2D = mock::FramebufferTexture2D;
    api->GenRenderbuffers = mock::GenRenderbuffers;
    api->BindRenderbuffer = mock::BindRenderbuffer;
    api->DeleteRenderbuffers = mock::DeleteRenderbuffers;
    api->RenderbufferStorage = mock::RenderbufferStorage;
    api->RenderbufferStorageMultisample = mock::RenderbufferStorageMultisample;
    api->FramebufferRenderbuffer = mock::FramebufferRenderbuffer;
    api->CheckFramebufferStatus = mock::CheckFramebufferStatus;
    api->BlitFramebuffer = mock::BlitFramebuffer;
    api->DrawBuffers = mock::DrawBuffers;
    api->ReadPixels = mock::ReadPixels;
}

}  // namespace burhan_test
