#include "rhi/gl_cmd_list.hpp"

#include "rendering/gl_api.hpp"
#include "rhi/gl_device.hpp"

namespace burhan::rhi {
namespace {

gl::Enum toGlCompare(CompareOp op) {
    switch (op) {
        case CompareOp::Never: return gl::kNever;
        case CompareOp::Less: return gl::kLess;
        case CompareOp::Equal: return gl::kEqual;
        case CompareOp::Lequal: return gl::kLequal;
        case CompareOp::Greater: return gl::kGreater;
        case CompareOp::Notequal: return gl::kNotequal;
        case CompareOp::Gequal: return gl::kGequal;
        case CompareOp::Always: return gl::kAlways;
    }
    return gl::kLess;
}

gl::Enum toGlCull(CullMode mode) {
    return mode == CullMode::Front ? gl::kFront : gl::kBack;
}

gl::Enum toGlBlend(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::Zero: return gl::kZero;
        case BlendFactor::One: return gl::kOne;
        case BlendFactor::SrcAlpha: return gl::kSrcAlpha;
        case BlendFactor::OneMinusSrcAlpha: return gl::kOneMinusSrcAlpha;
    }
    return gl::kOne;
}

}  // namespace

void GlCmdList::setViewport(int x, int y, int width, int height) {
    gl_.Viewport(x, y, width, height);
}

void GlCmdList::clear(std::uint32_t flags) {
    gl::Bitfield bits = 0;
    if ((flags & kClearColor) != 0u) bits |= gl::kColorBufferBit;
    if ((flags & kClearDepth) != 0u) bits |= gl::kDepthBufferBit;
    if ((flags & kClearStencil) != 0u) bits |= gl::kStencilBufferBit;
    if (bits != 0) {
        gl_.Clear(bits);
    }
}

void applyGlPipelineState(const burhan::GlApi& gl, const PipelineState& state) {
    // Order matters: the frame's GL sequence is pinned by a regression test, so this emits the calls
    // the renderer used to make by hand, in the order it made them.
    if (state.depthTest) {
        gl.Enable(gl::kDepthTest);
    } else {
        gl.Disable(gl::kDepthTest);
    }
    gl.DepthMask(state.depthWrite ? 1 : 0);
    gl.DepthFunc(toGlCompare(state.depthCompare));
    if (state.blend) {
        gl.Enable(gl::kBlend);
        // Factors are emitted only when blending is on: a state that leaves blending off says nothing
        // about factors, so the previous pass's factors stay in force — exactly as before factors
        // became part of the state.
        gl.BlendFunc(toGlBlend(state.blendSrc), toGlBlend(state.blendDst));
    } else {
        gl.Disable(gl::kBlend);
    }
    if (state.cull == CullMode::None) {
        gl.Disable(gl::kCullFace);
    } else {
        gl.Enable(gl::kCullFace);
        gl.CullFace(toGlCull(state.cull));
    }
    if (state.polygonOffset) {
        gl.Enable(gl::kPolygonOffsetFill);
        gl.PolygonOffset(state.polygonOffsetFactor, state.polygonOffsetUnits);
    } else {
        gl.Disable(gl::kPolygonOffsetFill);
    }
}

void GlCmdList::setPipeline(const PipelineState& state) { applyGlPipelineState(gl_, state); }

void GlCmdList::bindPipeline(PipelineHandle pipeline) {
    if (device_ == nullptr) {
        return;
    }
    device_->bindPipeline(pipeline);
}

void GlCmdList::endPass() {
    gl_.Disable(gl::kPolygonOffsetFill);
    gl_.CullFace(gl::kBack);
}


void GlCmdList::bindFramebuffer(FramebufferHandle framebuffer) {
    if (device_ == nullptr) {
        return;
    }
    const gl::Handle name = framebuffer ? device_->nativeFramebuffer(framebuffer) : 0;
    gl_.BindFramebuffer(gl::kFramebuffer, name);
}

void GlCmdList::bindTexture(int unit, TextureHandle texture) {
    if (device_ == nullptr) {
        return;
    }
    gl_.ActiveTexture(static_cast<gl::Enum>(gl::kTexture0 + unit));
    gl_.BindTexture(gl::kTexture2D, device_->nativeTexture(texture));
}

void GlCmdList::drawIndexed(VertexArrayHandle vertexArray, int indexCount, bool lines) {
    if (device_ == nullptr || indexCount <= 0) {
        return;
    }
    gl_.BindVertexArray(device_->nativeVertexArray(vertexArray));
    gl_.DrawElements(lines ? gl::kLines : gl::kTriangles, static_cast<gl::Sizei>(indexCount),
                     gl::kUnsignedInt, nullptr);
}

void GlCmdList::bindUniformBuffer(uint32_t binding, BufferHandle buffer, size_t offset, size_t bytes) {
    if (device_ == nullptr) {
        return;
    }
    device_->bindUniformBuffer(binding, buffer, offset, bytes);
}

void GlCmdList::setClearColor(float red, float green, float blue, float alpha) {
    gl_.ClearColor(red, green, blue, alpha);
}

void GlCmdList::setDepthTest(bool enabled) {
    if (enabled) {
        gl_.Enable(gl::kDepthTest);
    } else {
        gl_.Disable(gl::kDepthTest);
    }
}

void GlCmdList::setDepthWrite(bool enabled) { gl_.DepthMask(enabled ? 1 : 0); }

void GlCmdList::setDepthCompare(CompareOp op) { gl_.DepthFunc(toGlCompare(op)); }

void GlCmdList::setBlendEnabled(bool enabled) {
    if (enabled) {
        gl_.Enable(gl::kBlend);
    } else {
        gl_.Disable(gl::kBlend);
    }
}

void GlCmdList::setBlendFactors(BlendFactor src, BlendFactor dst) {
    gl_.BlendFunc(toGlBlend(src), toGlBlend(dst));
}

void GlCmdList::setCullEnabled(bool enabled) {
    if (enabled) {
        gl_.Enable(gl::kCullFace);
    } else {
        gl_.Disable(gl::kCullFace);
    }
}

void GlCmdList::setCullMode(CullMode mode) { gl_.CullFace(toGlCull(mode)); }

void GlCmdList::setPolygonOffset(bool enabled, float factor, float units) {
    if (enabled) {
        gl_.Enable(gl::kPolygonOffsetFill);
        gl_.PolygonOffset(factor, units);
    } else {
        gl_.Disable(gl::kPolygonOffsetFill);
    }
}

void GlCmdList::setFrontFace(FrontFace face) {
    gl_.FrontFace(face == FrontFace::Clockwise ? gl::kCw : gl::kCcw);
}

void GlCmdList::setScissor(bool enabled) {
    if (enabled) {
        gl_.Enable(gl::kScissorTest);
    } else {
        gl_.Disable(gl::kScissorTest);
    }
}

void GlCmdList::bindVertexArray(VertexArrayHandle vertexArray) {
    if (device_ == nullptr) {
        return;
    }
    gl_.BindVertexArray(vertexArray ? device_->nativeVertexArray(vertexArray) : 0);
}

std::unique_ptr<CmdList> makeGlCmdList(const burhan::GlApi& gl) {
    return std::make_unique<GlCmdList>(gl);
}

}  // namespace burhan::rhi
