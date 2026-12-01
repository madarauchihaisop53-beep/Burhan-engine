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

// Mirrors the depth comparisons any backend can express. `Lequal` is the default for opaque geometry.
enum class CompareOp : std::uint8_t { Never, Less, Equal, Lequal, Greater, Notequal, Gequal, Always };

enum class CullMode : std::uint8_t { None, Front, Back };

// Plain data: comparison is the API, so a backend can skip redundant work when it is allowed to.
struct PipelineState {
    bool depthTest = true;
    bool depthWrite = true;
    CompareOp depthCompare = CompareOp::Less;
    bool blend = false;
    CullMode cull = CullMode::Back;
    bool polygonOffset = false;
    float polygonOffsetFactor = 0.0f;
    float polygonOffsetUnits = 0.0f;

    bool operator==(const PipelineState& other) const;
    bool operator!=(const PipelineState& other) const { return !(*this == other); }
};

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
    virtual void setPipeline(const PipelineState& state) = 0;

    // Restores the state the following pass assumes: polygon offset off, back-face culling, depth
    // writes on. A pass that leaves state behind is the classic source of "the sky is inside out"
    // bugs, so end-of-pass cleanup is part of the contract rather than the caller's memory.
    virtual void endPass() = 0;

    // One draw of `indexCount` indices from a vertex array the device built.
    virtual void drawIndexed(VertexArrayHandle vertexArray, int indexCount, bool lines) = 0;
};

std::unique_ptr<CmdList> makeGlCmdList(const burhan::GlApi& gl);

}  // namespace burhan::rhi
