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
#include <string>

#include "rendering/gl_api.hpp"

namespace burhan {
namespace rhi {

enum class Format : uint8_t {
    Rgba8Unorm,
    Rgba8Srgb,
    Depth16,
    Depth24,
    Depth32f,
    Rgba16f,  // reserved for the P1 HDR target; unavailable until the constant lands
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
struct BufferTag {};
using TextureHandle = Handle<TextureTag>;
using BufferHandle = Handle<BufferTag>;

struct TextureDesc {
    Extent extent{};
    Format format = Format::Rgba8Unorm;
    int mipLevels = 1;
    bool renderTarget = false;  // colour attachment or depth target
    bool linear = true;
    bool repeat = false;
    const void* pixels = nullptr;  // optional upload for mip 0
};

enum class BufferUsage : uint8_t { Vertex, Index, Uniform };

struct BufferDesc {
    BufferUsage usage = BufferUsage::Vertex;
    size_t bytes = 0;
    const void* data = nullptr;
    bool dynamic = false;
};

struct Capabilities {
    std::string renderer;
    std::string vendor;
    std::string version;
    int maxTextureSize = 0;
    int maxTextureUnits = 0;
    bool depthTextures = false;
    bool instancing = false;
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
};

// Identical rejection on every backend.
bool validateTextureDesc(const TextureDesc& desc, const Capabilities& caps, std::string* error);
bool validateBufferDesc(const BufferDesc& desc, std::string* error);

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

    virtual DeviceStats stats() const = 0;
    // Blocks until the GPU no longer reads resources this device created. Both backends implement it
    // (GL: Finish). Called before tearing down anything the GPU may still reference.
    virtual void waitIdle() = 0;
};

}  // namespace rhi
}  // namespace burhan
