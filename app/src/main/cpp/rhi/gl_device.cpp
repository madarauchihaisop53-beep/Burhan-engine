#include "rhi/gl_device.hpp"

#include <algorithm>
#include <memory>

#include "core/log.hpp"
#include "rhi/gl_cmd_list.hpp"

#include <vector>

namespace burhan {
namespace rhi {
namespace {
constexpr const char* kTag = "rhi.gl";

const char* toString(const gl::Ubyte* value) {
    return value == nullptr ? "" : reinterpret_cast<const char*>(value);
}
}  // namespace

GlDevice::GlDevice(GlApi* gl) : gl_(gl) {}

GlDevice::~GlDevice() { releaseAll(); }

bool GlDevice::initialize(std::string* error) {
    if (gl_ == nullptr) {
        if (error != nullptr) {
            *error = "GL table is null";
        }
        return false;
    }
    // Single-init contract. A second call used to rebuild the timer backend underneath a live
    // GpuFrameTimer (use-after-free on the next timer shutdown). Refusing here, before any GL call,
    // leaves the device and its timer exactly as they were. Callers create a new device instead.
    if (initialized_) {
        if (error != nullptr) {
            *error = "rhi device already initialized (single-init contract: create a new GlDevice)";
        }
        return false;
    }
    // Entry-point completeness is a GL concept, so it lives in the GL backend rather than in the
    // renderer (the renderer must be constructible over any backend). A missing function is a hard
    // failure naming the first absent symbol, not a null-pointer crash three frames later.
    if (!gl_->complete()) {
        int missingCount = 0;
        const char* firstMissing = nullptr;
        gl_->missing(&missingCount, &firstMissing);
        if (error != nullptr) {
            *error = "OpenGL ES entry points missing (" + std::to_string(missingCount) +
                     ", first: " + (firstMissing != nullptr ? firstMissing : "?") + ")";
        }
        return false;
    }
    const struct {
        const char* name;
        const void* pointer;
    } required[] = {
        {"GenTextures", reinterpret_cast<const void*>(gl_->GenTextures)},
        {"BindTexture", reinterpret_cast<const void*>(gl_->BindTexture)},
        {"TexImage2D", reinterpret_cast<const void*>(gl_->TexImage2D)},
        {"TexParameteri", reinterpret_cast<const void*>(gl_->TexParameteri)},
        {"DeleteTextures", reinterpret_cast<const void*>(gl_->DeleteTextures)},
        {"GenBuffers", reinterpret_cast<const void*>(gl_->GenBuffers)},
        {"BindBuffer", reinterpret_cast<const void*>(gl_->BindBuffer)},
        {"BufferData", reinterpret_cast<const void*>(gl_->BufferData)},
        {"GetString", reinterpret_cast<const void*>(gl_->GetString)},
        {"GetIntegerv", reinterpret_cast<const void*>(gl_->GetIntegerv)},
    };
    for (const auto& entry : required) {
        if (entry.pointer == nullptr) {
            if (error != nullptr) {
                *error = std::string("missing GL entry point: ") + entry.name;
            }
            return false;
        }
    }
    queryCapabilities();
    // Optional: a device without GPU timing still starts. initGpuTiming() records why it is off.
    initGpuTiming();
    initialized_ = true;
    BURHAN_INFO(kTag, "device ready on " << capabilities_.renderer << " (max texture "
                                         << capabilities_.maxTextureSize << ")");
    return true;
}

void GlDevice::queryCapabilities() {
    capabilities_.renderer = toString(gl_->GetString(gl::kRenderer));
    capabilities_.vendor = toString(gl_->GetString(gl::kVendor));
    capabilities_.version = toString(gl_->GetString(gl::kVersion));
    int value = 0;
    gl_->GetIntegerv(gl::kMaxTextureSize, &value);
    capabilities_.maxTextureSize = value;
    value = 0;
    gl_->GetIntegerv(gl::kMaxTextureImageUnits, &value);
    capabilities_.maxTextureUnits = value;
    // GL ES 3.0 core supports sampling depth textures and instanced draws. These are recorded from
    // the spec level we target, not probed per vendor quirk; the tier table in P1 refines this.
    capabilities_.depthTextures = true;
    capabilities_.instancing = true;
    // Optimistic: the framebuffer completeness check is the real gate, and the renderer falls back
    // to LDR when a device refuses RGBA16F attachments.
    capabilities_.hdrColor = true;
    value = 0;
    gl_->GetIntegerv(gl::kMaxSamples, &value);
    capabilities_.maxSamples = value;
}

// Adapter from the backend-neutral timer port to the optional GL timer table. Every call goes
// through GlApi; the only GL calls are the ones in the extension spec.
class GlDevice::GlTimerBackend final : public rhi::GpuQueryBackend {
public:
    explicit GlTimerBackend(GlApi* gl) : gl_(gl) {}

    bool createQuery(uint32_t* id) override {
        gl::Uint name = 0;
        gl_->timerQuery.GenQueries(1, &name);
        *id = name;
        return name != 0;
    }
    void destroyQuery(uint32_t id) override {
        const gl::Uint name = id;
        if (name != 0) {
            gl_->timerQuery.DeleteQueries(1, &name);
        }
    }
    void beginElapsed(uint32_t id) override { gl_->timerQuery.BeginQuery(gl::kTimeElapsedExt, id); }
    void endElapsed() override { gl_->timerQuery.EndQuery(gl::kTimeElapsedExt); }
    bool resultAvailable(uint32_t id) override {
        gl::Int available = 0;
        gl_->timerQuery.GetQueryObjectiv(id, gl::kQueryResultAvailableExt, &available);
        return available != 0;
    }
    uint64_t result(uint32_t id) override {
        uint64_t nanoseconds = 0;
        gl_->timerQuery.GetQueryObjectui64v(id, gl::kQueryResultExt, &nanoseconds);
        return nanoseconds;
    }
    // GPU_DISJOINT_EXT is read-and-clear through GetIntegerv (spec, section 5.3).
    bool takeDisjoint() override {
        gl::Int disjoint = 0;
        gl_->GetIntegerv(gl::kGpuDisjointExt, &disjoint);
        return disjoint != 0;
    }

private:
    GlApi* gl_;
};

// Capability probe for GL_EXT_disjoint_timer_query. Each step can fail independently and leaves
// timing off with the specific reason recorded in timer_.capability().reason:
//   1. the extension token is advertised by GetString(GL_EXTENSIONS) (exact token match);
//   2. every optional entry point resolved (BURHAN_GL_TIMER_QUERY_FUNCTION_LIST);
//   3. TIME_ELAPSED reports a non-zero QUERY_COUNTER_BITS (zero means no usable timing);
//   4. the ring's query objects can be created.
// None of these steps touches the required table, so a failure never blocks startup.
void GlDevice::initGpuTiming() {
    // The timer must stop using its backend before the backend is replaced or released. Every path
    // below starts from "no timer, no backend", including a probe that runs after a failed attempt.
    timer_.shutdown();
    timerBackend_.reset();
    const std::string extensions = toString(gl_->GetString(gl::kExtensions));
    if (!rhi::hasExtensionToken(extensions, "GL_EXT_disjoint_timer_query")) {
        timer_.markUnsupported("GL_EXT_disjoint_timer_query not advertised");
        capabilities_.gpuTiming = false;
        return;
    }
    if (!gl_->timerQuery.complete()) {
        timer_.markUnsupported("GL_EXT_disjoint_timer_query entry points missing");
        capabilities_.gpuTiming = false;
        return;
    }
    gl::Int counterBits = 0;
    gl_->timerQuery.GetQueryiv(gl::kTimeElapsedExt, gl::kQueryCounterBitsExt, &counterBits);
    if (counterBits <= 0) {
        timer_.markUnsupported("TIME_ELAPSED reports zero query counter bits");
        capabilities_.gpuTiming = false;
        return;
    }
    timerBackend_ = std::make_unique<GlTimerBackend>(gl_);
    if (!timer_.initialize(timerBackend_.get(), rhi::kGpuTimerSlots, "EXT_disjoint_timer_query")) {
        const std::string reason = timer_.capability().reason;
        timerBackend_.reset();
        timer_.markUnsupported(reason.empty() ? "query object creation failed" : reason.c_str());
        capabilities_.gpuTiming = false;
        return;
    }
    capabilities_.gpuTiming = true;
    BURHAN_INFO(kTag, "GPU frame timing on (EXT_disjoint_timer_query, " << counterBits
                                                                         << " counter bits)");
}

gl::Enum GlDevice::bufferTarget(BufferUsage usage) {
    return usage == BufferUsage::Index ? gl::kElementArrayBuffer : gl::kArrayBuffer;
}

TextureHandle GlDevice::createTexture(const TextureDesc& desc, std::string* error) {
    if (!initialized_) {
        if (error != nullptr) {
            *error = "device not initialized";
        }
        return TextureHandle{0};
    }
    if (!validateTextureDesc(desc, capabilities_, error)) {
        return TextureHandle{0};
    }
    const FormatInfo& info = formatInfo(desc.format);
    gl::Handle name = 0;
    gl_->GenTextures(1, &name);
    if (name == 0) {
        if (error != nullptr) {
            *error = "glGenTextures returned 0";
        }
        return TextureHandle{0};
    }
    gl_->BindTexture(gl::kTexture2D, name);
    gl_->TexImage2D(gl::kTexture2D, 0, static_cast<gl::Int>(info.internalFormat), desc.extent.width,
                    desc.extent.height, 0, info.pixelFormat, info.pixelType, desc.pixels);
    const gl::Int filter = desc.linear ? gl::kLinear : gl::kNearest;
    const gl::Int wrap = desc.repeat ? gl::kRepeat : gl::kClampToEdge;
    gl_->TexParameteri(gl::kTexture2D, gl::kTextureMinFilter, filter);
    gl_->TexParameteri(gl::kTexture2D, gl::kTextureMagFilter, filter);
    gl_->TexParameteri(gl::kTexture2D, gl::kTextureWrapS, wrap);
    gl_->TexParameteri(gl::kTexture2D, gl::kTextureWrapT,
                       desc.repeatV ? gl::kRepeat : gl::kClampToEdge);
    if (desc.compareRefToTexture) {
        // Without compare mode a depth texture cannot be sampled through `sampler2DShadow` at all.
        gl_->TexParameteri(gl::kTexture2D, gl::kTextureCompareMode,
                           static_cast<gl::Int>(gl::kCompareRefToTexture));
        gl_->TexParameteri(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::Int>(gl::kLequal));
    }
    if (desc.mipmaps) {
        gl_->GenerateMipmap(gl::kTexture2D);
        gl_->TexParameteri(gl::kTexture2D, gl::kTextureMinFilter,
                           desc.linear ? gl::kLinearMipmapLinear : gl::kNearest);
    }
    // Mip levels beyond 0 are allocated by the P1 sampler work; requesting them here would report a
    // capability the device does not use yet.
    const uint32_t id = textures_.add(TextureSlot{name, desc});
    if (id == 0) {
        gl_->DeleteTextures(1, &name);
        if (error != nullptr) {
            *error = "texture table full";
        }
        return TextureHandle{0};
    }
    ++stats_.creates;
    ++stats_.textures;
    stats_.textureBytes += textureByteSize(desc);
    if (desc.pixels != nullptr) {
        ++stats_.uploads;
        stats_.uploadBytes += textureByteSize(desc);
    }
    return TextureHandle{id};
}

bool GlDevice::destroyTexture(TextureHandle handle) {
    TextureSlot slot;
    if (!textures_.erase(handle.id, &slot)) {
        return false;
    }
    gl_->DeleteTextures(1, &slot.glHandle);
    ++stats_.destroys;
    --stats_.textures;
    const uint64_t bytes = textureByteSize(slot.desc);
    stats_.textureBytes = stats_.textureBytes > bytes ? stats_.textureBytes - bytes : 0;
    return true;
}

BufferHandle GlDevice::createBuffer(const BufferDesc& desc, std::string* error) {
    if (!initialized_) {
        if (error != nullptr) {
            *error = "device not initialized";
        }
        return BufferHandle{0};
    }
    if (!validateBufferDesc(desc, error)) {
        return BufferHandle{0};
    }
    const gl::Enum target = bufferTarget(desc.usage);
    gl::Handle name = 0;
    gl_->GenBuffers(1, &name);
    if (name == 0) {
        if (error != nullptr) {
            *error = "glGenBuffers returned 0";
        }
        return BufferHandle{0};
    }
    gl_->BindBuffer(target, name);
    gl_->BufferData(target, static_cast<gl::Uintptr>(desc.bytes), desc.data,
                    desc.dynamic ? gl::kDynamicDraw : gl::kStaticDraw);
    const uint32_t id = buffers_.add(BufferSlot{name, desc, target});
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
    return BufferHandle{id};
}

bool GlDevice::updateBuffer(BufferHandle handle, size_t offset, const void* data, size_t bytes) {
    BufferSlot* slot = buffers_.find(handle.id);
    if (slot == nullptr || data == nullptr || bytes == 0 || offset + bytes > slot->desc.bytes) {
        return false;
    }
    gl_->BindBuffer(slot->target, slot->glHandle);
    gl_->BufferSubData(slot->target, static_cast<intptr_t>(offset), static_cast<gl::Uintptr>(bytes), data);
    ++stats_.uploads;
    stats_.uploadBytes += bytes;
    return true;
}

bool GlDevice::destroyBuffer(BufferHandle handle) {
    BufferSlot slot;
    if (!buffers_.erase(handle.id, &slot)) {
        return false;
    }
    gl_->DeleteBuffers(1, &slot.glHandle);
    ++stats_.destroys;
    --stats_.buffers;
    stats_.bufferBytes = stats_.bufferBytes > slot.desc.bytes ? stats_.bufferBytes - slot.desc.bytes : 0;
    return true;
}

void GlDevice::waitIdle() {
    if (gl_ != nullptr && gl_->Finish != nullptr) {
        gl_->Finish();
    }
}

gl::Handle GlDevice::nativeTexture(TextureHandle handle) const {
    const TextureSlot* slot = textures_.find(handle.id);
    return slot == nullptr ? 0 : slot->glHandle;
}

gl::Handle GlDevice::nativeBuffer(BufferHandle handle) const {
    const BufferSlot* slot = buffers_.find(handle.id);
    return slot == nullptr ? 0 : slot->glHandle;
}

void GlDevice::releaseAll() {
    if (gl_ == nullptr) {
        return;
    }
    // Before the textures and buffers: ends an open timer query and deletes the query objects. The
    // timer is shut down before its backend is released, so it never holds a dangling backend.
    timer_.shutdown();
    timerBackend_.reset();
    // Collect first: erase() mutates the table we would otherwise be walking.
    for (uint32_t id : textures_.liveIds()) {
        const TextureSlot* slot = textures_.find(id);
        if (slot == nullptr) {
            continue;
        }
        gl::Handle name = slot->glHandle;
        gl_->DeleteTextures(1, &name);
        textures_.erase(id, nullptr);
    }
    for (uint32_t id : buffers_.liveIds()) {
        const BufferSlot* slot = buffers_.find(id);
        if (slot == nullptr) {
            continue;
        }
        gl::Handle name = slot->glHandle;
        gl_->DeleteBuffers(1, &name);
        buffers_.erase(id, nullptr);
    }
    for (uint32_t id : vertexArrays_.liveIds()) {
        const VertexArraySlot* slot = vertexArrays_.find(id);
        if (slot == nullptr) {
            continue;
        }
        gl::Handle name = slot->glHandle;
        gl_->DeleteVertexArrays(1, &name);
        vertexArrays_.erase(id, nullptr);
    }
    for (uint32_t id : framebuffers_.liveIds()) {
        const FramebufferSlot* slot = framebuffers_.find(id);
        if (slot == nullptr) {
            continue;
        }
        gl::Handle name = slot->glHandle;
        gl_->DeleteFramebuffers(1, &name);
        framebuffers_.erase(id, nullptr);
    }
    for (uint32_t id : pipelines_.liveIds()) {
        pipelines_.erase(id, nullptr);
    }
    for (uint32_t id : shaders_.liveIds()) {
        const ShaderSlot* slot = shaders_.find(id);
        if (slot == nullptr) {
            continue;
        }
        gl::Handle name = slot->glHandle;
        if (name != 0) {
            gl_->DeleteProgram(name);
        }
        shaders_.erase(id, nullptr);
    }
    stats_ = DeviceStats{};
    initialized_ = false;
}


FramebufferHandle GlDevice::createFramebuffer(const FramebufferDesc& desc, std::string* error) {
    if (!initialized_) {
        if (error != nullptr) {
            *error = "device not initialized";
        }
        return FramebufferHandle{0};
    }
    if (!validateFramebufferDesc(desc, error)) {
        return FramebufferHandle{0};
    }
    const TextureSlot* color = desc.color ? textures_.find(desc.color.id) : nullptr;
    if (desc.color && color == nullptr) {
        if (error != nullptr) {
            *error = "framebuffer color texture is stale";
        }
        return FramebufferHandle{0};
    }
    const TextureSlot* depth = desc.depth ? textures_.find(desc.depth.id) : nullptr;
    if (desc.depth && depth == nullptr) {
        if (error != nullptr) {
            *error = "framebuffer depth texture is stale";
        }
        return FramebufferHandle{0};
    }
    if (depth != nullptr && !formatInfo(depth->desc.format).depth) {
        if (error != nullptr) {
            *error = "framebuffer depth attachment must be a depth format";
        }
        return FramebufferHandle{0};
    }
    if (color != nullptr && formatInfo(color->desc.format).depth) {
        if (error != nullptr) {
            *error = "framebuffer color attachment must be a color format";
        }
        return FramebufferHandle{0};
    }
    gl::Handle name = 0;
    gl_->GenFramebuffers(1, &name);
    if (name == 0) {
        if (error != nullptr) {
            *error = "glGenFramebuffers returned 0";
        }
        return FramebufferHandle{0};
    }
    gl_->BindFramebuffer(gl::kFramebuffer, name);
    FramebufferSlot slot;
    slot.glHandle = name;
    slot.desc = desc;
    const int samples = std::max(1, desc.samples);
    if (samples > 1) {
        // Multisampled textures are not core ES3, so renderbuffer storage carries the samples.
        auto makeRenderbuffer = [&](gl::Enum attachment, gl::Enum internalFormat, gl::Handle* out) {
            gl::Handle renderbuffer = 0;
            gl_->GenRenderbuffers(1, &renderbuffer);
            if (renderbuffer == 0) {
                return false;
            }
            gl_->BindRenderbuffer(gl::kRenderbuffer, renderbuffer);
            gl_->RenderbufferStorageMultisample(gl::kRenderbuffer, samples, internalFormat,
                                                desc.extent.width, desc.extent.height);
            gl_->FramebufferRenderbuffer(gl::kFramebuffer, attachment, gl::kRenderbuffer, renderbuffer);
            *out = renderbuffer;
            return true;
        };
        if (color != nullptr &&
            !makeRenderbuffer(gl::kColorAttachment0, formatInfo(color->desc.format).internalFormat,
                              &slot.colorRenderbuffer)) {
            gl_->DeleteFramebuffers(1, &name);
            if (error != nullptr) *error = "glGenRenderbuffers returned 0";
            return FramebufferHandle{0};
        }
        if (depth != nullptr &&
            !makeRenderbuffer(gl::kDepthAttachment, formatInfo(depth->desc.format).internalFormat,
                              &slot.depthRenderbuffer)) {
            gl_->DeleteFramebuffers(1, &name);
            if (error != nullptr) *error = "glGenRenderbuffers returned 0";
            return FramebufferHandle{0};
        }
    } else {
        if (color != nullptr) {
            gl_->FramebufferTexture2D(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D,
                                      color->glHandle, 0);
        }
        if (depth != nullptr) {
            gl_->FramebufferTexture2D(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D,
                                      depth->glHandle, 0);
        }
    }
    const gl::Enum status = gl_->CheckFramebufferStatus(gl::kFramebuffer);
    gl_->BindFramebuffer(gl::kFramebuffer, 0);
    if (status != gl::kFramebufferComplete) {
        gl_->DeleteFramebuffers(1, &name);
        if (error != nullptr) {
            *error = "framebuffer incomplete (status " + std::to_string(status) + ")";
        }
        return FramebufferHandle{0};
    }
    const uint32_t id = framebuffers_.add(slot);
    if (id == 0) {
        gl_->DeleteFramebuffers(1, &name);
        if (error != nullptr) {
            *error = "framebuffer table full";
        }
        return FramebufferHandle{0};
    }
    ++stats_.creates;
    ++stats_.framebuffers;
    return FramebufferHandle{id};
}

bool GlDevice::resolveFramebuffer(FramebufferHandle source, FramebufferHandle destination) {
    const FramebufferSlot* src = framebuffers_.find(source.id);
    const FramebufferSlot* dst = framebuffers_.find(destination.id);
    if (src == nullptr || dst == nullptr) {
        return false;
    }
    gl_->BindFramebuffer(gl::kReadFramebuffer, src->glHandle);
    gl_->BindFramebuffer(gl::kDrawFramebuffer, dst->glHandle);
    const bool color = static_cast<bool>(src->desc.color);
    const bool depth = static_cast<bool>(src->desc.depth);
    if (!color && !depth) {
        gl_->BindFramebuffer(gl::kFramebuffer, 0);
        return false;
    }
    // Colour resolves may filter. Depth must never be filtered: GL rejects a depth blit with
    // GL_LINEAR, and even where a driver accepts it the values are meaningless. When both
    // attachments exist they are therefore resolved as two blits with their correct filters.
    if (color) {
        gl_->BlitFramebuffer(0, 0, src->desc.extent.width, src->desc.extent.height,
                             0, 0, dst->desc.extent.width, dst->desc.extent.height,
                             gl::kColorBufferBit, gl::kLinear);
    }
    if (depth) {
        gl_->BlitFramebuffer(0, 0, src->desc.extent.width, src->desc.extent.height,
                             0, 0, dst->desc.extent.width, dst->desc.extent.height,
                             gl::kDepthBufferBit, gl::kNearest);
    }
    gl_->BindFramebuffer(gl::kReadFramebuffer, 0);
    gl_->BindFramebuffer(gl::kDrawFramebuffer, 0);
    gl_->BindFramebuffer(gl::kFramebuffer, 0);
    return true;
}

bool GlDevice::destroyFramebuffer(FramebufferHandle handle) {
    FramebufferSlot slot;
    if (!framebuffers_.erase(handle.id, &slot)) {
        return false;
    }
    gl_->DeleteFramebuffers(1, &slot.glHandle);
    if (slot.colorRenderbuffer != 0) {
        gl_->DeleteRenderbuffers(1, &slot.colorRenderbuffer);
    }
    if (slot.depthRenderbuffer != 0) {
        gl_->DeleteRenderbuffers(1, &slot.depthRenderbuffer);
    }
    ++stats_.destroys;
    --stats_.framebuffers;
    return true;
}

VertexArrayHandle GlDevice::createVertexArray(const VertexArrayDesc& desc, std::string* error) {
    if (!initialized_) {
        if (error != nullptr) {
            *error = "device not initialized";
        }
        return VertexArrayHandle{0};
    }
    const BufferSlot* vertexBuffer = buffers_.find(desc.vertexBuffer.id);
    const BufferSlot* indexBuffer = buffers_.find(desc.indexBuffer.id);
    if (vertexBuffer == nullptr || indexBuffer == nullptr) {
        if (error != nullptr) {
            *error = "vertex array buffer is stale";
        }
        return VertexArrayHandle{0};
    }
    if (desc.attributeCount <= 0 || desc.attributeCount > VertexArrayDesc::kMaxAttributes ||
        desc.stride == 0) {
        if (error != nullptr) {
            *error = "vertex array needs at least one attribute and a stride";
        }
        return VertexArrayHandle{0};
    }
    gl::Handle name = 0;
    gl_->GenVertexArrays(1, &name);
    if (name == 0) {
        if (error != nullptr) {
            *error = "glGenVertexArrays returned 0";
        }
        return VertexArrayHandle{0};
    }
    gl_->BindVertexArray(name);
    gl_->BindBuffer(gl::kArrayBuffer, vertexBuffer->glHandle);
    for (int i = 0; i < desc.attributeCount; ++i) {
        const VertexAttribute& attribute = desc.attributes[i];
        gl_->EnableVertexAttribArray(attribute.location);
        gl_->VertexAttribPointer(attribute.location, attribute.components, gl::kFloatType, 0,
                                 static_cast<gl::Sizei>(desc.stride),
                                 reinterpret_cast<const void*>(static_cast<uintptr_t>(attribute.offset)));
    }
    // Bound while the VAO is active so the VAO records it: that is what makes a later draw a single
    // BindVertexArray instead of per-draw buffer binds.
    gl_->BindBuffer(gl::kElementArrayBuffer, indexBuffer->glHandle);
    gl_->BindVertexArray(0);

    const uint32_t id = vertexArrays_.add(VertexArraySlot{name, desc});
    if (id == 0) {
        gl_->DeleteVertexArrays(1, &name);
        if (error != nullptr) {
            *error = "vertex array table full";
        }
        return VertexArrayHandle{0};
    }
    ++stats_.creates;
    ++stats_.vertexArrays;
    return VertexArrayHandle{id};
}

bool GlDevice::destroyVertexArray(VertexArrayHandle handle) {
    VertexArraySlot slot;
    if (!vertexArrays_.erase(handle.id, &slot)) {
        return false;
    }
    gl_->DeleteVertexArrays(1, &slot.glHandle);
    ++stats_.destroys;
    --stats_.vertexArrays;
    return true;
}

std::unique_ptr<CmdList> GlDevice::createCmdList() { return std::make_unique<GlCmdList>(*gl_, this); }

gl::Handle GlDevice::nativeFramebuffer(FramebufferHandle handle) const {
    const FramebufferSlot* slot = framebuffers_.find(handle.id);
    return slot == nullptr ? 0 : slot->glHandle;
}

gl::Handle GlDevice::nativeVertexArray(VertexArrayHandle handle) const {
    const VertexArraySlot* slot = vertexArrays_.find(handle.id);
    return slot == nullptr ? 0 : slot->glHandle;
}


namespace {
std::string infoLog(const burhan::GlApi& gl, gl::Handle object, bool program) {
    gl::Int length = 0;
    if (program) {
        gl.GetProgramiv(object, gl::kInfoLogLength, &length);
    } else {
        gl.GetShaderiv(object, gl::kInfoLogLength, &length);
    }
    if (length <= 0) {
        return {};
    }
    std::vector<char> buffer(static_cast<size_t>(length) + 1, '\0');
    gl::Sizei written = 0;
    if (program) {
        gl.GetProgramInfoLog(object, length, &written, buffer.data());
    } else {
        gl.GetShaderInfoLog(object, length, &written, buffer.data());
    }
    return std::string(buffer.data(), static_cast<size_t>(written > 0 ? written : 0));
}

gl::Handle compileStage(const burhan::GlApi& gl, gl::Enum type, const char* source,
                        std::string* error) {
    const gl::Handle shader = gl.CreateShader(type);
    if (shader == 0) {
        if (error != nullptr) {
            *error = "glCreateShader failed";
        }
        return 0;
    }
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    gl::Int compiled = 0;
    gl.GetShaderiv(shader, gl::kCompileStatus, &compiled);
    if (compiled == 0) {
        if (error != nullptr) {
            *error = infoLog(gl, shader, false);
        }
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}
}  // namespace

int GlDevice::uniformLocation(ShaderSlot& slot, const char* name) {
    const auto it = slot.uniforms.find(name);
    if (it != slot.uniforms.end()) {
        return it->second;
    }
    const int location = static_cast<int>(gl_->GetUniformLocation(slot.glHandle, name));
    slot.uniforms.emplace(name, location);
    return location;
}

ShaderHandle GlDevice::createShaderProgram(const ShaderProgramDesc& desc, std::string* error) {
    if (!initialized_) {
        if (error != nullptr) {
            *error = "device not initialized";
        }
        return ShaderHandle{0};
    }
    if (desc.vertexSource == nullptr || desc.fragmentSource == nullptr ||
        desc.vertexSource[0] == '\0' || desc.fragmentSource[0] == '\0') {
        if (error != nullptr) {
            *error = "shader source is empty";
        }
        return ShaderHandle{0};
    }
    std::string stageError;
    const gl::Handle vs = compileStage(*gl_, gl::kVertexShader, desc.vertexSource, &stageError);
    if (vs == 0) {
        if (error != nullptr) {
            *error = std::string(desc.debugName) + " vertex shader: " + stageError;
        }
        return ShaderHandle{0};
    }
    const gl::Handle fs = compileStage(*gl_, gl::kFragmentShader, desc.fragmentSource, &stageError);
    if (fs == 0) {
        if (error != nullptr) {
            *error = std::string(desc.debugName) + " fragment shader: " + stageError;
        }
        gl_->DeleteShader(vs);
        return ShaderHandle{0};
    }
    const gl::Handle program = gl_->CreateProgram();
    gl_->AttachShader(program, vs);
    gl_->AttachShader(program, fs);
    gl_->LinkProgram(program);
    gl_->DeleteShader(vs);
    gl_->DeleteShader(fs);
    gl::Int linked = 0;
    gl_->GetProgramiv(program, gl::kLinkStatus, &linked);
    if (linked == 0) {
        if (error != nullptr) {
            *error = std::string(desc.debugName) + " link: " + infoLog(*gl_, program, true);
        }
        gl_->DeleteProgram(program);
        return ShaderHandle{0};
    }
    ShaderSlot slot;
    slot.glHandle = program;
    slot.debugName = desc.debugName != nullptr ? desc.debugName : "";
    const uint32_t id = shaders_.add(slot);
    if (id == 0) {
        gl_->DeleteProgram(program);
        if (error != nullptr) {
            *error = "shader table full";
        }
        return ShaderHandle{0};
    }
    ++stats_.creates;
    ++stats_.shaderPrograms;
    return ShaderHandle{id};
}

bool GlDevice::destroyShaderProgram(ShaderHandle handle) {
    ShaderSlot slot;
    if (!shaders_.erase(handle.id, &slot)) {
        return false;
    }
    gl_->DeleteProgram(slot.glHandle);
    ++stats_.destroys;
    --stats_.shaderPrograms;
    return true;
}

void GlDevice::bindShaderProgram(ShaderHandle handle) {
    const ShaderSlot* slot = shaders_.find(handle.id);
    gl_->UseProgram(slot == nullptr ? 0 : slot->glHandle);
}

bool GlDevice::bindUniformBuffer(uint32_t binding, BufferHandle buffer, size_t offset, size_t bytes) {
    if (!initialized_ || gl_->BindBufferBase == nullptr || gl_->BindBufferRange == nullptr) {
        return false;
    }
    BufferSlot* slot = buffers_.find(buffer.id);
    if (slot == nullptr || offset + bytes > slot->desc.bytes) {
        return false;
    }
    if (offset == 0 && bytes == slot->desc.bytes) {
        gl_->BindBufferBase(gl::kUniformBuffer, binding, slot->glHandle);
    } else {
        gl_->BindBufferRange(gl::kUniformBuffer, binding, slot->glHandle,
                             static_cast<intptr_t>(offset), static_cast<gl::Uintptr>(bytes));
    }
    return true;
}

bool GlDevice::bindUniformBlock(ShaderHandle shader, const char* blockName, uint32_t binding) {
    if (!initialized_ || gl_->GetUniformBlockIndex == nullptr || gl_->UniformBlockBinding == nullptr ||
        blockName == nullptr) {
        return false;
    }
    ShaderSlot* slot = shaders_.find(shader.id);
    if (slot == nullptr) {
        return false;
    }
    const gl::Uint index = gl_->GetUniformBlockIndex(slot->glHandle, blockName);
    if (index == gl::kInvalidIndex) {
        return false;
    }
    gl_->UniformBlockBinding(slot->glHandle, index, binding);
    return true;
}

bool GlDevice::setUniform(ShaderHandle handle, const char* name, const UniformValue& value) {
    ShaderSlot* slot = shaders_.find(handle.id);
    if (slot == nullptr || name == nullptr) {
        return false;
    }
    const int location = uniformLocation(*slot, name);
    if (location < 0) {
        return false;  // an inactive uniform: reported to the caller, never silently dropped
    }
    switch (value.type) {
        case UniformType::Int:
            gl_->Uniform1i(location, value.ints != nullptr ? value.ints[0] : 0);
            break;
        case UniformType::Float:
            gl_->Uniform1f(location, value.floats != nullptr ? value.floats[0] : 0.0f);
            break;
        case UniformType::Vec2:
            gl_->Uniform2f(location, value.floats[0], value.floats[1]);
            break;
        case UniformType::Vec3:
            gl_->Uniform3f(location, value.floats[0], value.floats[1], value.floats[2]);
            break;
        case UniformType::Vec4:
            gl_->Uniform4f(location, value.floats[0], value.floats[1], value.floats[2], value.floats[3]);
            break;
        case UniformType::Mat3:
            gl_->UniformMatrix3fv(location, 1, 0, value.floats);
            break;
        case UniformType::Mat4:
            gl_->UniformMatrix4fv(location, 1, 0, value.floats);
            break;
        case UniformType::Vec4Array:
            gl_->Uniform4fv(location, value.count, value.floats);
            break;
    }
    return true;
}

PipelineHandle GlDevice::createPipeline(const PipelineDesc& desc, std::string* error) {
    if (!initialized_) {
        if (error != nullptr) {
            *error = "device not initialized";
        }
        return PipelineHandle{0};
    }
    if (shaders_.find(desc.shader.id) == nullptr) {
        if (error != nullptr) {
            *error = "pipeline shader is stale";
        }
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
    return PipelineHandle{id};
}

bool GlDevice::destroyPipeline(PipelineHandle handle) {
    PipelineSlot slot;
    if (!pipelines_.erase(handle.id, &slot)) {
        return false;
    }
    ++stats_.destroys;
    --stats_.pipelines;
    return true;
}

void GlDevice::bindPipeline(PipelineHandle handle) {
    const PipelineSlot* slot = pipelines_.find(handle.id);
    if (slot == nullptr) {
        return;
    }
    // State first, program second: this is the order the shadow pass has always used.
    applyGlPipelineState(*gl_, slot->state);
    const ShaderSlot* shader = shaders_.find(slot->shader.id);
    gl_->UseProgram(shader == nullptr ? 0 : shader->glHandle);
}

}  // namespace rhi
}  // namespace burhan
