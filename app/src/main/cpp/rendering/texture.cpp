#include "rendering/texture.hpp"

#include "math/math.hpp"

#include "core/log.hpp"

namespace burhan {

bool GpuTexture::create2D(const GlApi& gl, const ImageData& image, const TextureSampler& sampler, bool srgb,
                          std::string* error) {
    if (!image.valid()) {
        if (error != nullptr) {
            *error = "empty image";
        }
        return false;
    }
    destroy(gl);
    gl.GenTextures(1, &handle_);
    if (handle_ == 0) {
        if (error != nullptr) {
            *error = "glGenTextures failed";
        }
        return false;
    }
    width_ = image.width;
    height_ = image.height;

    gl.BindTexture(gl::kTexture2D, handle_);
    gl.PixelStorei(gl::kUnpackAlignment, 1);
    const gl::Enum format = image.channels == 3 ? gl::kRgb : gl::kRgba;
    const gl::Int internal = srgb ? static_cast<gl::Int>(gl::kSrgb8Alpha8)
                                  : static_cast<gl::Int>(gl::kRgba8);
    gl.TexImage2D(gl::kTexture2D, 0, internal, static_cast<gl::Sizei>(image.width),
                  static_cast<gl::Sizei>(image.height), 0, format, gl::kUnsignedByte, image.pixels.data());

    const gl::Enum wrapS = sampler.repeatU ? gl::kRepeat : gl::kClampToEdge;
    const gl::Enum wrapT = sampler.repeatV ? gl::kRepeat : gl::kClampToEdge;
    gl.TexParameteri(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::Int>(wrapS));
    gl.TexParameteri(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::Int>(wrapT));
    const gl::Enum mag = sampler.linear ? gl::kLinear : gl::kNearest;
    gl.TexParameteri(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::Int>(mag));
    gl::Enum min = mag;
    if (sampler.mipmaps) {
        gl.GenerateMipmap(gl::kTexture2D);
        min = sampler.linear ? gl::kLinearMipmapLinear : gl::kNearest;
    }
    gl.TexParameteri(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::Int>(min));
    gl.BindTexture(gl::kTexture2D, 0);
    return true;
}

bool GpuTexture::createSolid(const GlApi& gl, float r, float g, float b, float a) {
    ImageData image;
    image.width = 1;
    image.height = 1;
    image.channels = 4;
    image.pixels = {
        static_cast<uint8_t>(clampf(r, 0.0f, 1.0f) * 255.0f + 0.5f),
        static_cast<uint8_t>(clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f),
        static_cast<uint8_t>(clampf(b, 0.0f, 1.0f) * 255.0f + 0.5f),
        static_cast<uint8_t>(clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f),
    };
    TextureSampler sampler;
    sampler.repeatU = false;
    sampler.repeatV = false;
    sampler.mipmaps = false;
    return create2D(gl, image, sampler, false, nullptr);
}

void GpuTexture::destroy(const GlApi& gl) {
    if (handle_ != 0) {
        gl.DeleteTextures(1, &handle_);
        handle_ = 0;
    }
    width_ = 0;
    height_ = 0;
}

void GpuTexture::bind(const GlApi& gl, gl::Uint unit) const {
    gl.ActiveTexture(static_cast<gl::Enum>(gl::kTexture0 + unit));
    gl.BindTexture(gl::kTexture2D, handle_);
}

}  // namespace burhan
