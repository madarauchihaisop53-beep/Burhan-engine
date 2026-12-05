// Forward renderer for BURHAN ENGINE (OpenGL ES 3.0 baseline).
//
// Frame structure:
//   1. sky gradient (fullscreen triangle, depth-off)
//   2. directional shadow pass into a depth map
//   2b. SSAO depth prepass (depth-only) + AO generation and bilateral upsample — only when SSAO is
//       enabled and the HDR target exists; the opaque pass then scales its ambient term by AO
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
#include "rhi/render_graph.hpp"
#include "rhi/rhi.hpp"
#include "rendering/bart.hpp"
#include "rendering/ssao.hpp"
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

using TextureLookup = std::function<const GpuTexture*(AssetId, TextureRole)>;

struct RenderSettings {
    bool shadowsEnabled = true;
    int shadowMapSize = 1024;
    // 1/2/4 cascades: near keeps contact detail, far keeps the horizon. Clamped by capabilities.
    int shadowCascades = 2;
    float shadowCascadeSplit = 0.12f;  // near cascade fraction of the shadow distance
    bool frustumCulling = true;
    bool drawGrid = true;
    bool drawAxes = true;
    bool drawSelectionBounds = true;
    bool bloomEnabled = true;
    float bloomThreshold = 1.0f;
    float bloomStrength = 0.08f;
    // P1.3 FXAA: edge anti-aliasing after tone mapping. Off by default so the previous post
    // output is unchanged unless the user/tier asks for it.
    bool fxaaEnabled = false;
    float fxaaSubpixel = 0.75f;
    float fxaaEdgeThreshold = 0.166f;
    float fxaaEdgeThresholdMin = 0.0833f;
    // P1.10 SSAO: screen-space ambient occlusion. `ssaoEnabled` is the master toggle; quality 0 =
    // auto (the capability tier picks Low/Medium/High from the sampler budget and records it),
    // 1 = Low (8 taps), 2 = Medium (16 taps), 3 = High (32 taps). AO is multiplied into the
    // ambient term only, and the pass pair degrades gracefully: a device without a depth texture
    // (or below nine sampler units) disables SSAO entirely rather than failing the frame.
    bool ssaoEnabled = true;
    int ssaoQuality = 0;
    float ssaoRadius = 0.5f;
    float ssaoStrength = 0.6f;
    float ssaoBias = 0.025f;
    float exposure = 1.0f;
    float ambientIntensity = 0.35f;
    // MSAA on the HDR scene target. 1 = off; 2/4 = multisample renderbuffers resolved before post.
    int msaaSamples = 1;
    // BART (P1.9): adaptive resolution + reconstruction. `bartEnabled` is the master toggle;
    // individual techniques are controlled through the BART controller's technique toggles.
    bool bartEnabled = false;
    float bartTargetFrameMs = 16.67f;
    float bartMinScale = 0.5f;
    float bartMaxScale = 1.0f;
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
    // BART perceptual inputs. Selection and gameplay importance protect objects from aggressive
    // LOD reduction; both are plain data so the caller decides what matters.
    bool selected = false;
    float importance = 1.0f;
};

// Optional LOD chain provider. lod 0 is the authored mesh; the provider returns a real reduced
// mesh (or nullptr to keep the authored mesh). BART uses it only when perceptual detail is on.
using LodProvider = std::function<const GpuMesh*(const DrawItem&, int lod)>;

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
    int shaderVariants = 0;
    // Number of per-frame uniform-buffer uploads. One means frame constants are block-backed.
    int uniformBlockUploads = 0;
    // Per-material block updates; one per drawn item instead of five uniform calls.
    int materialBlockUploads = 0;
    // Per-object block updates: model + normal matrix in one 128-byte block per draw.
    int objectBlockUploads = 0;
    // Sample count actually used this frame and resolve blits performed (1 when MSAA is on).
    int msaaSamples = 1;
    int msaaSamplesResolved = 0;
    // BART: 1.0 = native; <1 = scaled scene target + reconstruction. The frame time fields are
    // the controller's measured input (CPU frame + optional GPU/present timing).
    float bartRenderScale = 1.0f;
    int bartSceneWidth = 0;
    int bartSceneHeight = 0;
    int bartOutputWidth = 0;
    int bartOutputHeight = 0;
    bool bartReconstructed = false;
    const char* bartBackend = "none";
    const char* bartReason = "disabled";
    int bartPerceptualLodReduced = 0;
    int bartPerceptualShadowsCulled = 0;
    // FXAA post-chain state: whether the LDR FXAA pass actually ran this frame.
    bool fxaaApplied = false;
    // SSAO (P1.10): whether the AO passes ran, which quality tier they used this frame (0 when
    // disabled/unavailable, 1/2/3 Low/Medium/High after capability + BART adjustment) and AO work
    // measured on the CPU (AO passes are cheap ALU; this is controller input, not a GPU timer).
    bool ssaoApplied = false;
    int ssaoQuality = 0;
    int ssaoQualityRequested = 0;
    bool ssaoReducedByBart = false;
    bool shadowPass = false;
    int shadowCascades = 0;  // actually active cascade count this frame
    double cpuMilliseconds = 0.0;
    // GPU frame timing (P2-BART-2.1). gpuFrameMs is negative unless the sample BART used was valid.
    // gpuTimingState names the validity state for this frame's decision; gpuTimingReason says why
    // timing is unsupported, and is empty otherwise.
    double gpuFrameMs = -1.0;
    std::string gpuTimingState = "unsupported";
    std::string gpuTimingReason;
};

class Renderer {
public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // The RHI device resources are created through. Null before initialize().
    rhi::Device& device() { return *device_; }
    // The command list the passes record into. Exposed for diagnostics/profiling/tests: a caller can
    // inspect a NullCmdList after a headless frame without any GL context.
    rhi::CmdList* commandList() { return cmdList_.get(); }
    const rhi::CmdList* commandList() const { return cmdList_.get(); }
    // The compiled frame graph (pass order, resource declarations). Null before initialize().
    const rhi::RenderGraph& frameGraph() const { return *frameGraph_; }

    // GL path: builds a GlDevice over the engine's function table and owns it. Fails with the
    // backend's reason (missing entry points, incomplete framebuffer, ...).
    bool initialize(const GlApi& gl, const ShaderSourceProvider& provider, std::string* error);
    // Backend-independent path (tests, future Vulkan/desktop): the caller owns `device` and must keep
    // it alive until shutdown(). The renderer creates resources through it and holds no GL state.
    bool initialize(rhi::Device& device, const ShaderSourceProvider& provider, std::string* error);
    void shutdown();
    bool ready() const { return ready_; }

    void setViewport(int width, int height);
    void setSettings(const RenderSettings& settings);
    RenderSettings& settings() { return settings_; }
    const RenderSettings& settings() const { return settings_; }
    void setTextureLookup(TextureLookup lookup) { textureLookup_ = std::move(lookup); }
    void setLodProvider(LodProvider provider) { lodProvider_ = std::move(provider); }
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

    // BART adaptive controller. The engine owns frame timing and thermal provider injection;
    // callers may also drive it directly for deterministic tests.
    bart::AdaptiveController& bart() { return bart_; }
    const bart::AdaptiveController& bart() const { return bart_; }
    const bart::QualityDecision& bartDecision() const { return bartDecision_; }
    // Platform telemetry injection. Unknown values stay negative/unknown; the controller only
    // uses measurements that are actually present.
    bart::FrameTelemetry& bartTelemetry() { return bartTelemetry_; }
    const bart::FrameTelemetry& bartTelemetry() const { return bartTelemetry_; }
    void setBartEnabled(bool enabled) { settings_.bartEnabled = enabled; }
    // Drops temporal history (camera cut, scene load, explicit user action). The next frame is
    // reconstructed from current data only; history is never reused across an unknown transition.
    void resetBartHistory() { bartHistoryValid_ = false; }

private:
    // Shared body of both initialize overloads; `device` is the backend the passes will use.
    bool initializeDevice(rhi::Device& device, const ShaderSourceProvider& provider, std::string* error);

    void drawSkyPass(const Camera& camera);
    void drawBloomPass();
    void drawPostPass();
    // FXAA runs after tone mapping; the post pass writes an LDR intermediate when FXAA is on.
    void drawFxaaPass();
    bool createLdrTarget(std::string* error);
    void destroyLdrTarget();
    // SSAO passes (P1.10): depth prepass into a depth-only framebuffer over sceneDepth_, AO
    // generation from that depth (half resolution), then a depth-aware bilateral upsample at full
    // scene resolution. All three are no-ops when SSAO is disabled or HDR/depth is unavailable;
    // they are then absent from the compiled graph, so the previous frame order is unchanged.
    void drawSsaoPrepassPass(const Camera& camera);
    void drawSsaoPass(const Camera& camera);
    void drawSsaoBlurPass(const Camera& camera);
    // True when the AO passes can actually run this frame (enabled + HDR + targets + shaders).
    bool ssaoFrameActive() const;
    bool createSsaoTargets(std::string* error);
    void destroySsaoTargets();
    // The quality tier used this frame (1/2/3) after capability resolution and BART reduction.
    int resolveSsaoQuality() const;
    // The tier before BART's one-step reduction (used to report whether BART actually lowered it).
    int frameSsaoBase() const;
    // BART spatial reconstruction from the scaled scene target to native resolution. It is a
    // separate pass with its own shader, so a backend can replace it without touching post.
    void drawBartReconstructionPass();
    // Applies the BART scale to the HDR scene targets. Called when the adaptive decision changes.
    void updateBartTargets();
    // Allocates the HDR colour/depth targets for the current viewport; falls back to the LDR
    // default framebuffer when the device cannot provide them.
    bool createSceneTargets(std::string* error);
    bool createBloomTargets(std::string* error);
    void destroySceneTargets();
    bool hdrActive() const { return sceneColor_ && sceneFramebuffer_; }
    // Resolves the multisample scene target into the sampled scene texture before bloom/post.
    void resolveSceneTarget(RenderStats* stats);
    rhi::FramebufferHandle sceneDrawFramebuffer() const {
        return activeMsaaSamples_ > 1 ? msaaFramebuffer_ : sceneFramebuffer_;
    }
    void drawShadowPass(int cascade, const Camera& camera, const DirectionalLight& sun,
                        RenderStats* stats);
    // Computes one light matrix per cascade from the camera's depth range. The near cascade covers
    // [near, split] and the far cascade [split, far], so texel density follows what the player sees.
    void computeShadowCascades(const Camera& camera, const glm::vec3& lightDirection,
                               const AABB& sceneBounds);
    void drawOpaquePass(const Camera& camera, const DirectionalLight& sun,
                        std::span<const PointLight> lights, const glm::mat4& lightMatrix,
                        const std::vector<uint8_t>& visible, RenderStats* stats);
    // Fills `visible` (one byte per draw item) with the camera frustum test.
    void computeVisibility(const Camera& camera, JobSystem* jobs, std::vector<uint8_t>* visible);
    // Computes one perceptual detail decision per submitted item. Shared by the shadow and opaque
    // passes so LOD and shadow cost follow the same perceptual judgement.
    void computePerceptualDecisions(const Camera& camera, RenderStats* stats);
    const bart::PerceptualDecision& perceptualFor(size_t index) const;
    // Declares the frame's passes and their resource dependencies once. render() only updates the
    // per-frame inputs and executes the compiled graph.
    void buildFrameGraph();
    void drawGridPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats);
    void drawOverlayPass(const Camera& camera, const glm::mat4& viewProj, RenderStats* stats);
    void drawLineMesh(const GpuMesh& mesh, const glm::mat4& model, const glm::vec4& color);
    void configureMaterialUniforms(const PbrMaterial& material, RenderStats* stats);
    int pbrVariantFor(const PbrMaterial& material) const;
    bool bindPbrVariant(int variant, std::string* error);

    // Non-null after initialize(). Resources are created through it, not through gl::.
    // `ownedDevice_` exists only on the GL path; `device_` is always the one the passes use.
    rhi::Device* device_ = nullptr;
    std::unique_ptr<rhi::Device> ownedDevice_;
    // GL-only state: non-null exclusively on the GlDevice path, where it is the engine's
    // compatibility accessor (Engine::glApi()). Null on the backend-independent path.
    const GlApi* gl_ = nullptr;
    // Non-null after initialize(). Every pass states its pipeline and issues draws through it, so a
    // non-GL backend (NullDevice in tests) runs the same frame code with no function table at all.
    std::unique_ptr<rhi::CmdList> cmdList_;
    bool ready_ = false;

    // PBR variants: one program per texture-presence combination, compiled lazily. The shader keeps
    // the same math; variants remove per-material branches from the fragment hot path.
    // pbrShader_ is the default/no-texture variant and the fallback if a variant fails.
    Shader pbrShader_;
    // Frame constants (camera/sun/ambient) in one std140 block, updated once per frame.
    rhi::BufferHandle frameUniforms_{};
    rhi::BufferHandle materialUniforms_{};
    rhi::BufferHandle objectUniforms_{};
    static constexpr uint32_t kFrameBinding = 0;
    static constexpr uint32_t kMaterialBinding = 1;
    static constexpr uint32_t kObjectBinding = 2;
    static constexpr size_t kFrameBytes = 7 * 4 * sizeof(float);
    static constexpr size_t kMaterialBytes = 3 * 4 * sizeof(float);
    static constexpr size_t kObjectBytes = 2 * 16 * sizeof(float);
    static constexpr int kPbrVariantCount = 16;
    Shader pbrVariants_[kPbrVariantCount];
    std::string pbrFragmentSource_;
    int currentPbrVariant_ = -1;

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

    static constexpr int kMaxShadowCascades = 4;
    ShadowMap shadowMap_[kMaxShadowCascades];
    glm::mat4 shadowCascadeMatrices_[kMaxShadowCascades]{glm::mat4(1.0f), glm::mat4(1.0f),
                                                         glm::mat4(1.0f), glm::mat4(1.0f)};
    float shadowCascadeSplits_[kMaxShadowCascades + 1]{0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    int shadowCascadeCount_ = 0;

    // HDR scene target + the post pass that resolves it to the window. The renderer falls back to
    // an LDR direct-to-screen path if Rgba16f is unavailable; the previous frame never depended on
    // a feature the backend cannot provide.
    Shader postShader_;
    Shader bloomShader_;
    Shader bartSpatialShader_;
    Shader bartTemporalShader_;
    Shader fxaaShader_;
    Shader ssaoShader_;
    Shader ssaoBlurShader_;
    rhi::TextureHandle sceneColor_{};
    rhi::TextureHandle sceneDepth_{};
    rhi::FramebufferHandle sceneFramebuffer_{};
    // Native-resolution LDR target used only when FXAA is enabled. Post writes here; FXAA writes
    // the window. Keeping it separate avoids read/write feedback on the swapchain.
    rhi::TextureHandle ldrColor_{};
    rhi::FramebufferHandle ldrFramebuffer_{};
    bool fxaaTargetReady_ = false;
    // SSAO intermediate targets: the raw AO field rendered from scene depth and the bilaterally
    // filtered result consumed by the PBR lighting pass. Rgba16f keeps `AO` colour channels
    // plus a blur radius, so the blur can use the raw AO alpha as a distance weight.
    rhi::TextureHandle ssaoRaw_{};
    rhi::FramebufferHandle ssaoRawFramebuffer_{};
    rhi::TextureHandle ssaoFiltered_{};
    rhi::FramebufferHandle ssaoFilteredFramebuffer_{};
    // Depth-only framebuffer over sceneDepth_ for the SSAO prepass. It writes the depth texture the
    // AO generator samples, without touching scene colour; the opaque pass re-tests against it.
    rhi::FramebufferHandle ssaoDepthFramebuffer_{};
    int ssaoWidth_ = 0;
    int ssaoHeight_ = 0;
    bool ssaoTargetReady_ = false;
    bool ssaoWarned_ = false;
    // Quality the capability tier auto-resolves to on this device (0 = unavailable). Used only when
    // the requested setting is "auto"; explicit Low/Medium/High are honoured as asked.
    int capabilitySsaoQuality_ = ssao::kMedium;
    int frameSsaoQuality_ = ssao::kMedium;
    // Deterministic hemisphere kernel; generated once at construction (fixed seed).
    ssao::KernelTable ssaoKernel_ = ssao::kernelSamples();
    // Sampler unit the PBR variants bind the AO texture on (unit 8, above cascades/materials).
    static constexpr int kSsaoTextureUnit = 8;
    // Multisample companion of the scene target; resolved into sceneColor_/sceneDepth_ before post.
    rhi::FramebufferHandle msaaFramebuffer_{};
    int activeMsaaSamples_ = 1;
    bool frameResolved_ = false;
    bool hdrAttempted_ = false;
    int sceneWidth_ = 0;
    int sceneHeight_ = 0;
    // Native output size of the reconstruction target (usually the viewport).
    int bartOutputWidth_ = 0;
    int bartOutputHeight_ = 0;
    static constexpr int kBartTargets = 2;
    rhi::TextureHandle bartColor_[kBartTargets]{};
    rhi::FramebufferHandle bartFramebuffer_[kBartTargets]{};
    int bartOutputIndex_ = 0;
    bool bartHistoryReady_ = false;
    bool bartHistoryValid_ = false;
    bool bartUseHistory_ = false;
    glm::mat4 bartPreviousViewProj_{1.0f};
    bart::AdaptiveController bart_;
    bart::QualityDecision bartDecision_{};
    bart::FrameTelemetry bartTelemetry_{};
    bart::ReconstructionBackend bartBackend_ = bart::ReconstructionBackend::None;
    bool bartReconstructionReady_ = false;
    std::string bartBackendReason_;

    // Half-resolution bloom ping-pong. Transient-in-spirit; graph-owned transients arrive with a
    // graph API that can create framebuffers, so the renderer owns these explicitly for now.
    static constexpr int kBloomTargets = 2;
    rhi::TextureHandle bloomColor_[kBloomTargets]{};
    rhi::FramebufferHandle bloomFramebuffer_[kBloomTargets]{};
    int bloomWidth_ = 0;
    int bloomHeight_ = 0;

    int viewportWidth_ = 1;
    int viewportHeight_ = 1;

    RenderSettings settings_;
    ShaderSourceProvider shaderProvider_;
    TextureLookup textureLookup_;
    LodProvider lodProvider_;
    GlDeviceInfo deviceInfo_;

    // Declared once in initializeDevice(); render() only updates the frame inputs below and executes
    // the compiled order. Per-frame pointers keep the pass lambdas allocation-free.
    std::unique_ptr<rhi::RenderGraph> frameGraph_;
    const Camera* frameCamera_ = nullptr;
    const DirectionalLight* frameSun_ = nullptr;
    std::span<const PointLight> frameLights_{};
    glm::mat4 frameLightMatrix_{1.0f};
    bool frameUseShadows_ = false;
    RenderStats* frameStats_ = nullptr;
    std::vector<DrawItem> drawList_;
    // One byte per draw item, reused across frames so the culling path stops allocating per frame.
    std::vector<uint8_t> visibility_;
    GizmoOverlay gizmo_;
    AABB selectionBounds_;
    bool hasSelection_ = false;
    RenderStats lastStats_;
    // Per-object perceptual LOD decisions for the current frame (parallel to drawList_).
    std::vector<bart::PerceptualDecision> perceptualDecisions_;
    uint64_t bartFrameIndex_ = 0;
    // Advances once per render() call and tags GPU timer queries (P2-BART-2.1).
    uint64_t gpuFrameIndex_ = 0;
    float activeBartScale_ = 1.0f;
    bool bartActive_ = false;
};

}  // namespace burhan
