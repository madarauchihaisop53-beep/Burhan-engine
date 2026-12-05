#include "rendering/renderer.hpp"

#include "rhi/gl_cmd_list.hpp"
#include "rhi/gl_device.hpp"
#include "rendering/capability_tier.hpp"

#include "core/jobs.hpp"
#include "core/profile.hpp"

#include <algorithm>
#include <vector>

#include "core/log.hpp"
#include "core/time.hpp"
#include "rendering/procedural.hpp"

namespace burhan {
namespace {

constexpr const char* kTag = "Renderer";

glm::mat4 axisRotation(int axis) {
    switch (axis) {
        case kGizmoAxisY:
            return glm::rotate(glm::mat4(1.0f), -kPi * 0.5f, glm::vec3(0.0f, 0.0f, 1.0f));
        case kGizmoAxisZ:
            return glm::rotate(glm::mat4(1.0f), kPi * 0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
        default:
            return glm::mat4(1.0f);
    }
}

glm::vec4 axisColor(int axis) {
    switch (axis) {
        case kGizmoAxisX: return glm::vec4(0.93f, 0.26f, 0.31f, 1.0f);
        case kGizmoAxisY: return glm::vec4(0.35f, 0.85f, 0.36f, 1.0f);
        case kGizmoAxisZ: return glm::vec4(0.30f, 0.55f, 0.98f, 1.0f);
        default: return glm::vec4(0.85f, 0.85f, 0.85f, 1.0f);
    }
}

bool loadShaderSource(const ShaderSourceProvider& provider, const char* name, std::string* out) {
    if (!provider.load) {
        return false;
    }
    return provider.load(name, out);
}

}  // namespace

void Renderer::setSettings(const RenderSettings& settings) {
    const bool msaaChanged = settings.msaaSamples != settings_.msaaSamples;
    const bool bartChanged = settings.bartEnabled != settings_.bartEnabled ||
                             settings.bartTargetFrameMs != settings_.bartTargetFrameMs ||
                             settings.bartMinScale != settings_.bartMinScale ||
                             settings.bartMaxScale != settings_.bartMaxScale;
    const bool fxaaChanged = settings.fxaaEnabled != settings_.fxaaEnabled;
    // SSAO changes reserve new passes (and their targets), so it rebuilds like FXAA. Quality tier
    // changes do not: quality is a draw-time uniform.
    const bool ssaoChanged = settings.ssaoEnabled != settings_.ssaoEnabled;
    settings_ = settings;
    if (!settings_.bartEnabled) {
        bartDecision_ = {};
        bartBackend_ = bart::ReconstructionBackend::None;
        bartBackendReason_ = "BART disabled";
    }
    if ((msaaChanged || bartChanged || fxaaChanged || ssaoChanged) && ready_ && hdrAttempted_ &&
        cmdList_ != nullptr) {
        std::string targetError;
        if (!createSceneTargets(&targetError) || !createBloomTargets(&targetError) ||
            !createLdrTarget(&targetError)) {
            BURHAN_WARN(kTag, "HDR target rebuild after settings change failed: " << targetError);
            destroySceneTargets();
        }
        buildFrameGraph();
    }
}

void Renderer::updateBartTargets() {
    if (!settings_.bartEnabled || !hdrAttempted_ || !ready_ || cmdList_ == nullptr) {
        return;
    }
    std::string targetError;
    if (!createSceneTargets(&targetError) || !createBloomTargets(&targetError) ||
        !createLdrTarget(&targetError)) {
        BURHAN_WARN(kTag, "BART scale target rebuild failed: " << targetError);
        destroySceneTargets();
    }
    buildFrameGraph();
}

void Renderer::setViewport(int width, int height) {
    viewportWidth_ = std::max(1, width);
    viewportHeight_ = std::max(1, height);
    // Apply immediately when the context already exists so a live window resize does
    // not wait for the next frame (the editor resizes while playing).
    if (ready_ && cmdList_ != nullptr) {
        cmdList_->setViewport(0, 0, viewportWidth_, viewportHeight_);
        if (hdrAttempted_ && (sceneWidth_ != viewportWidth_ || sceneHeight_ != viewportHeight_)) {
            std::string targetError;
            if (!createSceneTargets(&targetError) || !createBloomTargets(&targetError) ||
                !createLdrTarget(&targetError)) {
                BURHAN_WARN(kTag, "HDR target resize failed: " << targetError);
                destroySceneTargets();
            }
            buildFrameGraph();
        }
    }
}

bool Renderer::initialize(const GlApi& gl, const ShaderSourceProvider& provider, std::string* error) {
    // Re-initialisation tears down the previous device first. Replacing ownedDevice_ directly would
    // leave resources built on the old device referring to it.
    shutdown();
    gl_ = &gl;
    // The table is never mutated through the device; it is a struct of function pointers.
    auto glDevice = std::make_unique<rhi::GlDevice>(const_cast<GlApi*>(gl_));
    std::string deviceError;
    if (!glDevice->initialize(&deviceError)) {
        if (error != nullptr) {
            *error = "rhi device: " + deviceError;
        }
        gl_ = nullptr;
        return false;
    }
    // Own the device before any resource is created: if initialisation fails halfway, shutdown()
    // releases what was built and the pointer can never dangle.
    ownedDevice_ = std::move(glDevice);
    device_ = ownedDevice_.get();
    if (!initializeDevice(*device_, provider, error)) {
        shutdown();
        return false;
    }
    return true;
}

bool Renderer::initialize(rhi::Device& device, const ShaderSourceProvider& provider, std::string* error) {
    shutdown();
    ownedDevice_.reset();
    gl_ = nullptr;
    if (!initializeDevice(device, provider, error)) {
        shutdown();
        return false;
    }
    return true;
}

bool Renderer::initializeDevice(rhi::Device& device, const ShaderSourceProvider& provider,
                                std::string* error) {
    device_ = &device;
    cmdList_ = device_->createCmdList();
    if (cmdList_ == nullptr) {
        if (error != nullptr) {
            *error = "rhi device could not create a command list";
        }
        return false;
    }
    // Capabilities are data, not decoration: clamp the requested settings to what this device can do.
    std::string tierNotes;
    const CapabilityClamp clamp = applyCapabilityTier(device_->capabilities(), &settings_, &tierNotes);
    if (clamp.any()) {
        BURHAN_INFO(kTag, "capability tier: " << clamp.describe());
    }
    // SSAO auto-quality follows the sampler budget: 9-11 units -> Low, 12-15 -> Medium,
    // 16+ (or unreported) -> High. Explicit quality settings bypass this entirely.
    {
        const rhi::Capabilities& c = device_->capabilities();
        const int units = c.maxTextureUnits;
        if (!c.depthTextures || (units > 0 && units <= kSsaoTextureUnit)) {
            capabilitySsaoQuality_ = 0;
        } else if (units <= 0 || units >= 16) {
            capabilitySsaoQuality_ = ssao::kHigh;
        } else if (units >= 12) {
            capabilitySsaoQuality_ = ssao::kMedium;
        } else {
            capabilitySsaoQuality_ = ssao::kLow;
        }
    }
    shaderProvider_ = provider;
    const rhi::Capabilities& caps = device_->capabilities();
    deviceInfo_.vendor = caps.vendor;
    deviceInfo_.renderer = caps.renderer;
    deviceInfo_.version = caps.version;
    deviceInfo_.maxTextureSize = caps.maxTextureSize;
    deviceInfo_.valid = !caps.version.empty();
    BURHAN_INFO(kTag, device_->backendName() << ": " << deviceInfo_.version << " / "
                      << deviceInfo_.renderer << " (max texture " << deviceInfo_.maxTextureSize << ")");

    auto buildShader = [&](Shader& shader, const char* vs, const char* fs, std::string* err) {
        std::string vsSource;
        std::string fsSource;
        if (!loadShaderSource(provider, vs, &vsSource)) {
            *err = std::string("shader source not found: ") + vs;
            return false;
        }
        if (!loadShaderSource(provider, fs, &fsSource)) {
            *err = std::string("shader source not found: ") + fs;
            return false;
        }
        std::string shaderError;
        if (!shader.build(*device_, vsSource, fsSource, &shaderError)) {
            *err = std::string(vs) + "/" + fs + ": " + shaderError;
            return false;
        }
        return true;
    };

    std::string shaderError;
    if (!buildShader(pbrShader_, "pbr.vert", "pbr.frag", &shaderError) ||
        !buildShader(shadowShader_, "shadow.vert", "shadow.frag", &shaderError) ||
        !buildShader(unlitShader_, "unlit.vert", "unlit.frag", &shaderError) ||
        !buildShader(skyShader_, "sky.vert", "sky.frag", &shaderError) ||
        !buildShader(postShader_, "post.vert", "post.frag", &shaderError) ||
        !buildShader(bloomShader_, "post.vert", "bloom.frag", &shaderError)) {
        if (error != nullptr) {
            *error = shaderError;
        }
        BURHAN_ERROR(kTag, shaderError);
        return false;
    }

    // BART's reconstruction program is separate from post: the backend/upscaler is replaceable
    // without touching tone mapping or bloom. Failure is not fatal; the renderer falls back to
    // the native scene target and reports why.
    if (!buildShader(bartSpatialShader_, "post.vert", "bart_spatial.frag", &shaderError)) {
        BURHAN_WARN(kTag, "BART spatial shader unavailable: " << shaderError);
        bartSpatialShader_.destroy();
    }
    if (!buildShader(bartTemporalShader_, "post.vert", "bart_temporal.frag", &shaderError)) {
        BURHAN_WARN(kTag, "BART temporal shader unavailable: " << shaderError);
        bartTemporalShader_.destroy();
    }
    if (!buildShader(fxaaShader_, "post.vert", "fxaa.frag", &shaderError)) {
        BURHAN_WARN(kTag, "FXAA shader unavailable: " << shaderError);
        fxaaShader_.destroy();
        settings_.fxaaEnabled = false;
    }
    // SSAO programs are separated like the other post stages: failure disables only AO.
    if (!buildShader(ssaoShader_, "post.vert", "ssao.frag", &shaderError)) {
        BURHAN_WARN(kTag, "SSAO shader unavailable, AO disabled: " << shaderError);
        ssaoShader_.destroy();
    }
    if (!buildShader(ssaoBlurShader_, "post.vert", "ssao_blur.frag", &shaderError)) {
        BURHAN_WARN(kTag, "SSAO blur shader unavailable, AO disabled: " << shaderError);
        ssaoBlurShader_.destroy();
    }

    // Frame constants: one std140 block updated once per frame, bound for every PBR variant.
    rhi::BufferDesc frameDesc;
    frameDesc.usage = rhi::BufferUsage::Uniform;
    frameDesc.bytes = kFrameBytes;
    frameDesc.dynamic = true;
    frameUniforms_ = device_->createBuffer(frameDesc, error);
    if (!frameUniforms_) {
        if (error != nullptr && error->empty()) {
            *error = "frame uniform buffer";
        }
        return false;
    }
    rhi::BufferDesc materialDesc;
    materialDesc.usage = rhi::BufferUsage::Uniform;
    materialDesc.bytes = kMaterialBytes;
    materialDesc.dynamic = true;
    materialUniforms_ = device_->createBuffer(materialDesc, error);
    if (!materialUniforms_) {
        if (error != nullptr && error->empty()) {
            *error = "material uniform buffer";
        }
        return false;
    }
    rhi::BufferDesc objectDesc;
    objectDesc.usage = rhi::BufferUsage::Uniform;
    objectDesc.bytes = kObjectBytes;
    objectDesc.dynamic = true;
    objectUniforms_ = device_->createBuffer(objectDesc, error);
    if (!objectUniforms_) {
        if (error != nullptr && error->empty()) {
            *error = "object uniform buffer";
        }
        return false;
    }
    pbrShader_.bindUniformBlock(*device_, "FrameBlock", kFrameBinding);
    pbrShader_.bindUniformBlock(*device_, "MaterialBlock", kMaterialBinding);
    pbrShader_.bindUniformBlock(*device_, "ObjectBlock", kObjectBinding);

    // The PBR variant cache recompiles this source with feature macros; keep the unmodified text.
    if (!loadShaderSource(provider, "pbr.frag", &pbrFragmentSource_)) {
        if (error != nullptr) {
            *error = "shader source not found: pbr.frag";
        }
        return false;
    }

    struct MeshBuild {
        GpuMesh* target;
        MeshData data;
        const char* name;
    };
    std::vector<MeshBuild> meshes;
    meshes.push_back({&cubeMesh_, procedural::cube(1.0f), "cube"});
    meshes.push_back({&sphereMesh_, procedural::uvSphere(0.5f, 32, 20), "sphere"});
    meshes.push_back({&planeMesh_, procedural::plane(20.0f, 4), "plane"});
    meshes.push_back({&cylinderMesh_, procedural::cylinder(0.5f, 1.0f, 32), "cylinder"});
    meshes.push_back({&gridMesh_, procedural::gridLines(20, 0.5f), "grid"});
    meshes.push_back({&arrowMesh_, procedural::gizmoArrowMesh(1.0f), "gizmo-arrow"});
    meshes.push_back({&ringMesh_, procedural::gizmoRotateRingMesh(1.0f, 64), "gizmo-ring"});
    meshes.push_back({&scaleHandleMesh_, procedural::gizmoScaleHandleMesh(1.0f), "gizmo-scale"});
    meshes.push_back({&selectionBoxMesh_, procedural::boxWireLines(1.0f), "selection-box"});
    meshes.push_back({&fullscreenMesh_, procedural::fullscreenTriangle(), "fullscreen"});

    MeshData unitLine;
    unitLine.topology = PrimitiveTopology::Lines;
    unitLine.vertices.push_back(Vertex{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    unitLine.vertices.push_back(Vertex{{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    unitLine.indices = {0, 1};
    unitLine.computeBounds();
    meshes.push_back({&axesMesh_, unitLine, "axis-line"});

    for (auto& entry : meshes) {
        std::string meshError;
        if (!entry.target->upload(*device_, entry.data, &meshError)) {
            if (error != nullptr) {
                *error = std::string("built-in mesh ") + entry.name + ": " + meshError;
            }
            BURHAN_ERROR(kTag, "built-in mesh " << entry.name << " failed: " << meshError);
            return false;
        }
    }

    if (!whiteTexture_.createSolid(*device_, 1.0f, 1.0f, 1.0f, 1.0f) ||
        !flatNormalTexture_.createSolid(*device_, 0.5f, 1.0f, 0.5f, 1.0f) ||
        !defaultMetalRoughTexture_.createSolid(*device_, 0.0f, 1.0f, 0.0f, 1.0f)) {
        if (error != nullptr) {
            *error = "fallback texture creation failed";
        }
        return false;
    }

    shadowCascadeCount_ = std::max(1, std::min(settings_.shadowCascades, kMaxShadowCascades));
    if (settings_.shadowsEnabled) {
        std::string shadowError;
        for (int cascade = 0; cascade < shadowCascadeCount_; ++cascade) {
            if (!shadowMap_[cascade].create(*device_, settings_.shadowMapSize, &shadowError)) {
                // Shadows are an enhancement: the viewport must still render without them.
                BURHAN_WARN(kTag, "shadow map unavailable: " << shadowError);
                settings_.shadowsEnabled = false;
                break;
            }
        }
    }

    // HDR target. Failure is not fatal: the renderer falls back to the LDR direct path and the
    // tests still exercise the same frame graph. Mark the attempt first: target creation (including
    // the optional FXAA LDR target) depends on this flag, so it must be set before the calls.
    hdrAttempted_ = true;
    std::string targetError;
    if (!createSceneTargets(&targetError) || !createBloomTargets(&targetError) ||
        !createLdrTarget(&targetError)) {
        BURHAN_WARN(kTag, "HDR target unavailable: " << targetError);
        destroySceneTargets();
    }

    buildFrameGraph();
    ready_ = true;
    BURHAN_INFO(kTag, "renderer ready");
    return true;
}

bool Renderer::createSceneTargets(std::string* error) {
    destroySceneTargets();
    if (device_ == nullptr) {
        if (error != nullptr) {
            *error = "no device";
        }
        return false;
    }
    const float rawScale = bartDecision_.renderScale;
    const bool scaleValid = std::isfinite(rawScale) && rawScale > 0.0f;
    const float scale = settings_.bartEnabled && scaleValid
                             ? std::clamp(rawScale, 0.25f, 1.0f)
                             : 1.0f;
    const int sceneWidth = std::max(1, static_cast<int>(std::lround(viewportWidth_ * scale)));
    const int sceneHeight = std::max(1, static_cast<int>(std::lround(viewportHeight_ * scale)));
    rhi::TextureDesc colorDesc;
    colorDesc.extent = rhi::Extent{sceneWidth, sceneHeight};
    colorDesc.format = rhi::Format::Rgba16f;
    colorDesc.renderTarget = true;
    colorDesc.linear = true;
    sceneColor_ = device_->createTexture(colorDesc, error);
    if (!sceneColor_) {
        return false;
    }
    rhi::TextureDesc depthDesc;
    depthDesc.extent = colorDesc.extent;
    depthDesc.format = rhi::Format::Depth24;
    depthDesc.renderTarget = true;
    sceneDepth_ = device_->createTexture(depthDesc, error);
    if (!sceneDepth_) {
        return false;
    }
    rhi::FramebufferDesc framebufferDesc;
    framebufferDesc.color = sceneColor_;
    framebufferDesc.depth = sceneDepth_;
    framebufferDesc.extent = colorDesc.extent;
    sceneFramebuffer_ = device_->createFramebuffer(framebufferDesc, error);
    if (!sceneFramebuffer_) {
        return false;
    }
    // Multisample companion. If the device refuses the requested sample count, keep the
    // single-sample target rather than failing the whole HDR path.
    activeMsaaSamples_ = 1;
    const int requestedSamples = std::max(1, settings_.msaaSamples);
    if (requestedSamples > 1 && device_->capabilities().maxSamples >= requestedSamples) {
        rhi::FramebufferDesc msaaDesc;
        msaaDesc.color = sceneColor_;
        msaaDesc.depth = sceneDepth_;
        msaaDesc.extent = colorDesc.extent;
        msaaDesc.samples = requestedSamples;
        msaaFramebuffer_ = device_->createFramebuffer(msaaDesc, error);
        if (msaaFramebuffer_) {
            activeMsaaSamples_ = requestedSamples;
        } else {
            BURHAN_WARN(kTag, "MSAA target unavailable, using single sample: "
                                  << (error != nullptr ? *error : std::string()));
        }
    }
    sceneWidth_ = sceneWidth;
    sceneHeight_ = sceneHeight;
    bartOutputWidth_ = viewportWidth_;
    bartOutputHeight_ = viewportHeight_;
    // SSAO targets follow the scene target size (half resolution for the raw AO field). Failure is
    // not fatal: the scene renders without AO and the renderer says so once.
    {
        std::string ssaoError;
        if (!createSsaoTargets(&ssaoError)) {
            BURHAN_WARN(kTag, "SSAO targets unavailable, AO disabled: " << ssaoError);
            destroySsaoTargets();
        }
    }
    bartReconstructionReady_ = false;
    bartHistoryReady_ = false;
    bartHistoryValid_ = false;
    bartOutputIndex_ = 0;
    for (int i = 0; i < kBartTargets; ++i) {
        if (bartFramebuffer_[i]) {
            device_->destroyFramebuffer(bartFramebuffer_[i]);
            bartFramebuffer_[i] = {};
        }
        if (bartColor_[i]) {
            device_->destroyTexture(bartColor_[i]);
            bartColor_[i] = {};
        }
    }
    // Only build native reconstruction targets when they can actually be used.
    if (settings_.bartEnabled && bartSpatialShader_.valid() &&
        (sceneWidth != viewportWidth_ || sceneHeight != viewportHeight_)) {
        bool allReady = true;
        for (int i = 0; i < kBartTargets; ++i) {
            rhi::TextureDesc outputDesc;
            outputDesc.extent = rhi::Extent{viewportWidth_, viewportHeight_};
            outputDesc.format = rhi::Format::Rgba16f;
            outputDesc.renderTarget = true;
            outputDesc.linear = true;
            bartColor_[i] = device_->createTexture(outputDesc, error);
            if (bartColor_[i]) {
                rhi::FramebufferDesc outputFb;
                outputFb.color = bartColor_[i];
                outputFb.extent = outputDesc.extent;
                bartFramebuffer_[i] = device_->createFramebuffer(outputFb, error);
            }
            if (!bartFramebuffer_[i]) {
                allReady = false;
                break;
            }
        }
        bartReconstructionReady_ = allReady;
        bartHistoryReady_ = allReady && bartTemporalShader_.valid();
        if (!allReady) {
            BURHAN_WARN(kTag, "BART reconstruction target unavailable: "
                                  << (error != nullptr ? *error : std::string()));
        }
    }
    return true;
}

void Renderer::resolveSceneTarget(RenderStats* stats) {
    if (!hdrActive() || activeMsaaSamples_ <= 1 || !msaaFramebuffer_) {
        return;
    }
    if (!frameResolved_ && device_->resolveFramebuffer(msaaFramebuffer_, sceneFramebuffer_)) {
        frameResolved_ = true;
        if (stats != nullptr) {
            stats->msaaSamplesResolved = activeMsaaSamples_;
        }
    }
}

void Renderer::destroySceneTargets() {
    destroySsaoTargets();
    if (device_ == nullptr) {
        sceneColor_ = {};
        sceneDepth_ = {};
        sceneFramebuffer_ = {};
        return;
    }
    if (sceneFramebuffer_) {
        device_->destroyFramebuffer(sceneFramebuffer_);
        sceneFramebuffer_ = {};
    }
    if (msaaFramebuffer_) {
        device_->destroyFramebuffer(msaaFramebuffer_);
        msaaFramebuffer_ = {};
    }
    activeMsaaSamples_ = 1;
    if (sceneColor_) {
        device_->destroyTexture(sceneColor_);
        sceneColor_ = {};
    }
    if (sceneDepth_) {
        device_->destroyTexture(sceneDepth_);
        sceneDepth_ = {};
    }
    sceneWidth_ = 0;
    sceneHeight_ = 0;
    for (int i = 0; i < kBloomTargets; ++i) {
        if (device_ != nullptr && bloomFramebuffer_[i]) {
            device_->destroyFramebuffer(bloomFramebuffer_[i]);
        }
        if (device_ != nullptr && bloomColor_[i]) {
            device_->destroyTexture(bloomColor_[i]);
        }
        bloomFramebuffer_[i] = {};
        bloomColor_[i] = {};
    }
    bloomWidth_ = 0;
    bloomHeight_ = 0;
    destroyLdrTarget();
}

bool Renderer::createSsaoTargets(std::string* error) {
    destroySsaoTargets();
    if (!hdrActive() || !settings_.ssaoEnabled) {
        return true;  // AO stays inert; not an error.
    }
    const int aoWidth = std::max(1, sceneWidth_ / 2);
    const int aoHeight = std::max(1, sceneHeight_ / 2);
    // Prefer Rgba16f; when the device makes float colour targets but this particular allocation
    // fails (or float targets are absent), Rgba8Unorm still holds a usable AO scalar.
    const rhi::Format attempts[2] = {rhi::Format::Rgba16f, rhi::Format::Rgba8Unorm};
    std::string lastError;
    for (const rhi::Format format : attempts) {
        rhi::TextureDesc rawDesc;
        rawDesc.extent = rhi::Extent{aoWidth, aoHeight};
        rawDesc.format = format;
        rawDesc.renderTarget = true;
        rawDesc.linear = true;
        ssaoRaw_ = device_->createTexture(rawDesc, &lastError);
        if (!ssaoRaw_) {
            continue;
        }
        rhi::FramebufferDesc rawFb;
        rawFb.color = ssaoRaw_;
        rawFb.extent = rawDesc.extent;
        ssaoRawFramebuffer_ = device_->createFramebuffer(rawFb, &lastError);
        if (!ssaoRawFramebuffer_) {
            continue;
        }
        rhi::TextureDesc filteredDesc;
        filteredDesc.extent = rhi::Extent{sceneWidth_, sceneHeight_};
        filteredDesc.format = format;
        filteredDesc.renderTarget = true;
        filteredDesc.linear = true;
        ssaoFiltered_ = device_->createTexture(filteredDesc, &lastError);
        if (!ssaoFiltered_) {
            continue;
        }
        rhi::FramebufferDesc filteredFb;
        filteredFb.color = ssaoFiltered_;
        filteredFb.extent = filteredDesc.extent;
        ssaoFilteredFramebuffer_ = device_->createFramebuffer(filteredFb, &lastError);
        if (!ssaoFilteredFramebuffer_) {
            continue;
        }
        // Depth-only framebuffer for the prepass; shares the scene depth texture.
        rhi::FramebufferDesc depthOnly;
        depthOnly.depth = sceneDepth_;
        depthOnly.extent = rhi::Extent{sceneWidth_, sceneHeight_};
        ssaoDepthFramebuffer_ = device_->createFramebuffer(depthOnly, &lastError);
        if (!ssaoDepthFramebuffer_) {
            continue;
        }
        ssaoWidth_ = aoWidth;
        ssaoHeight_ = aoHeight;
        ssaoTargetReady_ = true;
        return true;
    }
    if (error != nullptr) {
        *error = lastError.empty() ? "AO targets could not be created" : lastError;
    }
    return false;
}

void Renderer::destroySsaoTargets() {
    ssaoTargetReady_ = false;
    if (device_ != nullptr) {
        if (ssaoDepthFramebuffer_) {
            device_->destroyFramebuffer(ssaoDepthFramebuffer_);
        }
        if (ssaoRawFramebuffer_) {
            device_->destroyFramebuffer(ssaoRawFramebuffer_);
        }
        if (ssaoFilteredFramebuffer_) {
            device_->destroyFramebuffer(ssaoFilteredFramebuffer_);
        }
        if (ssaoRaw_) {
            device_->destroyTexture(ssaoRaw_);
        }
        if (ssaoFiltered_) {
            device_->destroyTexture(ssaoFiltered_);
        }
    }
    ssaoDepthFramebuffer_ = {};
    ssaoRawFramebuffer_ = {};
    ssaoFilteredFramebuffer_ = {};
    ssaoRaw_ = {};
    ssaoFiltered_ = {};
    ssaoWidth_ = 0;
    ssaoHeight_ = 0;
}

bool Renderer::ssaoFrameActive() const {
    // HDR target implies a sampleable depth texture; without one the AO passes have nothing to
    // reconstruct from and the frame renders exactly as it did before SSAO existed.
    return settings_.ssaoEnabled && hdrActive() && ssaoTargetReady_ && ssaoShader_.valid() &&
           ssaoBlurShader_.valid();
}

int Renderer::frameSsaoBase() const {
    const int base = settings_.ssaoQuality;
    if (base < ssao::kLow || base > ssao::kHigh) {
        return capabilitySsaoQuality_ > 0 ? capabilitySsaoQuality_ : ssao::kMedium;
    }
    return base;
}

int Renderer::resolveSsaoQuality() const {
    return ssao::resolveQuality(frameSsaoBase(), settings_.bartEnabled && bartDecision_.reducedSsao);
}

bool Renderer::createBloomTargets(std::string* error) {
    bloomWidth_ = std::max(1, viewportWidth_ / 2);
    bloomHeight_ = std::max(1, viewportHeight_ / 2);
    for (int i = 0; i < kBloomTargets; ++i) {
        rhi::TextureDesc colorDesc;
        colorDesc.extent = rhi::Extent{bloomWidth_, bloomHeight_};
        colorDesc.format = rhi::Format::Rgba16f;
        colorDesc.renderTarget = true;
        colorDesc.linear = true;
        bloomColor_[i] = device_->createTexture(colorDesc, error);
        if (!bloomColor_[i]) {
            return false;
        }
        rhi::FramebufferDesc framebufferDesc;
        framebufferDesc.color = bloomColor_[i];
        framebufferDesc.extent = colorDesc.extent;
        bloomFramebuffer_[i] = device_->createFramebuffer(framebufferDesc, error);
        if (!bloomFramebuffer_[i]) {
            return false;
        }
    }
    return true;
}

bool Renderer::createLdrTarget(std::string* error) {
    destroyLdrTarget();
    fxaaTargetReady_ = false;
    if (!settings_.fxaaEnabled || !hdrAttempted_) {
        return true;  // FXAA off: post writes the swapchain exactly as before.
    }
    rhi::TextureDesc colorDesc;
    colorDesc.extent = rhi::Extent{viewportWidth_, viewportHeight_};
    colorDesc.format = rhi::Format::Rgba8Unorm;
    colorDesc.renderTarget = true;
    colorDesc.linear = true;
    ldrColor_ = device_->createTexture(colorDesc, error);
    if (!ldrColor_) {
        return false;
    }
    rhi::FramebufferDesc framebufferDesc;
    framebufferDesc.color = ldrColor_;
    framebufferDesc.extent = colorDesc.extent;
    ldrFramebuffer_ = device_->createFramebuffer(framebufferDesc, error);
    if (!ldrFramebuffer_) {
        return false;
    }
    fxaaTargetReady_ = true;
    return true;
}

void Renderer::destroyLdrTarget() {
    if (device_ != nullptr && ldrFramebuffer_) {
        device_->destroyFramebuffer(ldrFramebuffer_);
    }
    if (device_ != nullptr && ldrColor_) {
        device_->destroyTexture(ldrColor_);
    }
    ldrFramebuffer_ = {};
    ldrColor_ = {};
    fxaaTargetReady_ = false;
}

void Renderer::buildFrameGraph() {
    frameGraph_ = std::make_unique<rhi::RenderGraph>(*device_);

    // Imported resources: named, owned elsewhere (the swapchain, the shadow map). The graph needs
    // them to order passes; target binding stays with the passes until the HDR target (P1.2).
    rhi::GraphResource color;
    color.name = "scene.color";
    color.format = hdrActive() ? rhi::Format::Rgba16f : rhi::Format::Rgba8Unorm;
    color.extent = rhi::Extent{viewportWidth_, viewportHeight_};
    rhi::GraphResource depth;
    depth.name = "scene.depth";
    depth.format = rhi::Format::Depth24;
    depth.extent = color.extent;
    rhi::GraphResource shadow;
    shadow.name = "shadow.depth";
    shadow.format = rhi::Format::Depth24;
    shadow.extent = rhi::Extent{settings_.shadowMapSize, settings_.shadowMapSize};
    // BART's native-resolution reconstruction target. It is declared even when inactive so the
    // graph contract (pass reads/writes) is explicit and valid in every mode.
    rhi::GraphResource bartOutput;
    bartOutput.name = "bart.color";
    bartOutput.format = hdrActive() ? rhi::Format::Rgba16f : rhi::Format::Rgba8Unorm;
    bartOutput.extent = rhi::Extent{viewportWidth_, viewportHeight_};
    // The post pass's native LDR output, consumed only when FXAA is enabled.
    rhi::GraphResource postOutput;
    postOutput.name = "post.color";
    postOutput.format = rhi::Format::Rgba8Unorm;
    postOutput.extent = rhi::Extent{viewportWidth_, viewportHeight_};
    const bool ssao = ssaoFrameActive();
    rhi::GraphResource ssaoRaw;
    ssaoRaw.name = "ssao.raw";
    ssaoRaw.format = rhi::Format::Rgba16f;
    ssaoRaw.extent = rhi::Extent{std::max(1, ssaoWidth_), std::max(1, ssaoHeight_)};
    rhi::GraphResource ssaoAo;
    ssaoAo.name = "ssao.ao";
    ssaoAo.format = rhi::Format::Rgba16f;
    ssaoAo.extent = rhi::Extent{std::max(1, viewportWidth_), std::max(1, viewportHeight_)};
    frameGraph_->addResource(color)
        .addResource(depth)
        .addResource(shadow)
        .addResource(bartOutput)
        .addResource(postOutput);
    if (ssao) {
        frameGraph_->addResource(ssaoRaw).addResource(ssaoAo);
    }

    // Declaration order is intentional: it is the order the renderer has always used, and the
    // graph's stable topological sort must reproduce it (the 40-event test is the check).
    frameGraph_->addPass("sky", [this](rhi::PassContext&) {
                   drawSkyPass(*frameCamera_);
               })
        .write("scene.color")
        .write("scene.depth");

    frameGraph_->addPass("shadow.directional", [this](rhi::PassContext&) {
                   if (!frameUseShadows_) {
                       return;
                   }
                   // Fit the light box to what the camera can actually see, not to the whole scene:
                   // a box covering casters 8 km away spends its texels on nothing. Casters outside
                   // the fitted box are then culled in drawShadowPass.
                   //
                   // Trade-off, stated because it is real: an occluder just outside the camera
                   // frustum can no longer cast into the visible area. Cascades (P1.4) remove that
                   // limitation; until then the box follows the visible set and the culling flag
                   // turns the whole behaviour off.
                   AABB sceneBounds;
                   for (size_t index = 0; index < drawList_.size(); ++index) {
                       if (settings_.frustumCulling && index < visibility_.size() &&
                           visibility_[index] == 0) {
                           continue;
                       }
                       const AABB world =
                           transformAABB(drawList_[index].mesh->bounds(), drawList_[index].model);
                       if (world.valid) {
                           sceneBounds.grow(world.min);
                           sceneBounds.grow(world.max);
                       }
                   }
                   if (!sceneBounds.valid) {
                       for (const auto& item : drawList_) {
                           const AABB world = transformAABB(item.mesh->bounds(), item.model);
                           if (world.valid) {
                               sceneBounds.grow(world.min);
                               sceneBounds.grow(world.max);
                           }
                       }
                   }
                   computeShadowCascades(*frameCamera_, frameSun_->direction, sceneBounds);
                   BURHAN_PROFILE("shadow");
                   for (int cascade = 0; cascade < shadowCascadeCount_; ++cascade) {
                       drawShadowPass(cascade, *frameCamera_, *frameSun_, frameStats_);
                   }
               })
        .write("shadow.depth");

    if (ssao) {
        // The prepass writes only depth (into a depth-only framebuffer over the scene depth
        // texture); AO generation and its bilateral upsample follow. PBR consumes the AO texture
        // later in the opaque pass.
        frameGraph_->addPass("ssao.prepass", [this](rhi::PassContext&) {
                       BURHAN_PROFILE("ssao.prepass");
                       drawSsaoPrepassPass(*frameCamera_);
                   })
            .write("scene.depth");
        frameGraph_->addPass("ssao", [this](rhi::PassContext&) {
                       BURHAN_PROFILE("ssao");
                       drawSsaoPass(*frameCamera_);
                   })
            .read("scene.depth")
            .write("ssao.raw");
        frameGraph_->addPass("ssao.blur", [this](rhi::PassContext&) {
                       BURHAN_PROFILE("ssao.blur");
                       drawSsaoBlurPass(*frameCamera_);
                   })
            .read("ssao.raw")
            .read("scene.depth")
            .write("ssao.ao");
    }

    frameGraph_->addPass("opaque", [this](rhi::PassContext&) {
                   BURHAN_PROFILE("opaque");
                   drawOpaquePass(*frameCamera_, *frameSun_, frameLights_, frameLightMatrix_,
                                  visibility_, frameStats_);
               })
        .read("shadow.depth")
        .read("scene.depth")
        .write("scene.color");
    if (ssao) {
        // PBR samples the AO texture in the opaque pass; declare the edge so the blur always
        // lands first. read() attaches to the most recently added pass (opaque).
        frameGraph_->read("ssao.ao");
    }

    frameGraph_->addPass("grid", [this](rhi::PassContext&) {
                   drawGridPass(*frameCamera_, frameCamera_->viewProjectionMatrix(), frameStats_);
               })
        .read("scene.depth")
        .write("scene.color");

    frameGraph_->addPass("overlay", [this](rhi::PassContext&) {
                   BURHAN_PROFILE("overlay");
                   drawOverlayPass(*frameCamera_, frameCamera_->viewProjectionMatrix(), frameStats_);
               })
        .read("scene.depth")
        .write("scene.color");

    if (hdrActive()) {
        if (bloomWidth_ > 0) {
            frameGraph_->addPass("bloom", [this](rhi::PassContext&) {
                           BURHAN_PROFILE("bloom");
                           drawBloomPass();
                       })
                .read("scene.color");
        }
        if (bartReconstructionReady_) {
            // BART reconstructs the scaled scene into a native-resolution target. It has its own
            // pass so the technique can be replaced by a backend without touching post.
            frameGraph_->addPass("bart.reconstruct", [this](rhi::PassContext&) {
                           BURHAN_PROFILE("bart.reconstruct");
                           drawBartReconstructionPass();
                       })
                .read("scene.color")
                .write("bart.color");
        }
        // The HDR resolve: the only pass that writes the window. It reads the linear scene target
        // (or BART's native reconstruction) and produces the display-referred image. FXAA then runs
        // on that LDR image when enabled, so post renders to the LDR target instead.
        const bool fxaa = settings_.fxaaEnabled && fxaaTargetReady_ && fxaaShader_.valid();
        frameGraph_->addPass("post", [this](rhi::PassContext&) {
                       BURHAN_PROFILE("post");
                       drawPostPass();
                   })
            .read("scene.color");
        if (fxaa) {
            frameGraph_->addPass("fxaa", [this](rhi::PassContext&) {
                           BURHAN_PROFILE("fxaa");
                           drawFxaaPass();
                       })
                .read("post.color");
        }
    }

    std::string graphError;
    if (!frameGraph_->compile(&graphError)) {
        BURHAN_ERROR(kTag, "render graph: " << graphError);
        frameGraph_.reset();
    }
}

Renderer::~Renderer() = default;

void Renderer::shutdown() {
    if (device_ == nullptr && cmdList_ == nullptr && !ownedDevice_) {
        return;
    }
    pbrShader_.destroy();
    if (frameUniforms_) {
        device_->destroyBuffer(frameUniforms_);
        frameUniforms_ = {};
    }
    if (materialUniforms_) {
        device_->destroyBuffer(materialUniforms_);
        materialUniforms_ = {};
    }
    if (objectUniforms_) {
        device_->destroyBuffer(objectUniforms_);
        objectUniforms_ = {};
    }
    for (auto& variant : pbrVariants_) {
        variant.destroy();
    }
    shadowShader_.destroy();
    unlitShader_.destroy();
    skyShader_.destroy();
    postShader_.destroy();
    bloomShader_.destroy();
    bartSpatialShader_.destroy();
    bartTemporalShader_.destroy();
    fxaaShader_.destroy();
    ssaoShader_.destroy();
    ssaoBlurShader_.destroy();
    destroySceneTargets();
    cubeMesh_.destroy();
    sphereMesh_.destroy();
    planeMesh_.destroy();
    cylinderMesh_.destroy();
    gridMesh_.destroy();
    axesMesh_.destroy();
    arrowMesh_.destroy();
    ringMesh_.destroy();
    scaleHandleMesh_.destroy();
    selectionBoxMesh_.destroy();
    fullscreenMesh_.destroy();
    whiteTexture_.destroy();
    flatNormalTexture_.destroy();
    defaultMetalRoughTexture_.destroy();
    for (auto& shadowMap : shadowMap_) {
        shadowMap.destroy();
    }
    drawList_.clear();
    frameGraph_.reset();
    ready_ = false;
    cmdList_.reset();
    ownedDevice_.reset();
    device_ = nullptr;
    gl_ = nullptr;
}

void Renderer::beginFrame() { drawList_.clear(); }

void Renderer::submit(const DrawItem& item) {
    if (item.mesh != nullptr && item.mesh->valid()) {
        drawList_.push_back(item);
    }
}

int Renderer::pbrVariantFor(const PbrMaterial& material) const {
    int variant = 0;
    if (material.baseColorTexture != 0) variant |= 1;
    if (material.normalTexture != 0) variant |= 2;
    if (material.metallicRoughnessTexture != 0) variant |= 4;
    if (material.emissiveTexture != 0) variant |= 8;
    return variant;
}

bool Renderer::bindPbrVariant(int variant, std::string* error) {
    if (variant == currentPbrVariant_) {
        return true;
    }
    if (variant < 0 || variant >= kPbrVariantCount) {
        return false;
    }
    if (!pbrVariants_[variant].valid()) {
        // Inject feature defines after the #version line, preserving the rest of the source.
        std::string source = pbrFragmentSource_;
        const size_t lineEnd = source.find('\n');
        std::string defines = "\n#define HAS_BASE_COLOR_TEX " + std::to_string((variant & 1) ? 1 : 0) +
                              "\n#define HAS_NORMAL_TEX " + std::to_string((variant & 2) ? 1 : 0) +
                              "\n#define HAS_METAL_ROUGH_TEX " + std::to_string((variant & 4) ? 1 : 0) +
                              "\n#define HAS_EMISSIVE_TEX " + std::to_string((variant & 8) ? 1 : 0) + "\n";
        source.insert(lineEnd == std::string::npos ? source.size() : lineEnd + 1, defines);
        std::string vertexSource;
        if (!loadShaderSource(shaderProvider_, "pbr.vert", &vertexSource)) {
            if (error != nullptr) *error = "pbr.vert missing";
            return false;
        }
        std::string shaderError;
        if (!pbrVariants_[variant].build(*device_, vertexSource, source, &shaderError, "pbr-variant")) {
            if (error != nullptr) *error = shaderError;
            return false;
        }
        pbrVariants_[variant].bindUniformBlock(*device_, "FrameBlock", kFrameBinding);
        pbrVariants_[variant].bindUniformBlock(*device_, "MaterialBlock", kMaterialBinding);
        pbrVariants_[variant].bindUniformBlock(*device_, "ObjectBlock", kObjectBinding);
    }
    pbrVariants_[variant].bind(*device_);
    currentPbrVariant_ = variant;
    return true;
}

void Renderer::configureMaterialUniforms(const PbrMaterial& material, RenderStats* stats) {
    const GpuTexture* baseColor =
        textureLookup_ ? textureLookup_(material.baseColorTexture, TextureRole::BaseColor) : nullptr;
    const GpuTexture* normal =
        textureLookup_ ? textureLookup_(material.normalTexture, TextureRole::Normal) : nullptr;
    const GpuTexture* metalRough = textureLookup_
                                       ? textureLookup_(material.metallicRoughnessTexture,
                                                        TextureRole::MetallicRoughness)
                                       : nullptr;
    const GpuTexture* emissive =
        textureLookup_ ? textureLookup_(material.emissiveTexture, TextureRole::Emissive) : nullptr;

    if (currentPbrVariant_ >= 0) {
        Shader& active = pbrVariants_[currentPbrVariant_];
        const glm::vec3 emissiveColor = material.emissive * material.emissiveStrength;
        const float materialBlock[12] = {
            material.baseColor.r, material.baseColor.g, material.baseColor.b, 0.0f,
            emissiveColor.r, emissiveColor.g, emissiveColor.b, 0.0f,
            material.metallic, material.roughness, material.opacity, 0.0f,
        };
        if (materialUniforms_ && device_->updateBuffer(materialUniforms_, 0, materialBlock,
                                                       sizeof(materialBlock))) {
            ++stats->materialBlockUploads;
        }
        // Variants compile the texture path in; the flags are still set for compatibility with
        // tools that introspect uniforms.
        active.setInt(*device_, "uHasBaseColorTex", baseColor ? 1 : 0);
        active.setInt(*device_, "uHasNormalTex", normal ? 1 : 0);
        active.setInt(*device_, "uHasMetalRoughTex", metalRough ? 1 : 0);
        active.setInt(*device_, "uHasEmissiveTex", emissive ? 1 : 0);
    }

    (baseColor ? *baseColor : whiteTexture_).bind(*cmdList_, 0);
    (normal ? *normal : flatNormalTexture_).bind(*cmdList_, 1);
    (metalRough ? *metalRough : defaultMetalRoughTexture_).bind(*cmdList_, 2);
    (emissive ? *emissive : whiteTexture_).bind(*cmdList_, 3);
}

void Renderer::drawSkyPass(const Camera& camera) {
    cmdList_->setDepthTest(false);
    cmdList_->setDepthWrite(false);
    cmdList_->setCullEnabled(false);
    skyShader_.bind(*device_);
    const glm::mat4 invViewProj = glm::inverse(camera.viewProjectionMatrix());
    skyShader_.setMat4(*device_, "uInvViewProj", invViewProj);
    skyShader_.setVec3(*device_, "uCameraPos", camera.position());
    skyShader_.setVec3(*device_, "uSkyTop", settings_.skyTop);
    skyShader_.setVec3(*device_, "uSkyHorizon", settings_.skyHorizon);
    skyShader_.setVec3(*device_, "uGroundColor", settings_.groundAlbedo);
    skyShader_.setFloat(*device_, "uExposure", settings_.exposure);
    skyShader_.setInt(*device_, "uHdr", hdrActive() ? 1 : 0);
    fullscreenMesh_.draw(*cmdList_);
    cmdList_->setDepthWrite(true);
    cmdList_->setDepthTest(true);
}

void Renderer::drawSsaoPrepassPass(const Camera& camera) {
    if (!ssaoFrameActive() || !ssaoDepthFramebuffer_) {
        return;
    }
    // Depth-only: no colour attachment exists on this framebuffer, so no colour can be written.
    // The cull set and the visible list mirror the opaque pass exactly, keeping the depth the AO
    // generator sees identical to what gets shaded.
    cmdList_->bindFramebuffer(ssaoDepthFramebuffer_);
    cmdList_->setViewport(0, 0, sceneWidth_, sceneHeight_);
    cmdList_->clear(rhi::kClearDepth);
    cmdList_->setDepthTest(true);
    cmdList_->setDepthCompare(rhi::CompareOp::Lequal);
    cmdList_->setDepthWrite(true);
    cmdList_->setCullEnabled(true);
    cmdList_->setCullMode(rhi::CullMode::Back);
    cmdList_->setBlendEnabled(false);
    shadowShader_.bind(*device_);
    shadowShader_.setMat4(*device_, "uLightViewProj", camera.viewProjectionMatrix());
    for (size_t index = 0; index < drawList_.size(); ++index) {
        const DrawItem& item = drawList_[index];
        if (index < visibility_.size() && visibility_[index] == 0) {
            continue;
        }
        if (!perceptualFor(index).draw) {
            continue;
        }
        const GpuMesh* mesh = item.mesh;
        if (lodProvider_ && perceptualFor(index).lod > 0) {
            if (const GpuMesh* lod = lodProvider_(item, perceptualFor(index).lod)) {
                mesh = lod;
            }
        }
        shadowShader_.setMat4(*device_, "uModel", item.model);
        mesh->draw(*cmdList_);
    }
}

void Renderer::drawSsaoPass(const Camera& camera) {
    if (!ssaoFrameActive()) {
        return;
    }
    cmdList_->bindFramebuffer(ssaoRawFramebuffer_);
    cmdList_->setViewport(0, 0, ssaoWidth_, ssaoHeight_);
    cmdList_->setDepthTest(false);
    cmdList_->setDepthWrite(false);
    cmdList_->setCullEnabled(false);
    cmdList_->setBlendEnabled(false);
    ssaoShader_.bind(*device_);
    ssaoShader_.setInt(*device_, "uSceneDepth", 0);
    ssaoShader_.setMat4(*device_, "uInvProjection", glm::inverse(camera.projectionMatrix()));
    ssaoShader_.setMat4(*device_, "uProjection", camera.projectionMatrix());
    ssaoShader_.setVec2(*device_, "uResolution",
                        glm::vec2(static_cast<float>(ssaoWidth_), static_cast<float>(ssaoHeight_)));
    ssaoShader_.setInt(*device_, "uSampleCount", ssao::samplesForQuality(frameSsaoQuality_));
    ssaoShader_.setFloat(*device_, "uRadius", std::clamp(settings_.ssaoRadius, 0.05f, 4.0f));
    ssaoShader_.setFloat(*device_, "uBias", std::clamp(settings_.ssaoBias, 0.0f, 0.25f));
    ssaoShader_.setFloat(*device_, "uStrength", std::clamp(settings_.ssaoStrength, 0.0f, 1.0f));
    ssaoShader_.setVec4Array(*device_, "uKernel[0]", ssaoKernel_.samples.data(), ssao::kMaxSamples);
    cmdList_->bindTexture(0, sceneDepth_);
    fullscreenMesh_.draw(*cmdList_);
}

void Renderer::drawSsaoBlurPass(const Camera& camera) {
    if (!ssaoFrameActive()) {
        return;
    }
    cmdList_->bindFramebuffer(ssaoFilteredFramebuffer_);
    cmdList_->setViewport(0, 0, sceneWidth_, sceneHeight_);
    cmdList_->setDepthTest(false);
    cmdList_->setDepthWrite(false);
    cmdList_->setCullEnabled(false);
    cmdList_->setBlendEnabled(false);
    ssaoBlurShader_.bind(*device_);
    ssaoBlurShader_.setInt(*device_, "uSource", 0);
    ssaoBlurShader_.setInt(*device_, "uSceneDepth", 1);
    ssaoBlurShader_.setMat4(*device_, "uInvProjection", glm::inverse(camera.projectionMatrix()));
    ssaoBlurShader_.setVec2(*device_, "uTexelSource",
                            glm::vec2(1.0f / static_cast<float>(std::max(1, ssaoWidth_)),
                                      1.0f / static_cast<float>(std::max(1, ssaoHeight_))));
    ssaoBlurShader_.setFloat(*device_, "uDepthSigma",
                             std::max(0.05f, std::clamp(settings_.ssaoRadius, 0.05f, 4.0f) * 0.5f));
    cmdList_->bindTexture(0, ssaoRaw_);
    cmdList_->bindTexture(1, sceneDepth_);
    fullscreenMesh_.draw(*cmdList_);
    if (frameStats_ != nullptr) {
        frameStats_->ssaoApplied = true;
        frameStats_->ssaoQuality = frameSsaoQuality_;
    }
}

void Renderer::drawBloomPass() {
    resolveSceneTarget(frameStats_);
    if (!settings_.bloomEnabled) {
        return;  // the pass stays in the compiled graph; a disabled effect simply does no work
    }
    cmdList_->setDepthTest(false);
    cmdList_->setDepthWrite(false);
    cmdList_->setCullEnabled(false);
    cmdList_->setBlendEnabled(false);
    bloomShader_.bind(*device_);
    bloomShader_.setInt(*device_, "uSource", 0);
    bloomShader_.setFloat(*device_, "uThreshold", settings_.bloomThreshold);
    const float texelX = 1.0f / static_cast<float>(std::max(1, bloomWidth_));
    const float texelY = 1.0f / static_cast<float>(std::max(1, bloomHeight_));
    bloomShader_.setVec2(*device_, "uTexel", glm::vec2(texelX, texelY));

    // Bright-pass extraction at half resolution.
    cmdList_->bindFramebuffer(bloomFramebuffer_[0]);
    cmdList_->setViewport(0, 0, bloomWidth_, bloomHeight_);
    cmdList_->bindTexture(0, sceneColor_);
    bloomShader_.setInt(*device_, "uMode", 0);
    fullscreenMesh_.draw(*cmdList_);
    // Separable Gaussian: horizontal then vertical. Two passes, one per target.
    cmdList_->bindFramebuffer(bloomFramebuffer_[1]);
    cmdList_->bindTexture(0, bloomColor_[0]);
    bloomShader_.setInt(*device_, "uMode", 1);
    fullscreenMesh_.draw(*cmdList_);
    cmdList_->bindFramebuffer(bloomFramebuffer_[0]);
    cmdList_->bindTexture(0, bloomColor_[1]);
    bloomShader_.setInt(*device_, "uMode", 2);
    fullscreenMesh_.draw(*cmdList_);
}

void Renderer::drawBartReconstructionPass() {
    if (!settings_.bartEnabled || !bartReconstructionReady_) {
        return;
    }
    resolveSceneTarget(frameStats_);
    const int output = bartOutputIndex_;
    bartOutputIndex_ = 1 - bartOutputIndex_;
    cmdList_->bindFramebuffer(bartFramebuffer_[output]);
    cmdList_->setViewport(0, 0, bartOutputWidth_, bartOutputHeight_);
    cmdList_->setDepthTest(false);
    cmdList_->setDepthWrite(false);
    cmdList_->setCullEnabled(false);
    cmdList_->setBlendEnabled(false);
    const glm::vec2 sourceTexel(1.0f / static_cast<float>(std::max(1, sceneWidth_)),
                                1.0f / static_cast<float>(std::max(1, sceneHeight_)));
    if (bartBackend_ == bart::ReconstructionBackend::Temporal && bartTemporalShader_.valid()) {
        // Conventional temporal path: depth-reprojected history + neighbourhood clamp. It is
        // deliberately labelled experimental and is off unless explicitly enabled.
        bartTemporalShader_.bind(*device_);
        bartTemporalShader_.setInt(*device_, "uSource", 0);
        bartTemporalShader_.setInt(*device_, "uDepth", 1);
        bartTemporalShader_.setInt(*device_, "uHistory", 2);
        bartTemporalShader_.setMat4(*device_, "uInvViewProj",
                                    glm::inverse(frameCamera_->viewProjectionMatrix()));
        bartTemporalShader_.setMat4(*device_, "uPrevViewProj", bartPreviousViewProj_);
        bartTemporalShader_.setVec2(*device_, "uSourceTexel", sourceTexel);
        bartTemporalShader_.setFloat(*device_, "uHistoryWeight",
                                     bart_.settings().temporalHistoryWeight);
        bartTemporalShader_.setInt(*device_, "uHistoryValid", bartUseHistory_ ? 1 : 0);
        cmdList_->bindTexture(0, sceneColor_);
        cmdList_->bindTexture(1, sceneDepth_);
        cmdList_->bindTexture(2, bartColor_[1 - output]);
    } else {
        bartSpatialShader_.bind(*device_);
        bartSpatialShader_.setInt(*device_, "uSource", 0);
        bartSpatialShader_.setVec2(*device_, "uSourceTexel", sourceTexel);
        bartSpatialShader_.setVec2(
            *device_, "uOutputTexel",
            glm::vec2(1.0f / static_cast<float>(std::max(1, bartOutputWidth_)),
                      1.0f / static_cast<float>(std::max(1, bartOutputHeight_))));
        bartSpatialShader_.setFloat(*device_, "uSharpness", 0.25f);
        bartSpatialShader_.setInt(*device_, "uChromaPreserve", 1);
        cmdList_->bindTexture(0, sceneColor_);
    }
    fullscreenMesh_.draw(*cmdList_);
    cmdList_->setDepthTest(true);
}

void Renderer::drawPostPass() {
    resolveSceneTarget(frameStats_);
    const bool fxaa = settings_.fxaaEnabled && fxaaTargetReady_ && fxaaShader_.valid();
    if (fxaa) {
        cmdList_->bindFramebuffer(ldrFramebuffer_);
    } else {
        cmdList_->bindFramebuffer(rhi::FramebufferHandle{});
    }
    cmdList_->setViewport(0, 0, viewportWidth_, viewportHeight_);
    cmdList_->setDepthTest(false);
    cmdList_->setDepthWrite(false);
    cmdList_->setCullEnabled(false);
    cmdList_->setBlendEnabled(false);
    postShader_.bind(*device_);
    postShader_.setFloat(*device_, "uExposure", settings_.exposure);
    postShader_.setInt(*device_, "uScene", 0);
    const bool bloom = settings_.bloomEnabled && bloomWidth_ > 0;
    postShader_.setInt(*device_, "uBloomEnabled", bloom ? 1 : 0);
    postShader_.setInt(*device_, "uBloom", 1);
    postShader_.setFloat(*device_, "uBloomStrength", settings_.bloomStrength);
    const bool reconstructed =
        settings_.bartEnabled && bartReconstructionReady_ &&
        (bartBackend_ == bart::ReconstructionBackend::Spatial ||
         bartBackend_ == bart::ReconstructionBackend::Temporal) &&
        (bart_.toggles().spatialReconstruction ||
         bartBackend_ == bart::ReconstructionBackend::Temporal);
    // The reconstruction pass advanced the ping-pong index, so the image just written is 1-output.
    cmdList_->bindTexture(0, reconstructed ? bartColor_[1 - bartOutputIndex_] : sceneColor_);
    if (bloom) {
        cmdList_->bindTexture(1, bloomColor_[0]);
    }
    fullscreenMesh_.draw(*cmdList_);
    cmdList_->setDepthTest(true);
}

void Renderer::drawFxaaPass() {
    if (!settings_.fxaaEnabled || !fxaaTargetReady_ || !fxaaShader_.valid()) {
        return;
    }
    cmdList_->bindFramebuffer(rhi::FramebufferHandle{});
    cmdList_->setViewport(0, 0, viewportWidth_, viewportHeight_);
    cmdList_->setDepthTest(false);
    cmdList_->setDepthWrite(false);
    cmdList_->setCullEnabled(false);
    cmdList_->setBlendEnabled(false);
    fxaaShader_.bind(*device_);
    fxaaShader_.setInt(*device_, "uSource", 0);
    fxaaShader_.setVec2(*device_, "uTexel",
                        glm::vec2(1.0f / static_cast<float>(std::max(1, viewportWidth_)),
                                  1.0f / static_cast<float>(std::max(1, viewportHeight_))));
    fxaaShader_.setFloat(*device_, "uSubpixel", settings_.fxaaSubpixel);
    fxaaShader_.setFloat(*device_, "uEdgeThreshold", settings_.fxaaEdgeThreshold);
    fxaaShader_.setFloat(*device_, "uEdgeThresholdMin", settings_.fxaaEdgeThresholdMin);
    cmdList_->bindTexture(0, ldrColor_);
    fullscreenMesh_.draw(*cmdList_);
    cmdList_->setDepthTest(true);
    if (frameStats_ != nullptr) {
        frameStats_->fxaaApplied = true;
    }
}

void Renderer::computeVisibility(const Camera& camera, JobSystem* jobs, std::vector<uint8_t>* visible) {
    const size_t count = drawList_.size();
    visible->assign(count, 1);
    if (count == 0 || !settings_.frustumCulling) {
        return;
    }
    const Frustum frustum = camera.frustum();
    auto test = [this, &frustum, visible](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const DrawItem& item = drawList_[i];
            const AABB world = transformAABB(item.mesh->bounds(), item.model);
            (*visible)[i] = frustum.containsAABB(world) ? 1 : 0;
        }
    };
    // Below a few hundred items the dispatch costs more than the tests: keep it serial.
    if (jobs != nullptr && count >= 256) {
        jobs->parallelFor(count, 128, test);
    } else {
        test(0, count);
    }
}

void Renderer::computePerceptualDecisions(const Camera& camera, RenderStats* stats) {
    perceptualDecisions_.assign(drawList_.size(), bart::PerceptualDecision{});
    if (!settings_.bartEnabled || !bart_.toggles().perceptualDetail) {
        return;
    }
    bart::PerceptualSettings settings;
    settings.lodBias = bartDecision_.lodBias;
    settings.maxLod = 4;
    const glm::vec3 eye = camera.position();
    const float viewportHeight = static_cast<float>(std::max(1, viewportHeight_));
    const float focalPixels =
        0.5f * viewportHeight / std::tan(glm::radians(std::max(1.0f, camera.fovYDegrees()) * 0.5f));
    for (size_t index = 0; index < drawList_.size(); ++index) {
        const DrawItem& item = drawList_[index];
        const AABB world = transformAABB(item.mesh->bounds(), item.model);
        const glm::vec3 center = (world.min + world.max) * 0.5f;
        const float radius = glm::length(world.max - world.min) * 0.5f;
        const float distance = std::max(0.01f, glm::length(center - eye));
        const float screenRadius = focalPixels * radius / distance;
        const float projectedPixels = 3.14159265f * screenRadius * screenRadius;
        const float trianglePixels =
            projectedPixels / static_cast<float>(std::max<uint32_t>(1u, item.mesh->triangleCount()));
        bart::PerceptualInput input;
        input.distanceToCamera = distance;
        input.screenRadius = screenRadius / std::max(1.0f, viewportHeight);
        input.projectedPixels = projectedPixels;
        input.trianglePixels = trianglePixels;
        input.importance = item.importance;
        input.selected = item.selected;
        input.visible = index >= visibility_.size() || visibility_[index] != 0;
        perceptualDecisions_[index] = bart::perceptualDetail(input, settings);
        if (perceptualDecisions_[index].lod > 0) {
            ++stats->bartPerceptualLodReduced;
        }
        if (!perceptualDecisions_[index].castShadow) {
            ++stats->bartPerceptualShadowsCulled;
        }
    }
}

const bart::PerceptualDecision& Renderer::perceptualFor(size_t index) const {
    static const bart::PerceptualDecision kDefault;
    return index < perceptualDecisions_.size() ? perceptualDecisions_[index] : kDefault;
}

void Renderer::computeShadowCascades(const Camera& camera, const glm::vec3& lightDirection,
                                     const AABB& sceneBounds) {
    // Practical split scheme (Zhang et al.): blend a logarithmic split (good near the camera) and
    // a uniform split (good for the horizon). `shadowCascadeSplit` is retained as the near-cascade
    // control so the original 2-cascade image is preserved: for 2 cascades this produces exactly
    // the previous linear split.
    const float nearZ = std::max(0.01f, camera.nearZ());
    const float farZ = std::max(nearZ + 0.01f, camera.farZ());
    const float range = farZ - nearZ;
    const float ratio = farZ / nearZ;
    const int count = std::clamp(shadowCascadeCount_, 1, kMaxShadowCascades);
    shadowCascadeSplits_[0] = nearZ;
    shadowCascadeSplits_[count] = farZ;
    if (count == 1) {
        shadowCascadeSplits_[1] = farZ;
    } else if (count == 2) {
        const float split = nearZ + range * std::clamp(settings_.shadowCascadeSplit, 0.01f, 0.5f);
        shadowCascadeSplits_[1] = std::clamp(split, nearZ + 0.01f, farZ - 0.01f);
        shadowCascadeSplits_[2] = farZ;
    } else {
        for (int cascade = 1; cascade < count; ++cascade) {
            const float p = static_cast<float>(cascade) / static_cast<float>(count);
            const float logSplit = nearZ * std::pow(ratio, p);
            const float uniformSplit = nearZ + range * p;
            // Bias toward the log split: near-camera contact shadows are what users notice.
            shadowCascadeSplits_[cascade] =
                std::clamp(0.75f * logSplit + 0.25f * uniformSplit, nearZ + 0.01f, farZ - 0.01f);
        }
    }

    const glm::vec3 dir = glm::length(lightDirection) > 1e-5f ? glm::normalize(lightDirection)
                                                              : glm::vec3(0.0f, -1.0f, 0.0f);
    for (int cascade = 0; cascade < count; ++cascade) {
        // A sphere around the cascade's depth slice is rotation-invariant, so the light box does
        // not swim as the camera turns. It is a little conservative, and it is stable.
        const float sliceNear = shadowCascadeSplits_[cascade];
        const float sliceFar = shadowCascadeSplits_[cascade + 1];
        const float radius = std::max((sliceFar - sliceNear) * 0.5f, 1.0f);
        const glm::vec3 center = camera.position() + camera.forward() * (sliceNear + sliceFar) * 0.5f;
        AABB box;
        box.min = center - glm::vec3(radius);
        box.max = center + glm::vec3(radius);
        box.valid = true;
        // The far cascade is the safety net for occluders outside the view slices.
        if (cascade == count - 1 && sceneBounds.valid) {
            box.grow(sceneBounds.min);
            box.grow(sceneBounds.max);
        }
        shadowCascadeMatrices_[cascade] =
            ShadowMap::lightMatrix(box, dir, settings_.shadowMapSize);
    }
    // Keep the single-matrix API meaningful for tests and debug views.
    frameLightMatrix_ = shadowCascadeMatrices_[0];
}

void Renderer::drawShadowPass(int cascade, const Camera& camera, const DirectionalLight& sun,
                              RenderStats* stats) {
    (void)camera;
    (void)sun;
    const glm::mat4& lightMatrix = shadowCascadeMatrices_[cascade];
    shadowMap_[cascade].beginPass(*cmdList_);
    cmdList_->clear(rhi::kClearDepth);
    rhi::PipelineState shadowState;
    shadowState.depthTest = true;
    shadowState.depthWrite = true;
    shadowState.depthCompare = rhi::CompareOp::Less;
    shadowState.blend = false;
    // Render front faces' backs into the depth map: culling front faces reduces peter-panning on
    // thin geometry.
    shadowState.cull = rhi::CullMode::Front;
    shadowState.polygonOffset = true;
    shadowState.polygonOffsetFactor = 1.5f;
    shadowState.polygonOffsetUnits = 3.0f;
    cmdList_->setPipeline(shadowState);

    shadowShader_.bind(*device_);
    shadowShader_.setMat4(*device_, "uLightViewProj", lightMatrix);
    // The light frustum is fitted to the visible scene bounds, so anything outside it cannot
    // contribute a shadow. Testing the same world AABB the camera pass uses keeps this conservative:
    // an object that only partly intersects is still drawn.
    Frustum lightFrustum;
    lightFrustum.fromViewProjection(lightMatrix);
    int casters = 0;
    int culledCasters = 0;
    for (size_t index = 0; index < drawList_.size(); ++index) {
        const DrawItem& item = drawList_[index];
        // Honours MeshRendererComponent::castShadow, which used to be serialised and ignored.
        if (!item.castShadow || !perceptualFor(index).castShadow) {
            continue;
        }
        if (settings_.frustumCulling &&
            !lightFrustum.containsAABB(transformAABB(item.mesh->bounds(), item.model))) {
            ++culledCasters;
            continue;
        }
        const GpuMesh* mesh = item.mesh;
        if (lodProvider_ && perceptualFor(index).lod > 0) {
            if (const GpuMesh* lod = lodProvider_(item, perceptualFor(index).lod)) {
                mesh = lod;
            }
        }
        shadowShader_.setMat4(*device_, "uModel", item.model);
        mesh->draw(*cmdList_);
        ++casters;
    }
    if (stats != nullptr) {
        stats->shadowDrawCalls = casters;
        stats->shadowCulled = culledCasters;
    }

    cmdList_->endPass();
    shadowMap_[cascade].endPass(*cmdList_);
    cmdList_->setViewport(0, 0, sceneWidth_, sceneHeight_);
}

void Renderer::drawOpaquePass(const Camera& camera, const DirectionalLight& sun,
                              std::span<const PointLight> lights, const glm::mat4& lightMatrix,
                              const std::vector<uint8_t>& visible, RenderStats* stats) {
    // The shadow pass leaves the default framebuffer bound; the scene target must be restored
    // before opaque draws (the graph does not bind targets yet).
    cmdList_->bindFramebuffer(hdrActive() ? sceneDrawFramebuffer() : rhi::FramebufferHandle{});
    cmdList_->setViewport(0, 0, sceneWidth_, sceneHeight_);
    cmdList_->setDepthTest(true);
    cmdList_->setDepthCompare(rhi::CompareOp::Lequal);
    cmdList_->setDepthWrite(true);
    cmdList_->setCullEnabled(true);
    cmdList_->setCullMode(rhi::CullMode::Back);
    cmdList_->setBlendEnabled(false);

    currentPbrVariant_ = -1;
    const int maxLights = std::min<int>(settings_.maxPointLights, 8);
    const int lightCount = std::min<int>(static_cast<int>(lights.size()), maxLights);
    stats->pointLights = lightCount;
    glm::vec4 positions[8];
    glm::vec4 colors[8];
    glm::vec4 spotDirections[8];
    glm::vec4 spotAngles[8];
    for (int i = 0; i < lightCount; ++i) {
        positions[i] = glm::vec4(lights[i].position, lights[i].range);
        colors[i] = glm::vec4(lights[i].color, lights[i].intensity);
        spotDirections[i] = glm::vec4(lights[i].direction, 0.0f);
        const float outerCos = std::cos(glm::radians(lights[i].spotAngleDegrees * 0.5f));
        const float innerCos = std::cos(glm::radians(lights[i].spotInnerAngleDegrees * 0.5f));
        spotAngles[i] = glm::vec4(innerCos, outerCos, 0.0f, 0.0f);
    }
    for (int i = lightCount; i < maxLights; ++i) {
        positions[i] = glm::vec4(0.0f);
        colors[i] = glm::vec4(0.0f);
        spotDirections[i] = glm::vec4(0.0f, -1.0f, 0.0f, 0.0f);
        spotAngles[i] = glm::vec4(-1.0f, -1.0f, 0.0f, 0.0f);
    }
    if (settings_.shadowsEnabled && sun.castShadow && shadowMap_[0].valid()) {
        // Shadow samplers live on units 4-7; material samplers use 0-3.
        for (int cascade = 0; cascade < shadowCascadeCount_ && cascade < kMaxShadowCascades; ++cascade) {
            cmdList_->bindTexture(4 + cascade, shadowMap_[cascade].depth());
        }
    }
    const bool ssaoActive = ssaoFrameActive();
    if (ssaoActive) {
        // The filtered AO texture occupies unit 8, above the cascade range.
        cmdList_->bindTexture(kSsaoTextureUnit, ssaoFiltered_);
    }

    // Frame constants are one std140 block, updated once per frame instead of per program.
    const glm::vec3 sunDir = glm::length(sun.direction) > 1e-5f ? glm::normalize(sun.direction)
                                                                : glm::vec3(0.0f, -1.0f, 0.0f);
    const float frameBlock[28] = {
        camera.position().x, camera.position().y, camera.position().z, 0.0f,
        camera.forward().x, camera.forward().y, camera.forward().z, 0.0f,
        sunDir.x, sunDir.y, sunDir.z, 0.0f,
        sun.color.r, sun.color.g, sun.color.b, sun.intensity,
        settings_.skyTop.r, settings_.skyTop.g, settings_.skyTop.b, 0.0f,
        settings_.groundAlbedo.r, settings_.groundAlbedo.g, settings_.groundAlbedo.b, 0.0f,
        settings_.ambientIntensity, settings_.exposure, hdrActive() ? 1.0f : 0.0f, 0.0f,
    };
    if (frameUniforms_ && device_->updateBuffer(frameUniforms_, 0, frameBlock, sizeof(frameBlock))) {
        ++stats->uniformBlockUploads;
    }
    cmdList_->bindUniformBuffer(kFrameBinding, frameUniforms_, 0, sizeof(frameBlock));
    cmdList_->bindUniformBuffer(kMaterialBinding, materialUniforms_, 0, kMaterialBytes);
    cmdList_->bindUniformBuffer(kObjectBinding, objectUniforms_, 0, kObjectBytes);

    auto applyFrame = [&](Shader& target) {
        target.setMat4(*device_, "uViewProj", camera.viewProjectionMatrix());
        target.setMat4(*device_, "uShadowMatrix", shadowCascadeMatrices_[0]);
        target.setInt(*device_, "uShadowEnabled", settings_.shadowsEnabled && sun.castShadow ? 1 : 0);
        target.setInt(*device_, "uShadowCascadeCount", shadowCascadeCount_);
        target.setFloat(*device_, "uShadowTexelSize",
                        1.0f / static_cast<float>(std::max(1, shadowMap_[0].size())));
        target.setFloat(*device_, "uShadowSplit", shadowCascadeSplits_[1]);
        target.setFloat(*device_, "uShadowSplit1", shadowCascadeSplits_[2]);
        target.setFloat(*device_, "uShadowSplit2", shadowCascadeSplits_[3]);
        target.setMat4(*device_, "uShadowMatrixFar",
                       shadowCascadeCount_ > 1 ? shadowCascadeMatrices_[1] : shadowCascadeMatrices_[0]);
        target.setMat4(*device_, "uShadowMatrix2",
                       shadowCascadeCount_ > 2 ? shadowCascadeMatrices_[2] : shadowCascadeMatrices_[0]);
        target.setMat4(*device_, "uShadowMatrix3",
                       shadowCascadeCount_ > 3 ? shadowCascadeMatrices_[3] : shadowCascadeMatrices_[0]);
        target.setInt(*device_, "uPointLightCount", lightCount);
        if (lightCount > 0) {
            target.setVec4Array(*device_, "uPointLightPos[0]", positions, lightCount);
            target.setVec4Array(*device_, "uPointLightColor[0]", colors, lightCount);
            target.setVec4Array(*device_, "uPointLightSpotDir[0]", spotDirections, lightCount);
            target.setVec4Array(*device_, "uPointLightSpotAngle[0]", spotAngles, lightCount);
        }
        target.setInt(*device_, "uBaseColorTex", 0);
        target.setInt(*device_, "uNormalTex", 1);
        target.setInt(*device_, "uMetalRoughTex", 2);
        target.setInt(*device_, "uEmissiveTex", 3);
        target.setInt(*device_, "uShadowTex", 4);
        target.setInt(*device_, "uShadowTexFar", 5);
        target.setInt(*device_, "uShadowTex2", 6);
        target.setInt(*device_, "uShadowTex3", 7);
        target.setInt(*device_, "uAoEnabled", ssaoActive ? 1 : 0);
        target.setInt(*device_, "uAoTex", kSsaoTextureUnit);
    };

    for (size_t index = 0; index < drawList_.size(); ++index) {
        const DrawItem& item = drawList_[index];
        if (index < visible.size() && visible[index] == 0) {
            ++stats->culled;
            continue;
        }
        if (!perceptualFor(index).draw) {
            ++stats->culled;
            continue;
        }
        // BART may choose a real lower-detail mesh from the caller's LOD chain. The authored mesh
        // stays the default, and the renderer never invents geometry it does not own.
        const GpuMesh* selectedMesh = item.mesh;
        if (lodProvider_ && perceptualFor(index).lod > 0) {
            if (const GpuMesh* lod = lodProvider_(item, perceptualFor(index).lod)) {
                selectedMesh = lod;
            }
        }
        static const PbrMaterial kDefaultMaterial;
        const PbrMaterial& material = item.material != nullptr ? *item.material : kDefaultMaterial;
        const int variant = pbrVariantFor(material);
        std::string variantError;
        if (!bindPbrVariant(variant, &variantError)) {
            BURHAN_WARN(kTag, "pbr variant failed: " << variantError);
            continue;
        }
        Shader& active = pbrVariants_[currentPbrVariant_];
        applyFrame(active);
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(item.model)));
        glm::mat4 normalBlock(1.0f);
        for (int column = 0; column < 3; ++column) {
            for (int row = 0; row < 3; ++row) {
                normalBlock[column][row] = normalMatrix[column][row];
            }
        }
        const float objectBlock[32] = {
            item.model[0][0], item.model[0][1], item.model[0][2], item.model[0][3],
            item.model[1][0], item.model[1][1], item.model[1][2], item.model[1][3],
            item.model[2][0], item.model[2][1], item.model[2][2], item.model[2][3],
            item.model[3][0], item.model[3][1], item.model[3][2], item.model[3][3],
            normalBlock[0][0], normalBlock[0][1], normalBlock[0][2], normalBlock[0][3],
            normalBlock[1][0], normalBlock[1][1], normalBlock[1][2], normalBlock[1][3],
            normalBlock[2][0], normalBlock[2][1], normalBlock[2][2], normalBlock[2][3],
            normalBlock[3][0], normalBlock[3][1], normalBlock[3][2], normalBlock[3][3],
        };
        if (objectUniforms_ && device_->updateBuffer(objectUniforms_, 0, objectBlock,
                                                     sizeof(objectBlock))) {
            ++stats->objectBlockUploads;
        }
        configureMaterialUniforms(material, stats);
        selectedMesh->draw(*cmdList_);
        ++stats->drawn;
        ++stats->drawCalls;
        stats->triangles += static_cast<int>(selectedMesh->triangleCount());
    }
}

void Renderer::drawLineMesh(const GpuMesh& mesh, const glm::mat4& model, const glm::vec4& color) {
    unlitShader_.setVec4(*device_, "uColor", color);
    unlitShader_.setMat4(*device_, "uModel", model);
    mesh.draw(*cmdList_);
}

void Renderer::drawGridPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats) {
    if (!settings_.drawGrid && !settings_.drawAxes) {
        return;
    }
    cmdList_->setDepthTest(true);
    cmdList_->setDepthWrite(true);
    cmdList_->setCullEnabled(false);
    cmdList_->setBlendEnabled(true);
    cmdList_->setBlendFactors(rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::OneMinusSrcAlpha);
    unlitShader_.bind(*device_);
    unlitShader_.setMat4(*device_, "uViewProj", viewProj);
    unlitShader_.setVec3(*device_, "uCameraPos", camera.position());
    unlitShader_.setInt(*device_, "uHdr", hdrActive() ? 1 : 0);

    if (settings_.drawGrid) {
        drawLineMesh(gridMesh_, glm::mat4(1.0f), glm::vec4(0.42f, 0.46f, 0.52f, 0.35f));
        ++stats->drawCalls;
    }
    if (settings_.drawAxes) {
        for (int axis = 0; axis < 3; ++axis) {
            const glm::mat4 model = axisRotation(axis) * glm::scale(glm::mat4(1.0f), glm::vec3(12.0f));
            drawLineMesh(axesMesh_, model, axisColor(axis));
            ++stats->drawCalls;
        }
    }
    cmdList_->setBlendEnabled(false);
}

void Renderer::drawOverlayPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats) {
    unlitShader_.bind(*device_);
    unlitShader_.setMat4(*device_, "uViewProj", viewProj);
    unlitShader_.setVec3(*device_, "uCameraPos", camera.position());
    unlitShader_.setInt(*device_, "uHdr", hdrActive() ? 1 : 0);

    if (hasSelection_ && settings_.drawSelectionBounds) {
        cmdList_->setBlendEnabled(true);
        cmdList_->setBlendFactors(rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::OneMinusSrcAlpha);
        const glm::vec3 center = selectionBounds_.center();
        const glm::vec3 extents = glm::max(selectionBounds_.extents() * 2.0f, glm::vec3(0.02f));
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), center) * glm::scale(glm::mat4(1.0f), extents);
        drawLineMesh(selectionBoxMesh_, model, glm::vec4(1.0f, 0.62f, 0.16f, 0.95f));
        ++stats->drawCalls;
    }

    if (gizmo_.visible) {
        // The gizmo is drawn without depth testing so it stays reachable behind geometry.
        cmdList_->setDepthTest(false);
        cmdList_->setBlendEnabled(false);
        const float scale = gizmoHandleScaleForCamera(gizmo_.position, camera.position(), camera.fovYDegrees());
        const glm::mat4 base = glm::translate(glm::mat4(1.0f), gizmo_.position) *
                               glm::scale(glm::mat4(1.0f), glm::vec3(scale));

        if (gizmo_.mode == GizmoMode::Rotate) {
            for (int axis = 0; axis < 3; ++axis) {
                glm::mat4 model = base * axisRotation(axis);
                if (axis == kGizmoAxisZ) {
                    model = base * glm::rotate(glm::mat4(1.0f), -kPi * 0.5f, glm::vec3(1.0f, 0.0f, 0.0f));
                }
                glm::vec4 color = axisColor(axis);
                if (gizmo_.highlightedAxis == axis) {
                    color = glm::vec4(1.0f, 0.86f, 0.25f, 1.0f);
                }
                drawLineMesh(ringMesh_, model, color);
                ++stats->drawCalls;
            }
        } else if (gizmo_.mode == GizmoMode::Scale) {
            for (int axis = 0; axis < 3; ++axis) {
                glm::vec4 color = axisColor(axis);
                if (gizmo_.highlightedAxis == axis) {
                    color = glm::vec4(1.0f, 0.86f, 0.25f, 1.0f);
                }
                drawLineMesh(scaleHandleMesh_, base * axisRotation(axis), color);
                ++stats->drawCalls;
            }
        } else if (gizmo_.mode == GizmoMode::Translate) {
            for (int axis = 0; axis < 3; ++axis) {
                glm::vec4 color = axisColor(axis);
                if (gizmo_.highlightedAxis == axis) {
                    color = glm::vec4(1.0f, 0.86f, 0.25f, 1.0f);
                }
                drawLineMesh(arrowMesh_, base * axisRotation(axis), color);
                ++stats->drawCalls;
            }
        }
        cmdList_->setDepthTest(true);
    }
}

RenderStats Renderer::render(const Camera& camera, const DirectionalLight& sun,
                             std::span<const PointLight> pointLights, JobSystem* jobs) {
    RenderStats stats;
    if (!ready_ || device_ == nullptr) {
        return stats;
    }
    const double start = monotonicSeconds();
    stats.submitted = static_cast<int>(drawList_.size());

    // GPU timing (P2-BART-2.1). poll() retires earlier frames' queries without blocking, and the
    // state BART sees is derived from the newest sample. Nothing here waits for the GPU.
    rhi::GpuFrameTimer* gpuTimer = device_->gpuFrameTimer();
    const uint64_t gpuFrame = ++gpuFrameIndex_;
    bart::GpuSampleState gpuState = bart::GpuSampleState::Unsupported;
    double gpuMs = -1.0;
    uint64_t gpuSampleFrame = 0;
    std::string gpuReason;
    if (gpuTimer != nullptr) {
        gpuTimer->poll();
        if (gpuTimer->capability().supported()) {
            const rhi::GpuTimingSample& sample = gpuTimer->latest();
            gpuSampleFrame = sample.frameIndex;
            switch (sample.status) {
                case rhi::GpuTimingStatus::Pending: gpuState = bart::GpuSampleState::Missing; break;
                case rhi::GpuTimingStatus::Disjoint: gpuState = bart::GpuSampleState::Disjoint; break;
                case rhi::GpuTimingStatus::Invalid: gpuState = bart::GpuSampleState::Invalid; break;
                case rhi::GpuTimingStatus::Unsupported: gpuState = bart::GpuSampleState::Unsupported; break;
                case rhi::GpuTimingStatus::Valid: {
                    const uint64_t age = gpuFrame > sample.frameIndex ? gpuFrame - sample.frameIndex : 0;
                    if (age > bart::kGpuSampleMaxAgeFrames) {
                        gpuState = bart::GpuSampleState::Stale;
                    } else {
                        gpuState = bart::GpuSampleState::Valid;
                        gpuMs = sample.milliseconds();
                    }
                    break;
                }
            }
        } else {
            gpuReason = gpuTimer->capability().reason;
        }
    } else {
        gpuReason = "backend has no GPU timer";
    }
    bartTelemetry_.gpuState = gpuState;
    bartTelemetry_.gpuFrameMs = gpuMs;
    bartTelemetry_.gpuSampleFrame = gpuSampleFrame;
    stats.gpuTimingState = bart::gpuSampleStateName(gpuState);
    stats.gpuTimingReason = gpuReason;

    // BART adapts once per frame from the previous frame's measured CPU cost. GPU/present timing
    // and thermal state are injected through bartTelemetry_ by the platform; unknown values are
    // never treated as measurements.
    if (settings_.bartEnabled) {
        if (!std::isfinite(bartDecision_.renderScale) || bartDecision_.renderScale <= 0.0f) {
            bartDecision_.renderScale = 1.0f;
        }
        bart::AdaptiveSettings adaptive;
        adaptive.targetFrameMs = settings_.bartTargetFrameMs;
        adaptive.minScale = settings_.bartMinScale;
        adaptive.maxScale = settings_.bartMaxScale;
        bart_.configure(adaptive, bart_.toggles());
        bartTelemetry_.cpuFrameMs = lastStats_.cpuMilliseconds;
        bartTelemetry_.frameIndex = ++bartFrameIndex_;
        const bart::QualityDecision decision = bart_.update(bartTelemetry_, settings_.bartTargetFrameMs);
        // activeBartScale_ is only a sentinel until the controller has made its first decision.
        const bool changed = !bartActive_ ||
                             std::fabs(decision.renderScale - activeBartScale_) > 0.0001f;
        bartDecision_ = decision;
        if (changed) {
            bartActive_ = true;
        }
        const bart::ReconstructionBackend requested =
            bart_.toggles().temporalReconstruction ? bart::ReconstructionBackend::Temporal
                                                   : bart::ReconstructionBackend::Spatial;
        bartBackend_ = bart::resolveBackend(requested, bart_.toggles(), bart::AiBackendStatus{},
                                            bartHistoryReady_, &bartBackendReason_);
        if (changed) {
            activeBartScale_ = decision.renderScale;
            updateBartTargets();
        }
    } else {
        bartActive_ = false;
        bartBackend_ = bart::ReconstructionBackend::None;
        bartBackendReason_ = "BART disabled";
    }
    // SSAO quality for this frame: the capability-resolved setting, reduced by one tier under BART
    // pressure (thermal critical or scale < 0.65). Resolution only; nothing is rebuilt per frame.
    frameSsaoQuality_ = resolveSsaoQuality();
    if (settings_.ssaoEnabled && !ssaoFrameActive() && !ssaoWarned_) {
        ssaoWarned_ = true;
        BURHAN_WARN(kTag, "SSAO requested but unavailable (needs the HDR target, depth textures "
                        << "and both AO shaders); rendering without AO");
    }
    stats.ssaoQualityRequested = settings_.ssaoEnabled ? settings_.ssaoQuality : 0;
    stats.ssaoQuality = ssaoFrameActive() ? frameSsaoQuality_ : 0;
    stats.ssaoReducedByBart =
        stats.ssaoQuality > 0 &&
        ssao::resolveQuality(frameSsaoBase(), false) > frameSsaoQuality_;
    stats.ssaoApplied = false;  // set by the blur pass once the AO work has actually run
    stats.bartRenderScale = settings_.bartEnabled ? activeBartScale_ : 1.0f;
    stats.bartSceneWidth = sceneWidth_;
    stats.bartSceneHeight = sceneHeight_;
    stats.bartOutputWidth = viewportWidth_;
    stats.bartOutputHeight = viewportHeight_;
    stats.bartReconstructed =
        settings_.bartEnabled && bartReconstructionReady_ &&
        (bartBackend_ == bart::ReconstructionBackend::Spatial ||
         bartBackend_ == bart::ReconstructionBackend::Temporal);
    stats.bartBackend = bart::reconstructionName(bartBackend_);
    stats.bartReason = bartDecision_.reason;

    // Visibility is computed once and reused by the opaque pass, so the parallel path and the
    // serial path produce the same draw order. The buffer is a member: `assign` reuses its capacity,
    // so a steady-state frame does not allocate here.
    {
        BURHAN_PROFILE("cull");
        computeVisibility(camera, jobs, &visibility_);
    }
    {
        BURHAN_PROFILE("bart.perceptual");
        computePerceptualDecisions(camera, &stats);
    }

    // Frame prologue. Target setup is not a pass, so it stays outside the graph. With an HDR target
    // the scene passes render into it and `post` resolves it to the window; without one the frame
    // goes straight to the swapchain as before.
    cmdList_->setViewport(0, 0, sceneWidth_, sceneHeight_);
    frameResolved_ = false;
    stats.msaaSamples = hdrActive() ? activeMsaaSamples_ : 1;
    if (hdrActive()) {
        cmdList_->bindFramebuffer(sceneDrawFramebuffer());
    } else {
        cmdList_->bindFramebuffer(rhi::FramebufferHandle{});
    }
    cmdList_->setScissor(false);
    cmdList_->setClearColor(settings_.skyHorizon.r * 0.5f, settings_.skyHorizon.g * 0.5f,
                            settings_.skyHorizon.b * 0.5f, 1.0f);
    cmdList_->clear(rhi::kClearColor | rhi::kClearDepth);
    cmdList_->setFrontFace(rhi::FrontFace::CounterClockwise);
    cmdList_->setCullEnabled(true);

    frameCamera_ = &camera;
    frameSun_ = &sun;
    frameLights_ = pointLights;
    frameLightMatrix_ = glm::mat4(1.0f);
    shadowCascadeCount_ = std::max(1, std::min(settings_.shadowCascades, kMaxShadowCascades));
    if (settings_.shadowsEnabled) {
        for (int cascade = 0; cascade < shadowCascadeCount_; ++cascade) {
            if (!shadowMap_[cascade].valid()) {
                std::string shadowError;
                if (!shadowMap_[cascade].create(*device_, settings_.shadowMapSize, &shadowError)) {
                    BURHAN_WARN(kTag, "shadow map unavailable: " << shadowError);
                    shadowCascadeCount_ = cascade;
                    break;
                }
            }
        }
    }
    frameUseShadows_ = settings_.shadowsEnabled && sun.castShadow && shadowMap_[0].valid();
    frameStats_ = &stats;
    stats.shadowPass = frameUseShadows_;
    stats.shadowCascades = frameUseShadows_ ? shadowCascadeCount_ : 0;

    bartUseHistory_ = bartBackend_ == bart::ReconstructionBackend::Temporal &&
                      bartHistoryReady_ && bartHistoryValid_;
    // GPU frame timing: the timed region is the GL work of this frame. GlCmdList issues calls as it
    // records, so this bracket covers the scene, shadow and post passes. Begin is non-blocking; a
    // frame that cannot start a query is counted as untimed and is not waited for. Presentation is
    // outside this bracket, so the sample excludes the swap.
    const bool gpuTimed =
        gpuTimer != nullptr && gpuTimer->capability().supported() && gpuTimer->begin(gpuFrame);
    if (frameGraph_ != nullptr) {
        frameGraph_->execute(*cmdList_);
    }
    if (settings_.bartEnabled && bartReconstructionReady_ &&
        bartBackend_ == bart::ReconstructionBackend::Temporal) {
        bartHistoryValid_ = true;
        bartPreviousViewProj_ = camera.viewProjectionMatrix();
    } else {
        // Spatial/none/AI-fallback frames do not create temporal history. Switching to temporal
        // later must never consume a stale target from a different backend.
        bartHistoryValid_ = false;
    }
    stats.shaderVariants = 0;
    for (const auto& variant : pbrVariants_) {
        if (variant.valid()) {
            ++stats.shaderVariants;
        }
    }

    cmdList_->bindVertexArray(rhi::VertexArrayHandle{});
    if (gpuTimed) {
        gpuTimer->end();
    }

    stats.gpuFrameMs = gpuMs;
    stats.cpuMilliseconds = (monotonicSeconds() - start) * 1000.0;
    lastStats_ = stats;
    return stats;
}


}  // namespace burhan
