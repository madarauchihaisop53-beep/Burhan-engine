#pragma once

#include "rhi/cmd_list.hpp"

namespace burhan::rhi {

// Issues the state calls directly. No caching: see the note in cmd_list.hpp.
class GlCmdList final : public CmdList {
public:
    explicit GlCmdList(const burhan::GlApi& gl) : gl_(gl) {}

    void setViewport(int x, int y, int width, int height) override;
    void clear(std::uint32_t flags) override;
    void setPipeline(const PipelineState& state) override;
    void endPass() override;

private:
    const burhan::GlApi& gl_;
};

}  // namespace burhan::rhi
