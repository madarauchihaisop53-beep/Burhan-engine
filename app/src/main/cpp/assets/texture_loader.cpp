#include "assets/texture_loader.hpp"

#define STB_IMAGE_IMPLEMENTATION
#ifndef STBI_NO_STDIO
#define STBI_NO_STDIO
#endif
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#include <stb/stb_image.h>

#include <algorithm>

namespace burhan {

Expected<ImageData> TextureLoader::decodeFromMemory(const uint8_t* data, size_t size) {
    if (data == nullptr || size == 0) {
        return Expected<ImageData>::failure("empty image buffer");
    }
    int width = 0;
    int height = 0;
    int channels = 0;
    // Force RGBA so the GL upload path never has to deal with odd channel counts.
    stbi_uc* pixels = stbi_load_from_memory(data, static_cast<int>(size), &width, &height, &channels, 4);
    if (pixels == nullptr) {
        const char* reason = stbi_failure_reason();
        return Expected<ImageData>::failure(std::string("image decode failed: ") + (reason ? reason : "unknown"));
    }
    ImageData image;
    image.width = width;
    image.height = height;
    image.channels = 4;
    image.pixels.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    stbi_image_free(pixels);
    return image;
}

bool TextureLoader::isSupportedExtension(const std::string& extension) {
    std::string ext = extension;
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "tga";
}

ImageData TextureLoader::makeCheckerboard(int size) {
    ImageData image;
    image.width = size;
    image.height = size;
    image.channels = 4;
    image.pixels.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
    const int cell = std::max(1, size / 8);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const bool dark = ((x / cell) + (y / cell)) % 2 == 0;
            const uint8_t value = dark ? 40 : 190;
            const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
            image.pixels[offset + 0] = value;
            image.pixels[offset + 1] = static_cast<uint8_t>(dark ? 40 : 60);
            image.pixels[offset + 2] = static_cast<uint8_t>(dark ? 90 : 190);
            image.pixels[offset + 3] = 255;
        }
    }
    return image;
}

}  // namespace burhan
