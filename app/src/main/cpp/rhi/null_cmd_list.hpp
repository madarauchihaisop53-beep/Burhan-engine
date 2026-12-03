#pragma once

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
        std::uint32_t lastClearFlags = 0;
        PipelineState lastPipeline;
        bool hasPipeline = false;
    };

    void setViewport(int, int, int, int) override { ++stats_.viewports; }
    void clear(std::uint32_t flags) override {
        ++stats_.clears;
        stats_.lastClearFlags = flags;
    }
    void setPipeline(const PipelineState& state) override {
        ++stats_.pipelineChanges;
        stats_.lastPipeline = state;
        stats_.hasPipeline = true;
    }
    void bindFramebuffer(FramebufferHandle) override { ++stats_.framebufferBinds; }
    void bindTexture(int unit, TextureHandle) override {
        ++stats_.textureBinds;
        stats_.lastTextureUnit = unit;
    }
    void drawIndexed(VertexArrayHandle, int indexCount, bool) override {
        if (indexCount > 0) {
            ++stats_.draws;
        }
    }
    void bindPipeline(PipelineHandle) override { ++stats_.pipelineBinds; }
    void endPass() override { ++stats_.endPasses; }

    const Stats& stats() const { return stats_; }
    void reset() { stats_ = Stats{}; }

private:
    Stats stats_;
};

}  // namespace burhan::rhi
