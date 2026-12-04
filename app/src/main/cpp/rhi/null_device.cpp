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
    caps.hdrColor = true;
    caps.maxSamples = 4;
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
    const TextureSlot* color = desc.color ? textures_.find(desc.color.id) : nullptr;
    if (desc.color && color == nullptr) {
        if (error != nullptr) {
            *error = "framebuffer color texture is stale";
        }
        calls_.push_back("createFramebuffer rejected");
        return FramebufferHandle{0};
    }
    const TextureSlot* depth = desc.depth ? textures_.find(desc.depth.id) : nullptr;
    if (desc.depth && depth == nullptr) {
        if (error != nullptr) {
            *error = "framebuffer depth texture is stale";
        }
        calls_.push_back("createFramebuffer rejected");
        return FramebufferHandle{0};
    }
    // Same rejection as the GL backend: a colour texture is not a depth attachment.
    if (depth != nullptr && !formatInfo(depth->desc.format).depth) {
        if (error != nullptr) {
            *error = "framebuffer depth attachment must be a depth format";
        }
        calls_.push_back("createFramebuffer rejected");
        return FramebufferHandle{0};
    }
    if (color != nullptr && formatInfo(color->desc.format).depth) {
        if (error != nullptr) {
            *error = "framebuffer color attachment must be a color format";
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

std::unique_ptr<CmdList> NullDevice::createCmdList() {
    auto commands = std::make_unique<NullCmdList>();
    lastCmdList_ = commands.get();
    return commands;
}


ShaderHandle NullDevice::createShaderProgram(const ShaderProgramDesc& desc, std::string* error) {
    // A validation backend: it must refuse exactly what a driver would refuse, or a headless test that
    // passes here proves nothing.
    if (desc.vertexSource == nullptr || desc.fragmentSource == nullptr ||
        desc.vertexSource[0] == '\0' || desc.fragmentSource[0] == '\0') {
        if (error != nullptr) {
            *error = "shader source is empty";
        }
        calls_.push_back("createShaderProgram rejected");
        return ShaderHandle{0};
    }
    ShaderSlot slot;
    slot.debugName = desc.debugName != nullptr ? desc.debugName : "";
    const uint32_t id = shaders_.add(slot);
    if (id == 0) {
        if (error != nullptr) {
            *error = "shader table full";
        }
        return ShaderHandle{0};
    }
    ++stats_.creates;
    ++stats_.shaderPrograms;
    calls_.push_back("createShaderProgram " + slot.debugName);
    return ShaderHandle{id};
}

bool NullDevice::destroyShaderProgram(ShaderHandle handle) {
    ShaderSlot slot;
    if (!shaders_.erase(handle.id, &slot)) {
        return false;
    }
    ++stats_.destroys;
    --stats_.shaderPrograms;
    calls_.push_back("destroyShaderProgram " + slot.debugName);
    return true;
}

void NullDevice::bindShaderProgram(ShaderHandle handle) {
    calls_.push_back(shaders_.find(handle.id) == nullptr ? "bindShaderProgram stale"
                                                         : "bindShaderProgram");
}

bool NullDevice::bindUniformBuffer(uint32_t binding, BufferHandle buffer, size_t offset, size_t bytes) {
    const BufferSlot* slot = buffers_.find(buffer.id);
    if (slot == nullptr || offset + bytes > slot->desc.bytes) {
        calls_.push_back("bindUniformBuffer rejected");
        return false;
    }
    calls_.push_back("bindUniformBuffer " + std::to_string(binding));
    return true;
}

bool NullDevice::bindUniformBlock(ShaderHandle shader, const char* blockName, uint32_t binding) {
    if (shaders_.find(shader.id) == nullptr || blockName == nullptr) {
        calls_.push_back("bindUniformBlock rejected");
        return false;
    }
    calls_.push_back("bindUniformBlock " + std::string(blockName) + " -> " + std::to_string(binding));
    return true;
}

bool NullDevice::setUniform(ShaderHandle handle, const char* name, const UniformValue& value) {
    ShaderSlot* slot = shaders_.find(handle.id);
    if (slot == nullptr || name == nullptr) {
        calls_.push_back("setUniform rejected: stale program");
        return false;
    }
    ++slot->uniformSets;
    calls_.push_back("setUniform " + std::string(name) + " (type " +
                     std::to_string(static_cast<int>(value.type)) + ")");
    return true;
}

PipelineHandle NullDevice::createPipeline(const PipelineDesc& desc, std::string* error) {
    if (shaders_.find(desc.shader.id) == nullptr) {
        if (error != nullptr) {
            *error = "pipeline shader is stale";
        }
        calls_.push_back("createPipeline rejected");
        return PipelineHandle{0};
    }
    const uint32_t id = pipelines_.add(PipelineSlot{desc.shader, desc.state});
    if (id == 0) {
        if (error != nullptr) {
            *error = "pipeline table full";
        }
        return PipelineHandle{0};
    }
    ++stats_.creates;
    ++stats_.pipelines;
    calls_.push_back("createPipeline");
    return PipelineHandle{id};
}

bool NullDevice::destroyPipeline(PipelineHandle handle) {
    PipelineSlot slot;
    if (!pipelines_.erase(handle.id, &slot)) {
        return false;
    }
    ++stats_.destroys;
    --stats_.pipelines;
    calls_.push_back("destroyPipeline");
    return true;
}

void NullDevice::bindPipeline(PipelineHandle handle) {
    const PipelineSlot* slot = pipelines_.find(handle.id);
    calls_.push_back(slot == nullptr ? "bindPipeline stale" : "bindPipeline");
}


bool NullDevice::resolveFramebuffer(FramebufferHandle source, FramebufferHandle destination) {
    const FramebufferSlot* src = framebuffers_.find(source.id);
    const FramebufferSlot* dst = framebuffers_.find(destination.id);
    if (src == nullptr || dst == nullptr || src->desc.samples <= 1) {
        calls_.push_back("resolveFramebuffer rejected");
        return false;
    }
    ++stats_.resolves;
    calls_.push_back("resolveFramebuffer");
    return true;
}

}  // namespace rhi
}  // namespace burhan
