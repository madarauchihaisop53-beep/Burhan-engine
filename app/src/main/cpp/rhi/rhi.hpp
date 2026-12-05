// RHI — the graphics interface the engine is allowed to see.
//
// Why this exists: `GlApi` is a function table, not an abstraction (assessment finding R1). Every
// call site in the renderer speaks GL, so a Vulkan or desktop backend would mean rewriting the
// renderer. This layer is the seam: handles and descriptions in, resource creation out, with the GL
// implementation in `rhi/gl_device.*` and a recording mock in `rhi/null_device.*`.
//
// Scope of this first slice (P0.2a, see docs/M3_MASTER_CHECKLIST.md): device capabilities, texture
// and buffer resources, and honest statistics. Command lists, passes and pipelines come in P0.2b;
// the renderer is re-pointed at this interface in P0.2c.
//
// Rules the rest of the engine relies on:
//   * Handles are generation-checked: a handle to a destroyed resource is invalid, never reused.
//   * Descriptions are validated by the shared functions below, so every backend rejects the same
//     input with the same message.
//   * A format that the current API cannot create is reported as unavailable, with a reason. It is
//     never silently substituted (that is how "HDR support" turns into a lie).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "rendering/gl_api.hpp"
#include "rhi/gpu_timing.hpp"

namespace burhan {
namespace rhi {

enum class Format : uint8_t {
    Rgba8Unorm,
    Rgba8Srgb,
    Depth16,
    Depth24,
    Depth32f,
    Rgba16f,  // linear half-float HDR scene target
    Count
};

struct FormatInfo {
    const char* name = "unknown";
    bool available = false;
    bool depth = false;
    bool srgb = false;
    int bytesPerPixel = 0;
    gl::Enum internalFormat = 0;
    gl::Enum pixelFormat = 0;
    gl::Enum pixelType = 0;
    const char* unavailableReason = "";
};

const FormatInfo& formatInfo(Format format);
const char* formatName(Format format);

struct Extent {
    int width = 0;
    int height = 0;
};

// Opaque, generation-checked handle. `id == 0` is never valid.
template <typename Tag>
struct Handle {
    uint32_t id = 0;
    constexpr explicit operator bool() const { return id != 0; }
    friend constexpr bool operator==(Handle left, Handle right) { return left.id == right.id; }
    friend constexpr bool operator!=(Handle left, Handle right) { return left.id != right.id; }
};

struct TextureTag {};
struct FramebufferTag {};
struct VertexArrayTag {};
struct ShaderTag {};
struct PipelineTag {};
struct BufferTag {};
using TextureHandle = Handle<TextureTag>;
using BufferHandle = Handle<BufferTag>;
using FramebufferHandle = Handle<FramebufferTag>;
using VertexArrayHandle = Handle<VertexArrayTag>;
using ShaderHandle = Handle<ShaderTag>;
using PipelineHandle = Handle<PipelineTag>;

struct TextureDesc {
    Extent extent{};
    Format format = Format::Rgba8Unorm;
    int mipLevels = 1;
    bool renderTarget = false;  // colour attachment or depth target
    bool linear = true;
    bool repeat = false;   // wrap U
    bool repeatV = false;  // wrap V
    bool mipmaps = false;  // generate the full mip chain after upload
    // Shadow samplers: the depth texture is sampled by comparison (GLSL ES 3.0 requires this to make
    // `sampler2DShadow` work at all).
    bool compareRefToTexture = false;
    const void* pixels = nullptr;  // optional upload for mip 0
};

enum class BufferUsage : uint8_t { Vertex, Index, Uniform };

struct BufferDesc {
    BufferUsage usage = BufferUsage::Vertex;
    size_t bytes = 0;
    const void* data = nullptr;
    bool dynamic = false;
};

// A framebuffer with an optional colour target and an optional depth target. The shadow map uses
// depth only; the HDR scene target uses both. At least one attachment is required.
struct FramebufferDesc {
    TextureHandle color;
    TextureHandle depth;
    Extent extent{};
    // 0 or 1 = regular single-sample target. 2/4/... requests multisample renderbuffer storage;
    // the backend resolves into color/depth with resolveFramebuffer().
    int samples = 1;
};

// Declarative vertex input. GL needs a VAO to bind attributes; the null backend needs nothing. Stating
// the layout as data keeps that difference inside the backend instead of in `GpuMesh`.
struct VertexAttribute {
    uint8_t location = 0;
    uint8_t components = 0;
    uint32_t offset = 0;
};

struct VertexArrayDesc {
    BufferHandle vertexBuffer;
    BufferHandle indexBuffer;
    uint32_t stride = 0;
    static constexpr int kMaxAttributes = 8;
    VertexAttribute attributes[kMaxAttributes]{};
    int attributeCount = 0;
};

// Mirrors the depth comparisons any backend can express. `Lequal` is the default for opaque geometry.
enum class CompareOp : std::uint8_t { Never, Less, Equal, Lequal, Greater, Notequal, Gequal, Always };

enum class CullMode : std::uint8_t { None, Front, Back };

// The four blend factors the engine's GL ES 3.0 table can express. A wider set belongs with the
// backend that can actually honour it; listing factors with no constant would be a false capability.
enum class BlendFactor : std::uint8_t { Zero, One, SrcAlpha, OneMinusSrcAlpha };

enum class FrontFace : std::uint8_t { CounterClockwise, Clockwise };

// Plain data: comparison is the API, so a backend can skip redundant work when it is allowed to.
struct PipelineState {
    bool depthTest = true;
    bool depthWrite = true;
    CompareOp depthCompare = CompareOp::Less;
    bool blend = false;
    BlendFactor blendSrc = BlendFactor::SrcAlpha;
    BlendFactor blendDst = BlendFactor::OneMinusSrcAlpha;
    CullMode cull = CullMode::Back;
    bool polygonOffset = false;
    float polygonOffsetFactor = 0.0f;
    float polygonOffsetUnits = 0.0f;

    bool operator==(const PipelineState& other) const;
    bool operator!=(const PipelineState& other) const { return !(*this == other); }
};


struct ShaderProgramDesc {
    const char* vertexSource = nullptr;
    const char* fragmentSource = nullptr;
    const char* debugName = "";  // error messages must say which pass failed
};

enum class UniformType : uint8_t { Int, Float, Vec2, Vec3, Vec4, Mat3, Mat4, Vec4Array };

// One entry point instead of nine virtuals: the set of uniform kinds is open-ended.
struct UniformValue {
    UniformType type = UniformType::Float;
    int count = 1;
    const float* floats = nullptr;
    const int* ints = nullptr;
};

struct PipelineDesc {
    ShaderHandle shader;
    PipelineState state;
};

struct Capabilities {
    std::string renderer;
    std::string vendor;
    std::string version;
    int maxTextureSize = 0;
    int maxTextureUnits = 0;
    bool depthTextures = false;
    bool instancing = false;
    // Rgba16f render targets. GL ES 3.0 does not guarantee float colour attachments on every
    // device, so the renderer tries and falls back to LDR rather than assuming.
    bool hdrColor = false;
    // Maximum MSAA sample count (0 = unsupported). Capability tiers pick 4x only when allowed.
    int maxSamples = 0;
    // GPU frame timing is available (P2-BART-2.1). False means BART uses CPU submission time only.
    bool gpuTiming = false;
};

struct DeviceStats {
    int textures = 0;
    int buffers = 0;
    uint64_t textureBytes = 0;
    uint64_t bufferBytes = 0;
    uint64_t creates = 0;
    uint64_t destroys = 0;
    uint64_t uploads = 0;
    uint64_t uploadBytes = 0;
    int framebuffers = 0;
    int vertexArrays = 0;
    int shaderPrograms = 0;
    int pipelines = 0;
    // Multisample resolve blits; one per frame when MSAA is active.
    int resolves = 0;
};

// Identical rejection on every backend.
bool validateTextureDesc(const TextureDesc& desc, const Capabilities& caps, std::string* error);
bool validateBufferDesc(const BufferDesc& desc, std::string* error);
bool validateFramebufferDesc(const FramebufferDesc& desc, std::string* error);

// Bytes a texture occupies at mip 0 (mips are counted separately by the caller).
uint64_t textureByteSize(const TextureDesc& desc);

class Device {
public:
    virtual ~Device() = default;

    virtual const char* backendName() const = 0;
    virtual const Capabilities& capabilities() const = 0;

    virtual TextureHandle createTexture(const TextureDesc& desc, std::string* error) = 0;
    // Returns false for a stale or foreign handle; never crashes on one.
    virtual bool destroyTexture(TextureHandle handle) = 0;

    virtual BufferHandle createBuffer(const BufferDesc& desc, std::string* error) = 0;
    virtual bool updateBuffer(BufferHandle handle, size_t offset, const void* data, size_t bytes) = 0;
    virtual bool destroyBuffer(BufferHandle handle) = 0;

    // Depth-only framebuffer. Creation performs the backend completeness check and reports it.
    virtual FramebufferHandle createFramebuffer(const FramebufferDesc& desc, std::string* error) = 0;
    virtual bool destroyFramebuffer(FramebufferHandle handle) = 0;
    // Resolves a multisample framebuffer into a single-sample one (colour + depth).
    // Returns false if either handle is stale or the source is not multisampled.
    virtual bool resolveFramebuffer(FramebufferHandle source, FramebufferHandle destination) = 0;

    // Vertex input state bound to two buffers created by this device.
    virtual VertexArrayHandle createVertexArray(const VertexArrayDesc& desc, std::string* error) = 0;
    virtual bool destroyVertexArray(VertexArrayHandle handle) = 0;

    // Shader programs own a GPU program object; the null backend validates instead of compiling.
    virtual ShaderHandle createShaderProgram(const ShaderProgramDesc& desc, std::string* error) = 0;
    virtual bool destroyShaderProgram(ShaderHandle handle) = 0;
    virtual void bindShaderProgram(ShaderHandle handle) = 0;
    // Unknown names and stale handles are refused, not ignored silently.
    virtual bool setUniform(ShaderHandle handle, const char* name, const UniformValue& value) = 0;

    virtual PipelineHandle createPipeline(const PipelineDesc& desc, std::string* error) = 0;
    virtual bool destroyPipeline(PipelineHandle handle) = 0;
    // Binds the program and applies the pipeline state: state first, then the program, matching the
    // order the shadow pass has always used.
    virtual void bindPipeline(PipelineHandle handle) = 0;

    // Command lists are created by the device because they need its resource names.
    // Binds a byte range of a uniform buffer to a block binding point. Returns false when the
    // backend cannot do it (missing GL entry points, stale buffer), never crashes.
    virtual bool bindUniformBuffer(uint32_t binding, BufferHandle buffer, size_t offset, size_t bytes) = 0;
    // Binds a named uniform block in a shader to a binding point. Returns false if the block is
    // absent (the driver may have optimised it away).
    virtual bool bindUniformBlock(ShaderHandle shader, const char* blockName, uint32_t binding) = 0;

    virtual std::unique_ptr<class CmdList> createCmdList() = 0;

    virtual DeviceStats stats() const = 0;
    // Blocks until the GPU no longer reads resources this device created. Both backends implement it
    // (GL: Finish). Called before tearing down anything the GPU may still reference.
    virtual void waitIdle() = 0;

    // GPU frame timer (P2-BART-2.1). Never null for a backend that owns one; check
    // capability().supported() before use. Null means the backend has no timing at all.
    virtual GpuFrameTimer* gpuFrameTimer() = 0;
};

}  // namespace rhi
}  // namespace burhan
