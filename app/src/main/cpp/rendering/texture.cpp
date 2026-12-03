#include "rendering/texture.hpp"

#include "math/math.hpp"

#include "core/log.hpp"

namespace burhan {

bool GpuTexture::create2D(rhi::Device& device, const ImageData& image, const TextureSampler& sampler,
                          bool srgb, std::string* error) {
    if (!image.valid()) {
        if (error != nullptr) {
            *error = "empty image";
        }
        return false;
    }
    destroy();
    device_ = &device;
    width_ = image.width;
    height_ = image.height;

    // The RHI stores RGBA8 only. A three-channel image is expanded here rather than uploaded as RGB,
    // which would make the driver read past the end of every row.
    std::vector<unsigned char> rgba;
    const void* pixels = image.pixels.data();
    if (image.channels != 4) {
        if (image.channels != 3) {
            if (error != nullptr) {
                *error = "unsupported channel count " + std::to_string(image.channels);
            }
            device_ = nullptr;
            return false;
        }
        rgba.resize(static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4u);
        for (size_t i = 0, o = 0; i + 2 < image.pixels.size(); i += 3, o += 4) {
            rgba[o + 0] = image.pixels[i + 0];
            rgba[o + 1] = image.pixels[i + 1];
            rgba[o + 2] = image.pixels[i + 2];
            rgba[o + 3] = 255;
        }
        pixels = rgba.data();
    }

    rhi::TextureDesc desc;
    desc.extent = rhi::Extent{image.width, image.height};
    desc.format = srgb ? rhi::Format::Rgba8Srgb : rhi::Format::Rgba8Unorm;
    desc.linear = sampler.linear;
    desc.repeat = sampler.repeatU;
    desc.repeatV = sampler.repeatV;
    desc.mipmaps = sampler.mipmaps;
    desc.pixels = pixels;
    handle_ = device.createTexture(desc, error);
    if (!handle_) {
        device_ = nullptr;
        width_ = 0;
        height_ = 0;
        return false;
    }
    return true;
}

bool GpuTexture::createSolid(rhi::Device& device, float r, float g, float b, float a) {
    ImageData image;
    image.width = 1;
    image.height = 1;
    image.channels = 4;
    image.pixels = {static_cast<unsigned char>(r * 255.0f), static_cast<unsigned char>(g * 255.0f),
                    static_cast<unsigned char>(b * 255.0f), static_cast<unsigned char>(a * 255.0f)};
    TextureSampler sampler;
    sampler.linear = false;  // a 1x1 texture is filter-independent; nearest keeps the default cheap
    return create2D(device, image, sampler, false, nullptr);
}

void GpuTexture::destroy() {
    if (device_ != nullptr && handle_) {
        device_->destroyTexture(handle_);
    }
    device_ = nullptr;
    handle_ = {};
    width_ = 0;
    height_ = 0;
}

void GpuTexture::bind(rhi::CmdList& commands, int unit) const { commands.bindTexture(unit, handle_); }

}  // namespace burhan
