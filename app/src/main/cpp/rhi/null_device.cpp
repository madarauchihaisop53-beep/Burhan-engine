#include "rhi/null_device.hpp"

#include "rhi/null_cmd_list.hpp"

#include <utility>

namespace burhan {
namespace rhi {

Capabilities NullDevice::defaultCapabilities() {
    Capabilities caps;
    caps.renderer = "NullRenderer";
    caps.vendor = "burhan";
    caps.version = "1.0";
    caps.maxTextureSize = 4096;
    caps.maxTextureUnits = 16;
    caps.depthTextures = true;
    caps.instancing = true;
    return caps;
}

NullDevice::NullDevice(Capabilities caps) : capabilities_(std::move(caps)) {}

TextureHandle NullDevice::createTexture(const TextureDesc& desc, std::string* error) {
    if (!validateTextureDesc(desc, capabilities_, error)) {
        calls_.push_back("createTexture rejected: " + (error != nullptr ? *error : std::string()));
        return TextureHandle{0};
    }
    const uint32_t id = textures_.add(TextureSlot{desc});
    if (id == 0) {
        if (error != nullptr) {
            *error = "texture table full";
        }
        return TextureHandle{0};
    }
    ++stats_.creates;
    ++stats_.textures;
    const uint64_t bytes = textureByteSize(desc);
    stats_.textureBytes += bytes;
    if (desc.pixels != nullptr) {
        // Same accounting rule as the GL backend: uploading at creation is an upload.
        ++stats_.uploads;
        stats_.uploadBytes += bytes;
    }
    calls_.push_back("createTexture " + std::string(formatName(desc.format)) + " " +
                     std::to_string(desc.extent.width) + "x" + std::to_string(desc.extent.height));
    return TextureHandle{id};
}

bool NullDevice::destroyTexture(TextureHandle handle) {
    TextureSlot slot;
    if (!textures_.erase(handle.id, &slot)) {
        return false;
    }
    ++stats_.destroys;
    --stats_.textures;
    const uint64_t bytes = textureByteSize(slot.desc);
    stats_.textureBytes = stats_.textureBytes > bytes ? stats_.textureBytes - bytes : 0;
    calls_.push_back("destroyTexture");
    return true;
}

BufferHandle NullDevice::createBuffer(const BufferDesc& desc, std::string* error) {
    if (!validateBufferDesc(desc, error)) {
        return BufferHandle{0};
    }
    BufferSlot slot;
    slot.desc = desc;
    slot.bytes = desc.bytes;
    const uint32_t id = buffers_.add(slot);
    if (id == 0) {
        if (error != nullptr) {
            *error = "buffer table full";
        }
        return BufferHandle{0};
    }
    ++stats_.creates;
    ++stats_.buffers;
    stats_.bufferBytes += desc.bytes;
    if (desc.data != nullptr) {
        ++stats_.uploads;
        stats_.uploadBytes += desc.bytes;
    }
    calls_.push_back("createBuffer " + std::to_string(desc.bytes) + " bytes");
    return BufferHandle{id};
}

bool NullDevice::updateBuffer(BufferHandle handle, size_t offset, const void* data, size_t bytes) {
    BufferSlot* slot = buffers_.find(handle.id);
    if (slot == nullptr || data == nullptr || bytes == 0 || offset + bytes > slot->desc.bytes) {
        return false;
    }
    ++stats_.uploads;
    stats_.uploadBytes += bytes;
    calls_.push_back("updateBuffer " + std::to_string(bytes) + " bytes at " + std::to_string(offset));
    return true;
}

bool NullDevice::destroyBuffer(BufferHandle handle) {
    BufferSlot slot;
    if (!buffers_.erase(handle.id, &slot)) {
        return false;
    }
    ++stats_.destroys;
    --stats_.buffers;
    stats_.bufferBytes = stats_.bufferBytes > slot.bytes ? stats_.bufferBytes - slot.bytes : 0;
    calls_.push_back("destroyBuffer");
    return true;
}

const TextureDesc* NullDevice::textureDesc(TextureHandle handle) const {
    const TextureSlot* slot = textures_.find(handle.id);
    return slot == nullptr ? nullptr : &slot->desc;
}


FramebufferHandle NullDevice::createFramebuffer(const FramebufferDesc& desc, std::string* error) {
    if (!validateFramebufferDesc(desc, error)) {
        calls_.push_back("createFramebuffer rejected");
        return FramebufferHandle{0};
    }
    const TextureSlot* depth = textures_.find(desc.depth.id);
    if (depth == nullptr) {
        if (error != nullptr) {
            *error = "framebuffer depth texture is stale";
        }
        calls_.push_back("createFramebuffer rejected");
        return FramebufferHandle{0};
    }
    // Same rejection as the GL backend: a colour texture is not a depth attachment.
    if (!formatInfo(depth->desc.format).depth) {
        if (error != nullptr) {
            *error = "framebuffer depth attachment must be a depth format";
        }
        calls_.push_back("createFramebuffer rejected");
        return FramebufferHandle{0};
    }
    const uint32_t id = framebuffers_.add(FramebufferSlot{desc});
    if (id == 0) {
        if (error != nullptr) {
            *error = "framebuffer table full";
        }
        return FramebufferHandle{0};
    }
    ++stats_.creates;
    ++stats_.framebuffers;
    calls_.push_back("createFramebuffer " + std::to_string(desc.extent.width) + "x" +
                     std::to_string(desc.extent.height));
    return FramebufferHandle{id};
}

bool NullDevice::destroyFramebuffer(FramebufferHandle handle) {
    FramebufferSlot slot;
    if (!framebuffers_.erase(handle.id, &slot)) {
        return false;
    }
    ++stats_.destroys;
    --stats_.framebuffers;
    calls_.push_back("destroyFramebuffer");
    return true;
}

VertexArrayHandle NullDevice::createVertexArray(const VertexArrayDesc& desc, std::string* error) {
    if (buffers_.find(desc.vertexBuffer.id) == nullptr || buffers_.find(desc.indexBuffer.id) == nullptr) {
        if (error != nullptr) {
            *error = "vertex array buffer is stale";
        }
        calls_.push_back("createVertexArray rejected");
        return VertexArrayHandle{0};
    }
    if (desc.attributeCount <= 0 || desc.attributeCount > VertexArrayDesc::kMaxAttributes ||
        desc.stride == 0) {
        if (error != nullptr) {
            *error = "vertex array needs at least one attribute and a stride";
        }
        calls_.push_back("createVertexArray rejected");
        return VertexArrayHandle{0};
    }
    const uint32_t id = vertexArrays_.add(VertexArraySlot{desc});
    if (id == 0) {
        if (error != nullptr) {
            *error = "vertex array table full";
        }
        return VertexArrayHandle{0};
    }
    ++stats_.creates;
    ++stats_.vertexArrays;
    calls_.push_back("createVertexArray " + std::to_string(desc.attributeCount) + " attributes");
    return VertexArrayHandle{id};
}

bool NullDevice::destroyVertexArray(VertexArrayHandle handle) {
    VertexArraySlot slot;
    if (!vertexArrays_.erase(handle.id, &slot)) {
        return false;
    }
    ++stats_.destroys;
    --stats_.vertexArrays;
    calls_.push_back("destroyVertexArray");
    return true;
}

std::unique_ptr<CmdList> NullDevice::createCmdList() { return std::make_unique<NullCmdList>(); }

}  // namespace rhi
}  // namespace burhan
