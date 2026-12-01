#include "rhi/rhi.hpp"

#include <algorithm>

namespace burhan {
namespace rhi {
namespace {

// The table is the single source of truth for "can this backend represent this format". Rgba16f is
// listed but unavailable: GL_RGBA16F has no constant in the engine yet, and the HDR target is P1
// work. Claiming it here would be the kind of label-without-implementation the project forbids.
const FormatInfo kFormats[] = {
    {"Rgba8Unorm", true, false, false, 4, gl::kRgba8, gl::kRgba, gl::kUnsignedByte, ""},
    {"Rgba8Srgb", true, false, true, 4, gl::kSrgb8Alpha8, gl::kRgba, gl::kUnsignedByte, ""},
    {"Depth16", true, true, false, 2, gl::kDepthComponent16, gl::kDepthComponent, gl::kUnsignedShort, ""},
    {"Depth24", true, true, false, 4, gl::kDepthComponent24, gl::kDepthComponent, gl::kUnsignedInt, ""},
    {"Depth32f", true, true, false, 4, gl::kDepthComponent32F, gl::kDepthComponent, gl::kFloat, ""},
    {"Rgba16f", false, false, false, 8, 0, 0, 0,
     "half-float colour targets land with the P1 HDR pipeline (GL_RGBA16F is not declared yet)"},
};
static_assert(sizeof(kFormats) / sizeof(kFormats[0]) == static_cast<size_t>(Format::Count),
              "format table and Format enum are out of sync");

int mipCount(int width, int height) {
    int levels = 1;
    int size = std::max(width, height);
    while (size > 1) {
        size /= 2;
        ++levels;
    }
    return levels;
}

}  // namespace

const FormatInfo& formatInfo(Format format) {
    const size_t index = static_cast<size_t>(format);
    if (index >= static_cast<size_t>(Format::Count)) {
        return kFormats[0];
    }
    return kFormats[index];
}

const char* formatName(Format format) { return formatInfo(format).name; }

uint64_t textureByteSize(const TextureDesc& desc) {
    const FormatInfo& info = formatInfo(desc.format);
    const int bytesPerPixel = info.bytesPerPixel > 0 ? info.bytesPerPixel : 4;
    const uint64_t base = static_cast<uint64_t>(std::max(desc.extent.width, 0)) *
                          static_cast<uint64_t>(std::max(desc.extent.height, 0)) *
                          static_cast<uint64_t>(bytesPerPixel);
    if (desc.mipLevels <= 1) {
        return base;
    }
    // Full mip chain: 4/3 of the base for a chain that reaches 1x1.
    return base + base / 3;
}

bool validateTextureDesc(const TextureDesc& desc, const Capabilities& caps, std::string* error) {
    const auto reject = [error](const std::string& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };
    const FormatInfo& info = formatInfo(desc.format);
    if (!info.available) {
        return reject(std::string("format ") + info.name + " is not available: " + info.unavailableReason);
    }
    if (desc.extent.width <= 0 || desc.extent.height <= 0) {
        return reject("texture extent must be positive");
    }
    if (caps.maxTextureSize > 0 &&
        (desc.extent.width > caps.maxTextureSize || desc.extent.height > caps.maxTextureSize)) {
        return reject("texture exceeds device max size (" + std::to_string(caps.maxTextureSize) + ")");
    }
    if (desc.mipLevels < 1) {
        return reject("mipLevels must be >= 1");
    }
    if (desc.mipLevels > mipCount(desc.extent.width, desc.extent.height)) {
        return reject("mipLevels exceeds the chain for this extent");
    }
    if (info.depth && desc.pixels != nullptr) {
        return reject("depth targets are not uploaded from CPU data");
    }
    return true;
}

bool validateBufferDesc(const BufferDesc& desc, std::string* error) {
    if (desc.bytes == 0) {
        if (error != nullptr) {
            *error = "buffer size must be > 0";
        }
        return false;
    }
    if (desc.data != nullptr && desc.bytes > (size_t{1} << 30)) {
        if (error != nullptr) {
            *error = "buffer exceeds 1 GiB; split it";
        }
        return false;
    }
    return true;
}

}  // namespace rhi
}  // namespace burhan

namespace burhan {
namespace rhi {

bool validateFramebufferDesc(const FramebufferDesc& desc, std::string* error) {
    if (!desc.depth) {
        if (error != nullptr) {
            *error = "framebuffer needs a depth texture";
        }
        return false;
    }
    if (desc.extent.width <= 0 || desc.extent.height <= 0) {
        if (error != nullptr) {
            *error = "framebuffer extent must be positive";
        }
        return false;
    }
    return true;
}

}  // namespace rhi
}  // namespace burhan
