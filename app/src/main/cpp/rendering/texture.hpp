// CPU image container and GPU texture object.
// Decoding lives in assets/texture_loader.cpp (stb_image); this file only deals with
// the pixel data contract and GL texture creation/parameterisation.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "rhi/cmd_list.hpp"
#include "rhi/rhi.hpp"

namespace burhan {

struct ImageData {
    int width = 0;
    int height = 0;
    int channels = 4;  // 3 = RGB, 4 = RGBA
    std::vector<uint8_t> pixels;

    bool valid() const { return width > 0 && height > 0 && !pixels.empty(); }
    size_t byteSize() const { return pixels.size(); }
};

struct TextureSampler {
    bool repeatU = true;
    bool repeatV = true;
    bool mipmaps = true;
    bool linear = true;
};

class GpuTexture {
public:
    GpuTexture() = default;
    ~GpuTexture() = default;
    GpuTexture(const GpuTexture&) = delete;
    GpuTexture& operator=(const GpuTexture&) = delete;

    // `srgb` selects GL_SRGB8_ALPHA8 (albedo/emissive) vs GL_RGBA8 (data maps).
    bool create2D(rhi::Device& device, const ImageData& image, const TextureSampler& sampler,
                  bool srgb, std::string* error);
    // 1x1 fallback textures used when a material has no map assigned.
    bool createSolid(rhi::Device& device, float r, float g, float b, float a);
    void destroy();

    void bind(rhi::CmdList& commands, int unit) const;
    bool valid() const { return static_cast<bool>(handle_); }
    rhi::TextureHandle handle() const { return handle_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    rhi::Device* device_ = nullptr;
    rhi::TextureHandle handle_{};
    int width_ = 0;
    int height_ = 0;
};

}  // namespace burhan
