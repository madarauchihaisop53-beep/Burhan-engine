// Recording RHI backend: no GPU, no GL, exact accounting.
//
// This is the backend the tests use. It validates every description through the shared rules, keeps
// a human-readable call log, and refuses anything a real backend would refuse — so a renderer test
// that passes here is testing the contract, not a mock's convenience.
#pragma once

#include <string>
#include <vector>

#include "rhi/detail/resource_table.hpp"
#include "rhi/rhi.hpp"

namespace burhan {
namespace rhi {

class NullDevice final : public Device {
public:
    explicit NullDevice(Capabilities caps = defaultCapabilities());

    static Capabilities defaultCapabilities();

    const char* backendName() const override { return "null"; }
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

    ShaderHandle createShaderProgram(const ShaderProgramDesc& desc, std::string* error) override;
    bool destroyShaderProgram(ShaderHandle handle) override;
    void bindShaderProgram(ShaderHandle handle) override;
    bool setUniform(ShaderHandle handle, const char* name, const UniformValue& value) override;

    PipelineHandle createPipeline(const PipelineDesc& desc, std::string* error) override;
    bool destroyPipeline(PipelineHandle handle) override;
    void bindPipeline(PipelineHandle handle) override;

    DeviceStats stats() const override { return stats_; }
    void waitIdle() override { ++idleCalls_; }

    // Test surface: what happened, in order.
    const std::vector<std::string>& calls() const { return calls_; }
    void clearCalls() { calls_.clear(); }
    int idleCalls() const { return idleCalls_; }
    const TextureDesc* textureDesc(TextureHandle handle) const;

private:
    struct TextureSlot {
        TextureDesc desc{};
    };
    struct BufferSlot {
        BufferDesc desc{};
        uint64_t bytes = 0;
    };
    struct FramebufferSlot {
        FramebufferDesc desc{};
    };
    struct ShaderSlot {
        std::string debugName;
        int uniformSets = 0;
    };
    struct PipelineSlot {
        ShaderHandle shader;
        PipelineState state;
    };
    struct VertexArraySlot {
        VertexArrayDesc desc{};
    };

    Capabilities capabilities_;
    detail::ResourceTable<TextureSlot> textures_;
    detail::ResourceTable<BufferSlot> buffers_;
    detail::ResourceTable<FramebufferSlot> framebuffers_;
    detail::ResourceTable<VertexArraySlot> vertexArrays_;
    detail::ResourceTable<ShaderSlot> shaders_;
    detail::ResourceTable<PipelineSlot> pipelines_;
    DeviceStats stats_{};
    std::vector<std::string> calls_;
    int idleCalls_ = 0;
};

}  // namespace rhi
}  // namespace burhan
