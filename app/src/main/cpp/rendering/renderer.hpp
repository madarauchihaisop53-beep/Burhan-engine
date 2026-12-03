// Forward renderer for BURHAN ENGINE (OpenGL ES 3.0 baseline).
//
// Frame structure:
//   1. sky gradient (fullscreen triangle, depth-off)
//   2. directional shadow pass into a depth map
//   3. opaque PBR pass (metallic/roughness, normal mapping, point lights, PCF shadows)
//   4. editor grid + world axes
//   5. selection bounds + transform gizmo overlay
//
// The renderer owns GPU objects for the built-in meshes and the shadow map; scene
// meshes/materials/textures are owned by the asset layer and referenced by pointer,
// so the draw list stays allocation-free per frame.
#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

#include "core/uuid.hpp"
#include "math/frustum.hpp"
#include "rendering/camera.hpp"
#include "rendering/gizmo.hpp"
#include "rendering/gl_api.hpp"
#include "rhi/cmd_list.hpp"
#include "rhi/rhi.hpp"
#include "rendering/material.hpp"
#include "rendering/mesh.hpp"
#include "rendering/shader.hpp"
#include "rendering/shadow_map.hpp"
#include "rendering/texture.hpp"

namespace burhan {

namespace rhi {
class GlDevice;
}

class JobSystem;

struct ShaderSourceProvider {
    // Returns false when the shader could not be read.
    std::function<bool(const std::string& name, std::string* out)> load;
};

using TextureLookup = std::function<const GpuTexture*(AssetId)>;

struct RenderSettings {
    bool shadowsEnabled = true;
    int shadowMapSize = 1024;
    bool frustumCulling = true;
    bool drawGrid = true;
    bool drawAxes = true;
    bool drawSelectionBounds = true;
    float exposure = 1.0f;
    float ambientIntensity = 0.35f;
    glm::vec3 skyTop{0.055f, 0.09f, 0.16f};
    glm::vec3 skyHorizon{0.36f, 0.45f, 0.56f};
    glm::vec3 groundAlbedo{0.19f, 0.18f, 0.17f};
    int maxPointLights = 8;
};

struct DrawItem {
    EntityId entity = 0;
    const GpuMesh* mesh = nullptr;
    const PbrMaterial* material = nullptr;
    glm::mat4 model{1.0f};
    // MeshRendererComponent::castShadow, honoured by the shadow pass. It was serialised and
    // ignored before the M3 audit.
    bool castShadow = true;
};

struct RenderStats {
    int submitted = 0;
    int drawn = 0;
    int culled = 0;
    int drawCalls = 0;
    int shadowDrawCalls = 0;
    // Casters skipped because they fall outside the light's frustum (P1.5).
    int shadowCulled = 0;
    int triangles = 0;
    int pointLights = 0;
    bool shadowPass = false;
    double cpuMilliseconds = 0.0;
};

class Renderer {
public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // The RHI device resources are created through. Null before initialize().
    rhi::Device& device() { return *device_; }

    bool initialize(const GlApi& gl, const ShaderSourceProvider& provider, std::string* error);
    void shutdown();
    bool ready() const { return ready_; }

    void setViewport(int width, int height);
    void setSettings(const RenderSettings& settings) { settings_ = settings; }
    RenderSettings& settings() { return settings_; }
    const RenderSettings& settings() const { return settings_; }
    void setTextureLookup(TextureLookup lookup) { textureLookup_ = std::move(lookup); }
    const GlDeviceInfo& deviceInfo() const { return deviceInfo_; }

    void beginFrame();
    void submit(const DrawItem& item);
    void clearDrawList() { drawList_.clear(); }

    // `jobs` is optional: when supplied and the draw list is large enough, per-item frustum tests
    // run on the job pool. Results are stored per index, so draw order - and therefore output - is
    // unchanged.
    // `pointLights` is a view: the caller keeps the storage (the engine stages it in a frame arena).
    RenderStats render(const Camera& camera, const DirectionalLight& sun,
                       std::span<const PointLight> pointLights, JobSystem* jobs = nullptr);

    struct GizmoOverlay {
        bool visible = false;
        glm::vec3 position{0.0f};
        GizmoMode mode = GizmoMode::Translate;
        int highlightedAxis = kGizmoAxisNone;
    };
    void setGizmoOverlay(const GizmoOverlay& overlay) { gizmo_ = overlay; }
    void setSelectionBounds(const AABB& bounds) {
        selectionBounds_ = bounds;
        hasSelection_ = bounds.valid;
    }

    const GpuMesh& cubeMesh() const { return cubeMesh_; }
    const GpuMesh& sphereMesh() const { return sphereMesh_; }
    const GpuMesh& planeMesh() const { return planeMesh_; }
    const GpuMesh& cylinderMesh() const { return cylinderMesh_; }

private:
    void drawSkyPass(const Camera& camera);
    void drawShadowPass(const Camera& camera, const DirectionalLight& sun, const glm::mat4& lightMatrix,
                        RenderStats* stats);
    void drawOpaquePass(const Camera& camera, const DirectionalLight& sun,
                        std::span<const PointLight> lights, const glm::mat4& lightMatrix,
                        const std::vector<uint8_t>& visible, RenderStats* stats);
    // Fills `visible` (one byte per draw item) with the camera frustum test.
    void computeVisibility(const Camera& camera, JobSystem* jobs, std::vector<uint8_t>* visible);
    void drawGridPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats);
    void drawOverlayPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats);
    void drawLineMesh(const GpuMesh& mesh, const glm::mat4& model, const glm::vec4& color);
    void configureMaterialUniforms(const PbrMaterial& material);

    // Non-null after initialize(). Resources are created through it, not through gl::.
    std::unique_ptr<rhi::Device> device_;
    const GlApi* gl_ = nullptr;
    // Non-null after initialize(); the shadow pass states its pipeline through this instead of
    // calling gl:: by hand. Resource creation still lives in the passes until P0.2c.
    std::unique_ptr<rhi::CmdList> cmdList_;
    bool ready_ = false;

    Shader pbrShader_;
    Shader shadowShader_;
    Shader unlitShader_;
    Shader skyShader_;

    GpuMesh cubeMesh_;
    GpuMesh sphereMesh_;
    GpuMesh planeMesh_;
    GpuMesh cylinderMesh_;
    GpuMesh gridMesh_;
    GpuMesh axesMesh_;
    GpuMesh arrowMesh_;
    GpuMesh ringMesh_;
    GpuMesh scaleHandleMesh_;
    GpuMesh selectionBoxMesh_;
    GpuMesh fullscreenMesh_;

    GpuTexture whiteTexture_;
    GpuTexture flatNormalTexture_;
    GpuTexture defaultMetalRoughTexture_;

    ShadowMap shadowMap_;
    int viewportWidth_ = 1;
    int viewportHeight_ = 1;

    RenderSettings settings_;
    ShaderSourceProvider shaderProvider_;
    TextureLookup textureLookup_;
    GlDeviceInfo deviceInfo_;

    std::vector<DrawItem> drawList_;
    // One byte per draw item, reused across frames so the culling path stops allocating per frame.
    std::vector<uint8_t> visibility_;
    GizmoOverlay gizmo_;
    AABB selectionBounds_;
    bool hasSelection_ = false;
    RenderStats lastStats_;
};

}  // namespace burhan
