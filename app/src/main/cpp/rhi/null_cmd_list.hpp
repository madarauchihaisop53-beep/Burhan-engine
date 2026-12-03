#pragma once

#include <string>
#include <vector>

#include "rhi/cmd_list.hpp"

namespace burhan::rhi {

// Counts instead of drawing. Lets the renderer run headless in tests and lets a capability tier assert
// how much state churn a frame costs without a GPU.
class NullCmdList final : public CmdList {
public:
    struct Stats {
        int viewports = 0;
        int clears = 0;
        int pipelineChanges = 0;
        int framebufferBinds = 0;
        int textureBinds = 0;
        int draws = 0;
        int pipelineBinds = 0;
        int lastTextureUnit = -1;
        int endPasses = 0;
        int clearColors = 0;
        int depthWrites = 0;
        int depthCompares = 0;
        int blendStates = 0;
        int blendFactorChanges = 0;
        int cullModes = 0;
        int polygonOffsets = 0;
        int frontFaces = 0;
        int scissorStates = 0;
        int vertexArrayBinds = 0;
        int uniformBufferBinds = 0;
        std::uint32_t lastClearFlags = 0;
        BlendFactor lastBlendSrc = BlendFactor::SrcAlpha;
        BlendFactor lastBlendDst = BlendFactor::OneMinusSrcAlpha;
        PipelineState lastPipeline;
        bool hasPipeline = false;
    };

    void setViewport(int, int, int, int) override {
        ++stats_.viewports;
        events_.push_back("viewport");
    }
    void clear(std::uint32_t flags) override {
        ++stats_.clears;
        stats_.lastClearFlags = flags;
        events_.push_back("clear:" + std::to_string(flags));
    }
    void setClearColor(float, float, float, float) override {
        ++stats_.clearColors;
        events_.push_back("clearColor");
    }
    void setPipeline(const PipelineState& state) override {
        ++stats_.pipelineChanges;
        stats_.lastPipeline = state;
        stats_.hasPipeline = true;
    }
    void bindFramebuffer(FramebufferHandle) override {
        ++stats_.framebufferBinds;
        events_.push_back("bindFramebuffer");
    }
    void bindTexture(int unit, TextureHandle) override {
        ++stats_.textureBinds;
        stats_.lastTextureUnit = unit;
        events_.push_back("bindTexture:" + std::to_string(unit));
    }
    void drawIndexed(VertexArrayHandle, int indexCount, bool lines) override {
        if (indexCount > 0) {
            ++stats_.draws;
            events_.push_back(std::string(lines ? "draw-lines:" : "draw-triangles:") +
                              std::to_string(indexCount));
        }
    }
    void bindPipeline(PipelineHandle) override {
        ++stats_.pipelineBinds;
        events_.push_back("bindPipeline");
    }
    void setDepthTest(bool enabled) override {
        ++stats_.pipelineChanges;
        events_.push_back(std::string("depthTest:") + (enabled ? "1" : "0"));
    }
    void setDepthWrite(bool enabled) override {
        ++stats_.depthWrites;
        events_.push_back(std::string("depthWrite:") + (enabled ? "1" : "0"));
    }
    void setDepthCompare(CompareOp op) override {
        ++stats_.depthCompares;
        events_.push_back("depthCompare:" + std::to_string(static_cast<int>(op)));
    }
    void setBlendEnabled(bool enabled) override {
        ++stats_.blendStates;
        events_.push_back(std::string("blend:") + (enabled ? "1" : "0"));
    }
    void setBlendFactors(BlendFactor src, BlendFactor dst) override {
        ++stats_.blendFactorChanges;
        stats_.lastBlendSrc = src;
        stats_.lastBlendDst = dst;
        events_.push_back("blendFunc:" + std::to_string(static_cast<int>(src)) + ":" +
                          std::to_string(static_cast<int>(dst)));
    }
    void setCullEnabled(bool enabled) override {
        ++stats_.pipelineChanges;
        events_.push_back(std::string("cull:" + std::string(enabled ? "on" : "off")));
    }
    void setCullMode(CullMode mode) override {
        ++stats_.cullModes;
        events_.push_back("cullMode:" + std::to_string(static_cast<int>(mode)));
    }
    void setPolygonOffset(bool enabled, float, float) override {
        ++stats_.polygonOffsets;
        events_.push_back(std::string("polygonOffset:") + (enabled ? "1" : "0"));
    }
    void setFrontFace(FrontFace face) override {
        ++stats_.frontFaces;
        events_.push_back("frontFace:" + std::to_string(static_cast<int>(face)));
    }
    void setScissor(bool enabled) override {
        ++stats_.scissorStates;
        events_.push_back(std::string("scissor:") + (enabled ? "1" : "0"));
    }
    void bindVertexArray(VertexArrayHandle) override {
        ++stats_.vertexArrayBinds;
        events_.push_back("bindVertexArray");
    }
    void bindUniformBuffer(uint32_t binding, BufferHandle, size_t, size_t) override {
        ++stats_.uniformBufferBinds;
        events_.push_back("bindUniformBuffer:" + std::to_string(binding));
    }
    void endPass() override {
        ++stats_.endPasses;
        events_.push_back("endPass");
    }

    const Stats& stats() const { return stats_; }
    const std::vector<std::string>& events() const { return events_; }
    void reset() {
        stats_ = Stats{};
        events_.clear();
    }

private:
    Stats stats_;
    std::vector<std::string> events_;
};

}  // namespace burhan::rhi
