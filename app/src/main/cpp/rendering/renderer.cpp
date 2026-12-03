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

void Renderer::setViewport(int width, int height) {
    viewportWidth_ = std::max(1, width);
    viewportHeight_ = std::max(1, height);
    // Apply immediately when the context already exists so a live window resize does
    // not wait for the next frame (the editor resizes while playing).
    if (ready_ && gl_ != nullptr) {
        gl_->Viewport(0, 0, viewportWidth_, viewportHeight_);
    }
}

bool Renderer::initialize(const GlApi& gl, const ShaderSourceProvider& provider, std::string* error) {
    if (!gl.complete()) {
        int missingCount = 0;
        const char* firstMissing = nullptr;
        gl.missing(&missingCount, &firstMissing);
        if (error != nullptr) {
            *error = "OpenGL ES entry points missing (" + std::to_string(missingCount) + ", first: " +
                     (firstMissing ? firstMissing : "?") + ")";
        }
        return false;
    }
    gl_ = &gl;
    // The table is never mutated through the device; it is a struct of function pointers.
    auto glDevice = std::make_unique<rhi::GlDevice>(const_cast<GlApi*>(gl_));
    std::string deviceError;
    if (!glDevice->initialize(&deviceError)) {
        if (error != nullptr) {
            *error = "rhi device: " + deviceError;
        }
        device_.reset();
        gl_ = nullptr;
        return false;
    }
    device_ = std::move(glDevice);
    cmdList_ = device_->createCmdList();
    // Capabilities are data, not decoration: clamp the requested settings to what this device can do.
    std::string tierNotes;
    const CapabilityClamp clamp = applyCapabilityTier(device_->capabilities(), &settings_, &tierNotes);
    if (clamp.any()) {
        BURHAN_INFO(kTag, "capability tier: " << clamp.describe());
    }
    shaderProvider_ = provider;
    deviceInfo_ = queryGlDeviceInfo(gl);
    BURHAN_INFO(kTag, "GL " << deviceInfo_.version << " / " << deviceInfo_.renderer << " (max texture "
                            << deviceInfo_.maxTextureSize << ")");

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
        !buildShader(skyShader_, "sky.vert", "sky.frag", &shaderError)) {
        if (error != nullptr) {
            *error = shaderError;
        }
        BURHAN_ERROR(kTag, shaderError);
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

    if (settings_.shadowsEnabled) {
        std::string shadowError;
        if (!shadowMap_.create(*device_, settings_.shadowMapSize, &shadowError)) {
            // Shadows are an enhancement: the viewport must still render without them.
            BURHAN_WARN(kTag, "shadow map unavailable: " << shadowError);
            settings_.shadowsEnabled = false;
        }
    }

    ready_ = true;
    BURHAN_INFO(kTag, "renderer ready");
    return true;
}

Renderer::~Renderer() = default;

void Renderer::shutdown() {
    if (gl_ == nullptr) {
        return;
    }
    const GlApi& gl = *gl_;
    pbrShader_.destroy();
    shadowShader_.destroy();
    unlitShader_.destroy();
    skyShader_.destroy();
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
    shadowMap_.destroy();
    drawList_.clear();
    ready_ = false;
    cmdList_.reset();
    device_.reset();
    gl_ = nullptr;
}

void Renderer::beginFrame() { drawList_.clear(); }

void Renderer::submit(const DrawItem& item) {
    if (item.mesh != nullptr && item.mesh->valid()) {
        drawList_.push_back(item);
    }
}

void Renderer::configureMaterialUniforms(const PbrMaterial& material) {
    const GlApi& gl = *gl_;
    const GpuTexture* baseColor = textureLookup_ ? textureLookup_(material.baseColorTexture) : nullptr;
    const GpuTexture* normal = textureLookup_ ? textureLookup_(material.normalTexture) : nullptr;
    const GpuTexture* metalRough = textureLookup_ ? textureLookup_(material.metallicRoughnessTexture) : nullptr;
    const GpuTexture* emissive = textureLookup_ ? textureLookup_(material.emissiveTexture) : nullptr;

    pbrShader_.setVec3(*device_, "uBaseColorFactor", material.baseColor);
    pbrShader_.setFloat(*device_, "uMetallic", material.metallic);
    pbrShader_.setFloat(*device_, "uRoughness", material.roughness);
    pbrShader_.setVec3(*device_, "uEmissiveFactor", material.emissive * material.emissiveStrength);
    pbrShader_.setFloat(*device_, "uOpacity", material.opacity);

    pbrShader_.setInt(*device_, "uHasBaseColorTex", baseColor ? 1 : 0);
    pbrShader_.setInt(*device_, "uHasNormalTex", normal ? 1 : 0);
    pbrShader_.setInt(*device_, "uHasMetalRoughTex", metalRough ? 1 : 0);
    pbrShader_.setInt(*device_, "uHasEmissiveTex", emissive ? 1 : 0);

    (baseColor ? *baseColor : whiteTexture_).bind(*cmdList_, 0);
    (normal ? *normal : flatNormalTexture_).bind(*cmdList_, 1);
    (metalRough ? *metalRough : defaultMetalRoughTexture_).bind(*cmdList_, 2);
    (emissive ? *emissive : whiteTexture_).bind(*cmdList_, 3);
}

void Renderer::drawSkyPass(const Camera& camera) {
    const GlApi& gl = *gl_;
    gl.Disable(gl::kDepthTest);
    gl.DepthMask(0);
    gl.Disable(gl::kCullFace);
    skyShader_.bind(*device_);
    const glm::mat4 invViewProj = glm::inverse(camera.viewProjectionMatrix());
    skyShader_.setMat4(*device_, "uInvViewProj", invViewProj);
    skyShader_.setVec3(*device_, "uCameraPos", camera.position());
    skyShader_.setVec3(*device_, "uSkyTop", settings_.skyTop);
    skyShader_.setVec3(*device_, "uSkyHorizon", settings_.skyHorizon);
    skyShader_.setVec3(*device_, "uGroundColor", settings_.groundAlbedo);
    skyShader_.setFloat(*device_, "uExposure", settings_.exposure);
    fullscreenMesh_.draw(*cmdList_);
    gl.DepthMask(1);
    gl.Enable(gl::kDepthTest);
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

void Renderer::drawShadowPass(const Camera& camera, const DirectionalLight& sun, const glm::mat4& lightMatrix,
                              RenderStats* stats) {
    (void)camera;
    (void)sun;
    const GlApi& gl = *gl_;
    shadowMap_.beginPass(*cmdList_);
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
    for (const auto& item : drawList_) {
        // Honours MeshRendererComponent::castShadow, which used to be serialised and ignored.
        if (!item.castShadow) {
            continue;
        }
        if (settings_.frustumCulling &&
            !lightFrustum.containsAABB(transformAABB(item.mesh->bounds(), item.model))) {
            ++culledCasters;
            continue;
        }
        shadowShader_.setMat4(*device_, "uModel", item.model);
        item.mesh->draw(*cmdList_);
        ++casters;
    }
    if (stats != nullptr) {
        stats->shadowDrawCalls = casters;
        stats->shadowCulled = culledCasters;
    }

    cmdList_->endPass();
    shadowMap_.endPass(*cmdList_);
    cmdList_->setViewport(0, 0, viewportWidth_, viewportHeight_);
}

void Renderer::drawOpaquePass(const Camera& camera, const DirectionalLight& sun,
                              std::span<const PointLight> lights, const glm::mat4& lightMatrix,
                              const std::vector<uint8_t>& visible, RenderStats* stats) {
    const GlApi& gl = *gl_;
    gl.Enable(gl::kDepthTest);
    gl.DepthFunc(gl::kLequal);
    gl.DepthMask(1);
    gl.Enable(gl::kCullFace);
    gl.CullFace(gl::kBack);
    gl.Disable(gl::kBlend);

    pbrShader_.bind(*device_);
    pbrShader_.setMat4(*device_, "uViewProj", camera.viewProjectionMatrix());
    pbrShader_.setVec3(*device_, "uCameraPos", camera.position());
    pbrShader_.setVec3(*device_, "uLightDir", glm::normalize(sun.direction));
    pbrShader_.setVec3(*device_, "uLightColor", sun.color);
    pbrShader_.setFloat(*device_, "uLightIntensity", sun.intensity);
    pbrShader_.setVec3(*device_, "uSkyColor", settings_.skyTop);
    pbrShader_.setVec3(*device_, "uGroundColor", settings_.groundAlbedo);
    pbrShader_.setFloat(*device_, "uAmbientIntensity", settings_.ambientIntensity);
    pbrShader_.setFloat(*device_, "uExposure", settings_.exposure);
    pbrShader_.setMat4(*device_, "uShadowMatrix", lightMatrix);
    pbrShader_.setInt(*device_, "uShadowEnabled", settings_.shadowsEnabled && sun.castShadow ? 1 : 0);
    // PCF taps are spaced by one shadow map texel.
    pbrShader_.setFloat(*device_, "uShadowTexelSize", 1.0f / static_cast<float>(std::max(1, shadowMap_.size())));

    const int maxLights = std::min<int>(settings_.maxPointLights, 8);
    const int lightCount = std::min<int>(static_cast<int>(lights.size()), maxLights);
    stats->pointLights = lightCount;
    glm::vec4 positions[8];
    glm::vec4 colors[8];
    for (int i = 0; i < lightCount; ++i) {
        positions[i] = glm::vec4(lights[i].position, lights[i].range);
        colors[i] = glm::vec4(lights[i].color, lights[i].intensity);
    }
    for (int i = lightCount; i < maxLights; ++i) {
        positions[i] = glm::vec4(0.0f);
        colors[i] = glm::vec4(0.0f);
    }
    pbrShader_.setInt(*device_, "uPointLightCount", lightCount);
    if (lightCount > 0) {
        pbrShader_.setVec4Array(*device_, "uPointLightPos[0]", positions, lightCount);
        pbrShader_.setVec4Array(*device_, "uPointLightColor[0]", colors, lightCount);
    }
    pbrShader_.setInt(*device_, "uBaseColorTex", 0);
    pbrShader_.setInt(*device_, "uNormalTex", 1);
    pbrShader_.setInt(*device_, "uMetalRoughTex", 2);
    pbrShader_.setInt(*device_, "uEmissiveTex", 3);
    pbrShader_.setInt(*device_, "uShadowTex", 4);

    if (settings_.shadowsEnabled && sun.castShadow && shadowMap_.valid()) {
        gl.ActiveTexture(static_cast<gl::Enum>(gl::kTexture0 + 4));
        cmdList_->bindTexture(3, shadowMap_.depth());
    }

    for (size_t index = 0; index < drawList_.size(); ++index) {
        const DrawItem& item = drawList_[index];
        if (index < visible.size() && visible[index] == 0) {
            ++stats->culled;
            continue;
        }
        pbrShader_.setMat4(*device_, "uModel", item.model);
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(item.model)));
        pbrShader_.setMat3(*device_, "uNormalMatrix", normalMatrix);
        static const PbrMaterial kDefaultMaterial;
        configureMaterialUniforms(item.material != nullptr ? *item.material : kDefaultMaterial);
        item.mesh->draw(*cmdList_);
        ++stats->drawn;
        ++stats->drawCalls;
        stats->triangles += static_cast<int>(item.mesh->triangleCount());
    }
}

void Renderer::drawLineMesh(const GpuMesh& mesh, const glm::mat4& model, const glm::vec4& color) {
    const GlApi& gl = *gl_;
    unlitShader_.setVec4(*device_, "uColor", color);
    unlitShader_.setMat4(*device_, "uModel", model);
    mesh.draw(*cmdList_);
}

void Renderer::drawGridPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats) {
    const GlApi& gl = *gl_;
    if (!settings_.drawGrid && !settings_.drawAxes) {
        return;
    }
    gl.Enable(gl::kDepthTest);
    gl.DepthMask(1);
    gl.Disable(gl::kCullFace);
    gl.Enable(gl::kBlend);
    gl.BlendFunc(gl::kSrcAlpha, gl::kOneMinusSrcAlpha);
    unlitShader_.bind(*device_);
    unlitShader_.setMat4(*device_, "uViewProj", viewProj);
    unlitShader_.setVec3(*device_, "uCameraPos", camera.position());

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
    gl.Disable(gl::kBlend);
}

void Renderer::drawOverlayPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats) {
    const GlApi& gl = *gl_;
    unlitShader_.bind(*device_);
    unlitShader_.setMat4(*device_, "uViewProj", viewProj);
    unlitShader_.setVec3(*device_, "uCameraPos", camera.position());

    if (hasSelection_ && settings_.drawSelectionBounds) {
        gl.Enable(gl::kBlend);
        gl.BlendFunc(gl::kSrcAlpha, gl::kOneMinusSrcAlpha);
        const glm::vec3 center = selectionBounds_.center();
        const glm::vec3 extents = glm::max(selectionBounds_.extents() * 2.0f, glm::vec3(0.02f));
        const glm::mat4 model = glm::translate(glm::mat4(1.0f), center) * glm::scale(glm::mat4(1.0f), extents);
        drawLineMesh(selectionBoxMesh_, model, glm::vec4(1.0f, 0.62f, 0.16f, 0.95f));
        ++stats->drawCalls;
    }

    if (gizmo_.visible) {
        // The gizmo is drawn without depth testing so it stays reachable behind geometry.
        gl.Disable(gl::kDepthTest);
        gl.Disable(gl::kBlend);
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
            const gl::Enum topologies[3] = {gl::kTriangles, gl::kTriangles, gl::kTriangles};
            (void)topologies;
            for (int axis = 0; axis < 3; ++axis) {
                glm::vec4 color = axisColor(axis);
                if (gizmo_.highlightedAxis == axis) {
                    color = glm::vec4(1.0f, 0.86f, 0.25f, 1.0f);
                }
                drawLineMesh(arrowMesh_, base * axisRotation(axis), color);
                ++stats->drawCalls;
            }
        }
        gl.Enable(gl::kDepthTest);
    }
}

RenderStats Renderer::render(const Camera& camera, const DirectionalLight& sun,
                             std::span<const PointLight> pointLights, JobSystem* jobs) {
    RenderStats stats;
    if (!ready_ || gl_ == nullptr) {
        return stats;
    }
    const double start = monotonicSeconds();
    const GlApi& gl = *gl_;
    stats.submitted = static_cast<int>(drawList_.size());

    // Visibility is computed once and reused by the opaque pass, so the parallel path and the
    // serial path produce the same draw order. The buffer is a member: `assign` reuses its capacity,
    // so a steady-state frame does not allocate here.
    {
        BURHAN_PROFILE("cull");
        computeVisibility(camera, jobs, &visibility_);
    }

    gl.Viewport(0, 0, viewportWidth_, viewportHeight_);
    gl.BindFramebuffer(gl::kFramebuffer, 0);
    gl.Disable(gl::kScissorTest);
    gl.ClearColor(settings_.skyHorizon.r * 0.5f, settings_.skyHorizon.g * 0.5f, settings_.skyHorizon.b * 0.5f,
                  1.0f);
    gl.Clear(gl::kColorBufferBit | gl::kDepthBufferBit);
    gl.FrontFace(gl::kCcw);
    gl.Enable(gl::kCullFace);

    drawSkyPass(camera);

    glm::mat4 lightMatrix(1.0f);
    const bool useShadows = settings_.shadowsEnabled && sun.castShadow && shadowMap_.valid();
    if (useShadows) {
        // Fit the light box to what the camera can actually see, not to the whole scene: a box
        // covering casters 8 km away spends its texels on nothing, and every caster inside it is
        // "visible" to the shadow pass even when it cannot affect the image. Casters outside the
        // fitted box are then culled in drawShadowPass.
        //
        // Trade-off, stated because it is real: an occluder just outside the camera frustum can no
        // longer cast into the visible area. Cascades (P1.4) remove that limitation by covering the
        // view distance in steps; until then the box follows the visible set and the culling flag
        // turns the whole behaviour off.
        AABB sceneBounds;
        for (size_t index = 0; index < drawList_.size(); ++index) {
            if (settings_.frustumCulling && index < visibility_.size() && visibility_[index] == 0) {
                continue;
            }
            const AABB world = transformAABB(drawList_[index].mesh->bounds(), drawList_[index].model);
            if (!world.valid) {
                continue;
            }
            sceneBounds.grow(world.min);
            sceneBounds.grow(world.max);
        }
        if (!sceneBounds.valid) {
            // Nothing visible (empty viewport, all-culled frame): fall back to the whole scene so the
            // shadow map is still well defined.
            for (const auto& item : drawList_) {
                const AABB world = transformAABB(item.mesh->bounds(), item.model);
                if (world.valid) {
                    sceneBounds.grow(world.min);
                    sceneBounds.grow(world.max);
                }
            }
        }
        lightMatrix = ShadowMap::lightMatrix(sceneBounds, sun.direction);
        BURHAN_PROFILE("shadow");
        drawShadowPass(camera, sun, lightMatrix, &stats);
    }
    stats.shadowPass = useShadows;

    {
        BURHAN_PROFILE("opaque");
        drawOpaquePass(camera, sun, pointLights, lightMatrix, visibility_, &stats);
    }
    const glm::mat4 viewProj = camera.viewProjectionMatrix();
    drawGridPass(camera, viewProj, &stats);
    {
        BURHAN_PROFILE("overlay");
        drawOverlayPass(camera, viewProj, &stats);
    }

    gl.BindVertexArray(0);
    gl.BindBuffer(gl::kArrayBuffer, 0);

    stats.cpuMilliseconds = (monotonicSeconds() - start) * 1000.0;
    lastStats_ = stats;
    return stats;
}

}  // namespace burhan
