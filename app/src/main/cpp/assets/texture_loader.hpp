// Image decoding (PNG / JPEG / TGA / BMP via stb_image) into engine ImageData.
// stb_image is vendored under third_party/stb (public domain / MIT) and compiled
// once, inside texture_loader.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/result.hpp"
#include "rendering/texture.hpp"

namespace burhan {

class TextureLoader {
public:
    // Decodes any format stb_image understands. Result is always RGBA8 or RGB8.
    static Expected<ImageData> decodeFromMemory(const uint8_t* data, size_t size);
    static Expected<ImageData> decodeFromMemory(const std::vector<uint8_t>& bytes) {
        return decodeFromMemory(bytes.data(), bytes.size());
    }
    static bool isSupportedExtension(const std::string& extension);

    // 2x2 checkerboard used as the "missing texture" placeholder in the viewport.
    static ImageData makeCheckerboard(int size = 64);
};

}  // namespace burhan
