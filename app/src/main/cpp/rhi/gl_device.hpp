// GL ES 3.0 backend for the RHI, implemented over the engine's `GlApi` function table.
//
// It is a *backend*, not the interface: the rest of the engine includes `rhi/rhi.hpp` and never a
// `gl::` constant. Keeping `GlApi` underneath means the EGL loader, the shader path and the existing
// tests keep working while the renderer migrates pass by pass (strangler, ADR 0002).
#pragma once

#include <string>

#include "rhi/detail/resource_table.hpp"
#include "rhi/rhi.hpp"

namespace burhan {
namespace rhi {

class GlDevice final : public Device {
public:
    // `gl` must outlive the device (the engine owns one table for the process).
    explicit GlDevice(GlApi* gl);
    ~GlDevice() override;

    // Queries capabilities and verifies the entry points this backend needs. A missing function is a
    // hard failure with the name in the error, not a crash later.
    bool initialize(std::string* error);
    // Releases every live resource. Idempotent; called by the destructor.
    void releaseAll();

    const char* backendName() const override { return "gl"; }
    const Capabilities& capabilities() const override { return capabilities_; }

    TextureHandle createTexture(const TextureDesc& desc, std::string* error) override;
    bool destroyTexture(TextureHandle handle) override;

    BufferHandle createBuffer(const BufferDesc& desc, std::string* error) override;
    bool updateBuffer(BufferHandle handle, size_t offset, const void* data, size_t bytes) override;
    bool destroyBuffer(BufferHandle handle) override;

    FramebufferHandle createFramebuffer(const FramebufferDesc& desc, std::string* error) override;
    bool destroyFramebuffer(FramebufferHandle handle) override;

    VertexArrayHandle createVertexArray(const VertexArrayDesc& desc, std::string* error) override;
    bool destroyVertexArray(VertexArrayHandle handle) override;

    std::unique_ptr<CmdList> createCmdList() override;

    DeviceStats stats() const override { return stats_; }
    void waitIdle() override;

    // Test/diagnostic surface: the GL name behind a handle (0 when the handle is stale).
    gl::Handle nativeTexture(TextureHandle handle) const;
    gl::Handle nativeBuffer(BufferHandle handle) const;
    gl::Handle nativeFramebuffer(FramebufferHandle handle) const;
    gl::Handle nativeVertexArray(VertexArrayHandle handle) const;
    // The command list needs the function table; it does not need to own it.
    GlApi* api() const { return gl_; }

private:
    struct TextureSlot {
        gl::Handle glHandle = 0;
        TextureDesc desc{};
    };
    struct BufferSlot {
        gl::Handle glHandle = 0;
        BufferDesc desc{};
        gl::Enum target = gl::kArrayBuffer;
    };

    struct FramebufferSlot {
        gl::Handle glHandle = 0;
        FramebufferDesc desc{};
    };
    struct VertexArraySlot {
        gl::Handle glHandle = 0;
        VertexArrayDesc desc{};
    };

    static gl::Enum bufferTarget(BufferUsage usage);
    void queryCapabilities();

    GlApi* gl_ = nullptr;
    Capabilities capabilities_{};
    detail::ResourceTable<TextureSlot> textures_;
    detail::ResourceTable<BufferSlot> buffers_;
    detail::ResourceTable<FramebufferSlot> framebuffers_;
    detail::ResourceTable<VertexArraySlot> vertexArrays_;
    DeviceStats stats_{};
    bool initialized_ = false;
};

}  // namespace rhi
}  // namespace burhan
