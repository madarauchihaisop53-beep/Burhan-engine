#pragma once

#include "rhi/cmd_list.hpp"

namespace burhan::rhi {

class GlDevice;

// Issues the state calls directly. No caching: see the note in cmd_list.hpp.
//
// Constructed through `GlDevice::createCmdList()` so that resource handles can be resolved to GL names.
// The state-only factory (`makeGlCmdList`) leaves the device null and refuses resource binding instead
// of silently drawing nothing.
class GlCmdList final : public CmdList {
public:
    explicit GlCmdList(const burhan::GlApi& gl, GlDevice* device = nullptr)
        : gl_(gl), device_(device) {}

    void setViewport(int x, int y, int width, int height) override;
    void bindFramebuffer(FramebufferHandle framebuffer) override;
    void bindTexture(int unit, TextureHandle texture) override;
    void clear(std::uint32_t flags) override;
    void setClearColor(float red, float green, float blue, float alpha) override;
    void setPipeline(const PipelineState& state) override;
    void bindPipeline(PipelineHandle pipeline) override;
    void setDepthTest(bool enabled) override;
    void setDepthWrite(bool enabled) override;
    void setDepthCompare(CompareOp op) override;
    void setBlendEnabled(bool enabled) override;
    void setBlendFactors(BlendFactor src, BlendFactor dst) override;
    void setCullEnabled(bool enabled) override;
    void setCullMode(CullMode mode) override;
    void setPolygonOffset(bool enabled, float factor, float units) override;
    void setFrontFace(FrontFace face) override;
    void setScissor(bool enabled) override;
    void bindVertexArray(VertexArrayHandle vertexArray) override;
    void bindUniformBuffer(uint32_t binding, BufferHandle buffer, size_t offset, size_t bytes) override;
    void drawIndexed(VertexArrayHandle vertexArray, int indexCount, bool lines) override;
    void endPass() override;

private:
    const burhan::GlApi& gl_;
    GlDevice* device_;
};

// Shared by the command list and by pipeline binding so the two can never drift apart.
void applyGlPipelineState(const burhan::GlApi& gl, const PipelineState& state);

std::unique_ptr<CmdList> makeGlCmdList(const burhan::GlApi& gl);

}  // namespace burhan::rhi
