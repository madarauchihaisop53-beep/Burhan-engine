#pragma once

// Backend-independent recording of render state.
//
// Why this exists: `Renderer` currently talks to `gl::` directly, so the render passes cannot be
// replayed, measured or run without a GL context. A command list is the smallest honest step away
// from that — the pass states its intent, the backend decides which calls that becomes.
//
// Deliberate non-goal for this packet: no state sorting, no redundant-call elimination. The existing
// regression test pins the exact GL call sequence of a frame, and this layer must reproduce it
// byte-for-byte. Deduplication is a behaviour change and belongs with the render graph (P1), where it
// can be measured instead of assumed.

#include <cstdint>
#include <memory>

#include "rhi/rhi.hpp"

namespace burhan {
struct GlApi;
}

namespace burhan::rhi {

inline constexpr std::uint32_t kClearColor = 1u << 0;
inline constexpr std::uint32_t kClearDepth = 1u << 1;
inline constexpr std::uint32_t kClearStencil = 1u << 2;

class CmdList {
public:
    virtual ~CmdList() = default;

    virtual void setViewport(int x, int y, int width, int height) = 0;
    // Targeting: a null handle means the default framebuffer (the window surface).
    virtual void bindFramebuffer(FramebufferHandle framebuffer) = 0;
    virtual void bindTexture(int unit, TextureHandle texture) = 0;
    virtual void clear(std::uint32_t flags) = 0;
    virtual void setClearColor(float red, float green, float blue, float alpha) = 0;

    // Complete state: the path a pipeline object takes over as passes migrate to it. Passes that
    // must reproduce the exact sequence the renderer has always emitted use the granular setters
    // below, so the migration can be proven call-for-call by renderer_gl_call_sequence_is_stable.
    virtual void setPipeline(const PipelineState& state) = 0;
    virtual void bindPipeline(PipelineHandle pipeline) = 0;

    // Granular state: one GL call each in the current backend, a counter (or nothing) in the null
    // backend. Ordering and redundancy are the caller's responsibility here, deliberately: the
    // existing 40-event regression test is the contract.
    virtual void setDepthTest(bool enabled) = 0;
    virtual void setDepthWrite(bool enabled) = 0;
    virtual void setDepthCompare(CompareOp op) = 0;
    virtual void setBlendEnabled(bool enabled) = 0;
    virtual void setBlendFactors(BlendFactor src, BlendFactor dst) = 0;
    virtual void setCullEnabled(bool enabled) = 0;
    virtual void setCullMode(CullMode mode) = 0;
    virtual void setPolygonOffset(bool enabled, float factor, float units) = 0;
    virtual void setFrontFace(FrontFace face) = 0;
    virtual void setScissor(bool enabled) = 0;
    // A null handle unbinds the current vertex array (the backend's default input state).
    virtual void bindVertexArray(VertexArrayHandle vertexArray) = 0;
    // Binds a uniform buffer range to a block binding point for subsequent draws.
    virtual void bindUniformBuffer(uint32_t binding, BufferHandle buffer, size_t offset, size_t bytes) = 0;

    // Restores the state the following pass assumes: polygon offset off, back-face culling, depth
    // writes on. A pass that leaves state behind is the classic source of "the sky is inside out"
    // bugs, so end-of-pass cleanup is part of the contract rather than the caller's memory.
    virtual void endPass() = 0;

    // One draw of `indexCount` indices from a vertex array the device built.
    virtual void drawIndexed(VertexArrayHandle vertexArray, int indexCount, bool lines) = 0;
};

std::unique_ptr<CmdList> makeGlCmdList(const burhan::GlApi& gl);

}  // namespace burhan::rhi
