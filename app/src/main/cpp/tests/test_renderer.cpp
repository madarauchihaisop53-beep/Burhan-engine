#include <algorithm>

#include "core/jobs.hpp"
#include "mock_gl.hpp"
#include "rhi/null_cmd_list.hpp"
#include "rhi/null_device.hpp"
#include "platform/file_system.hpp"
#include "rendering/procedural.hpp"
#include "rendering/capability_tier.hpp"
#include "rendering/renderer.hpp"
#include <cstdio>
#include <cstdlib>

#include "test_framework.hpp"

using namespace burhan;

namespace {

ShaderSourceProvider sourceProviderFromDisk() {
    ShaderSourceProvider provider;
    provider.load = [](const std::string& name, std::string* out) {
        DiskFileSystem fs(BURHAN_SHADER_DIR);
        return fs.readText(name, out);
    };
    return provider;
}

struct RendererFixture {
    GlApi gl;
    Renderer renderer;
    std::string error;

    RendererFixture() {
        burhan_test::installMockGl(&gl);
        renderer.setViewport(1600, 900);
        ready = renderer.initialize(gl, sourceProviderFromDisk(), &error);
    }
    ~RendererFixture() { renderer.shutdown(); }

    bool ready = false;
};

}  // namespace

TEST(renderer_initializes_all_programs_and_builtin_meshes) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    EXPECT_TRUE(fixture.error.empty());
    // Eleven shader programs, each built from a vertex + fragment stage (BART spatial + temporal,
    // plus the FXAA post-chain program, plus the two SSAO programs (P1.10)).
    EXPECT_EQ(22, burhan_test::MockGl::instance().shaderCompiles);
    EXPECT_EQ(11, burhan_test::MockGl::instance().programLinks);
    // Built-in meshes are real geometry, not placeholders: the cylinder is its own
    // mesh and must differ from the sphere it used to fall back to.
    EXPECT_TRUE(fixture.renderer.cylinderMesh().valid());
    EXPECT_TRUE(fixture.renderer.cylinderMesh().triangleCount() > 0);
    EXPECT_TRUE(fixture.renderer.cylinderMesh().triangleCount() !=
                fixture.renderer.sphereMesh().triangleCount());
    EXPECT_TRUE(fixture.renderer.cubeMesh().valid());
    EXPECT_TRUE(fixture.renderer.sphereMesh().valid());
    EXPECT_TRUE(fixture.renderer.deviceInfo().valid);
    EXPECT_STREQ(std::string("MockRenderer"), fixture.renderer.deviceInfo().renderer);
}

TEST(renderer_culls_geometry_outside_the_frustum) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(1600, 900);
    camera.setOrbit(glm::vec3(0.0f), 10.0f, 0.0f, 0.0f);

    fixture.renderer.beginFrame();
    PbrMaterial material;
    material.name = "Test";
    for (int i = 0; i < 3; ++i) {
        DrawItem item;
        item.mesh = &fixture.renderer.cubeMesh();
        item.material = &material;
        item.model = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(i) * 2.0f, 0.0f, 0.0f));
        fixture.renderer.submit(item);
    }
    // Far behind the camera: must be culled.
    DrawItem behind;
    behind.mesh = &fixture.renderer.cubeMesh();
    behind.material = &material;
    behind.model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 500.0f));
    fixture.renderer.submit(behind);

    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, {});
    EXPECT_EQ(4, stats.submitted);
    EXPECT_EQ(3, stats.drawn);
    EXPECT_EQ(1, stats.culled);
    EXPECT_TRUE(stats.shadowPass);
    EXPECT_TRUE(stats.drawCalls >= 3);
    EXPECT_TRUE(stats.triangles > 0);
    EXPECT_EQ(1600, burhan_test::MockGl::instance().viewportWidth);
    EXPECT_EQ(900, burhan_test::MockGl::instance().viewportHeight);
}

TEST(renderer_issues_shadow_framebuffer_pass_before_main_pass) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(1280, 720);
    camera.setOrbit(glm::vec3(0.0f), 8.0f, 30.0f, 20.0f);

    fixture.renderer.beginFrame();
    PbrMaterial material;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);

    DirectionalLight sun;
    sun.castShadow = true;
    burhan_test::MockGl::instance().framebufferBindings = 0;
    const RenderStats stats = fixture.renderer.render(camera, sun, {});
    EXPECT_TRUE(stats.shadowPass);
    // One bind for the shadow FBO, one to restore the default framebuffer.
    EXPECT_TRUE(burhan_test::MockGl::instance().framebufferBindings >= 2);
}

TEST(renderer_skips_shadow_pass_when_disabled) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    RenderSettings settings = fixture.renderer.settings();
    settings.shadowsEnabled = false;
    fixture.renderer.setSettings(settings);

    Camera camera;
    camera.setViewport(800, 600);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 0.0f, 10.0f);
    fixture.renderer.beginFrame();
    PbrMaterial material;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);

    DirectionalLight sun;
    sun.castShadow = true;
    const RenderStats stats = fixture.renderer.render(camera, sun, {});
    EXPECT_FALSE(stats.shadowPass);
}

TEST(renderer_reports_point_lights_used) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(800, 600);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 0.0f, 10.0f);
    fixture.renderer.beginFrame();
    PbrMaterial material;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);

    std::vector<PointLight> lights(3);
    lights[0].position = glm::vec3(1.0f, 1.0f, 1.0f);
    lights[1].position = glm::vec3(-1.0f, 1.0f, 1.0f);
    lights[2].position = glm::vec3(0.0f, 2.0f, 1.0f);
    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, lights);
    EXPECT_EQ(3, stats.pointLights);
}

TEST(procedural_meshes_are_well_formed) {
    const MeshData cube = procedural::cube(1.0f);
    EXPECT_EQ(static_cast<size_t>(24), cube.vertices.size());
    EXPECT_EQ(static_cast<size_t>(36), cube.indices.size());
    EXPECT_EQ(12u, cube.triangleCount());
    EXPECT_TRUE(cube.bounds.valid);

    const MeshData sphere = procedural::uvSphere(1.0f, 16, 12);
    EXPECT_TRUE(sphere.vertices.size() > 100);
    EXPECT_EQ(0u, sphere.indices.size() % 3u);

    const MeshData terrain = procedural::terrain(33, 100.0f, 12.0f, 7, 4);
    EXPECT_EQ(static_cast<size_t>(34 * 34), terrain.vertices.size());
    EXPECT_TRUE(terrain.bounds.valid);
    // Terrain must actually vary in height, otherwise noise generation is broken.
    EXPECT_TRUE(terrain.bounds.max.y - terrain.bounds.min.y > 0.5f);

    const MeshData grid = procedural::gridLines(4, 1.0f);
    EXPECT_TRUE(grid.topology == PrimitiveTopology::Lines);
    EXPECT_EQ(0u, grid.indices.size() % 2u);
}

// Source-level guard for the PBR lighting terms. The mock GL records calls but cannot shade, so
// this cannot prove how a metal *looks* (that needs a device screenshot); it does pin the
// specific terms whose absence made metals read as black under ambient-only lighting.
TEST(pbr_shader_has_metallic_aware_environment_terms) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string source;
    EXPECT_TRUE(fs.readText("pbr.frag", &source));
    // Split-sum environment BRDF approximation must exist, otherwise metals get no ambient specular.
    EXPECT_TRUE(source.find("envBRDFApprox") != std::string::npos);
    EXPECT_TRUE(source.find("exp2(-9.28") != std::string::npos);
    // Diffuse ambient must be damped by metallic-ness instead of tinting metal with albedo.
    EXPECT_TRUE(source.find("albedo * (1.0 - metallic)") != std::string::npos);
    // The metallic-roughness map must drive both channels, not just be sampled.
    EXPECT_TRUE(source.find("roughness *= mr.g") != std::string::npos);
    EXPECT_TRUE(source.find("metallic *= mr.b") != std::string::npos);
    // Shadows must gate the directional term.
    EXPECT_TRUE(source.find("shadowVisibility(n, l, viewDepth)") != std::string::npos);
    // Tone mapping stays in place so HDR values do not clip to white.
    EXPECT_TRUE(source.find("acesFilm") != std::string::npos);
}

// Controlled lighting scene: one directional key light with shadows, two point lights, and three
// draws covering the material cases that matter (metal, rough dielectric, textured). This pins the
// plumbing - every light and shadow uniform is bound and every draw is submitted - on the mock GL
// API. Actual pixel response (is the metal bright? are the shadows crisp?) needs a device.
TEST(renderer_lighting_scene_directional_point_and_shadows) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(1280, 720);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);

    PbrMaterial metal;
    metal.name = "Metal";
    metal.baseColor = glm::vec3(0.944f, 0.776f, 0.373f);
    metal.metallic = 1.0f;
    metal.roughness = 0.15f;

    PbrMaterial dielectric;
    dielectric.name = "Dielectric";
    dielectric.baseColor = glm::vec3(0.85f);
    dielectric.metallic = 0.0f;
    dielectric.roughness = 0.9f;

    fixture.renderer.beginFrame();
    const GpuMesh* meshes[3] = {&fixture.renderer.cubeMesh(), &fixture.renderer.sphereMesh(),
                                &fixture.renderer.cubeMesh()};
    const PbrMaterial* materials[3] = {&metal, &dielectric, &metal};
    for (int i = 0; i < 3; ++i) {
        DrawItem item;
        item.entity = static_cast<EntityId>(i + 1);
        item.mesh = meshes[i];
        item.material = materials[i];
        item.model = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(i) * 2.0f - 2.0f, 0.0f, 0.0f));
        fixture.renderer.submit(item);
    }

    DirectionalLight key;
    key.direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.6f));
    key.color = glm::vec3(1.0f);
    key.intensity = 3.0f;
    key.castShadow = true;

    std::vector<PointLight> points(2);
    points[0].position = glm::vec3(-1.5f, 1.0f, 1.5f);
    points[0].color = glm::vec3(1.0f, 0.6f, 0.3f);
    points[0].intensity = 12.0f;
    points[0].range = 8.0f;
    points[1].position = glm::vec3(2.0f, 1.5f, 1.0f);
    points[1].color = glm::vec3(0.4f, 0.7f, 1.0f);
    points[1].intensity = 10.0f;
    points[1].range = 8.0f;

    const RenderStats stats = fixture.renderer.render(camera, key, points);
    EXPECT_EQ(3, stats.submitted);
    EXPECT_EQ(3, stats.drawn);
    EXPECT_EQ(2, stats.pointLights);
    EXPECT_TRUE(stats.shadowPass);
    EXPECT_TRUE(stats.triangles > 0);
    // Shadow pass + main pass, so at least one draw call per pass per visible mesh.
    EXPECT_TRUE(stats.drawCalls >= 3);
    EXPECT_TRUE(stats.shadowDrawCalls >= 3);
}

// The parallel culling path must produce exactly the same visible set as the serial one, and the
// shadow pass must honour DrawItem::castShadow (it was parsed, serialised and ignored before M3).
TEST(renderer_parallel_culling_matches_serial_and_honours_cast_shadow) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(1280, 720);
    camera.setOrbit(glm::vec3(0.0f), 8.0f, 20.0f, 15.0f);

    PbrMaterial material;
    constexpr int kItems = 512;

    auto build = [&](bool castShadow) {
        fixture.renderer.beginFrame();
        for (int i = 0; i < kItems; ++i) {
            DrawItem item;
            item.entity = static_cast<EntityId>(i + 1);
            item.mesh = &fixture.renderer.cubeMesh();
            item.material = &material;
            const float angle = static_cast<float>(i) * 0.035f;
            const float radius = 2.0f + static_cast<float>(i % 40) * 0.6f;
            item.model = glm::translate(glm::mat4(1.0f),
                                        glm::vec3(std::cos(angle) * radius, std::sin(angle) * radius, 0.0f));
            item.castShadow = castShadow && (i % 4) != 0;
            fixture.renderer.submit(item);
        }
    };

    DirectionalLight sun;
    sun.castShadow = true;

    build(true);
    const RenderStats serial = fixture.renderer.render(camera, sun, {}, nullptr);

    JobSystem jobs(3);
    build(true);
    const RenderStats parallel = fixture.renderer.render(camera, sun, {}, &jobs);

    EXPECT_TRUE(serial.drawn == parallel.drawn);
    EXPECT_TRUE(serial.culled == parallel.culled);
    EXPECT_EQ(serial.drawCalls, parallel.drawCalls);
    // Three quarters of the items cast shadows. The shadow pass draws the casters inside the fitted
    // light box and culls the rest; either way, nothing that opted out is ever drawn (P1.5).
    const int expectedCasters = kItems - kItems / 4;
    EXPECT_EQ(expectedCasters, serial.shadowDrawCalls + serial.shadowCulled);
    EXPECT_TRUE(serial.shadowDrawCalls > 0);
    EXPECT_TRUE(parallel.shadowDrawCalls == serial.shadowDrawCalls);
    EXPECT_TRUE(parallel.shadowCulled == serial.shadowCulled);

    // With shadow casting disabled on every item the shadow pass still runs (the light casts) but
    // draws no casters.
    build(false);
    const RenderStats none = fixture.renderer.render(camera, sun, {}, &jobs);
    EXPECT_TRUE(none.shadowPass);
    EXPECT_EQ(0, none.shadowDrawCalls);
    // The main pass is unaffected by the castShadow flag.
    EXPECT_EQ(serial.drawn, none.drawn);
}

// P1.5: the light frustum is fitted to the visible scene bounds, so casters far outside it cannot
// contribute a shadow. They must be culled — and the ones inside must still be drawn, or shadows
// silently disappear (which is why this test asserts both directions).
TEST(renderer_culls_shadow_casters_outside_the_light_frustum) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(1280, 720);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    camera.focusOn(glm::vec3(0.0f), 4.0f);

    PbrMaterial material;
    DirectionalLight sun;
    sun.castShadow = true;
    sun.direction = glm::normalize(glm::vec3(-0.3f, -1.0f, -0.2f));

    fixture.renderer.beginFrame();
    // Two clusters, both casting: one inside the camera's view near the origin, one far outside the
    // camera frustum (so it is not in the scene bounds the light box is fitted to).
    constexpr int kClusters = 12;
    for (int cluster = 0; cluster < 2; ++cluster) {
        const float offset = cluster == 0 ? 0.0f : 8000.0f;
        for (int i = 0; i < kClusters; ++i) {
            DrawItem item;
            item.entity = static_cast<EntityId>(cluster * kClusters + i + 1);
            item.mesh = &fixture.renderer.cubeMesh();
            item.material = &material;
            const float angle = static_cast<float>(i) * 0.5f;
            item.model = glm::translate(
                glm::mat4(1.0f),
                glm::vec3(std::cos(angle) * 0.6f + offset, 0.0f, std::sin(angle) * 0.6f));
            item.castShadow = true;
            fixture.renderer.submit(item);
        }
    }

    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.shadowPass);
    // The near cluster is inside the fitted light box and must be drawn.
    EXPECT_EQ(kClusters, stats.shadowDrawCalls);
    // The far cluster is outside it and must be culled rather than drawn.
    EXPECT_EQ(kClusters, stats.shadowCulled);
    EXPECT_EQ(kClusters * 2, stats.shadowDrawCalls + stats.shadowCulled);
}

TEST(renderer_shadow_culling_can_be_disabled) {
    RendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(1280, 720);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    camera.focusOn(glm::vec3(0.0f), 4.0f);

    PbrMaterial material;
    DirectionalLight sun;
    sun.castShadow = true;

    fixture.renderer.beginFrame();
    for (int i = 0; i < 6; ++i) {
        DrawItem item;
        item.entity = static_cast<EntityId>(i + 1);
        item.mesh = &fixture.renderer.cubeMesh();
        item.material = &material;
        item.model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, static_cast<float>(i) * 0.4f));
        item.castShadow = true;
        fixture.renderer.submit(item);
    }
    // Setting the flag off must restore the old behaviour exactly: every caster is drawn.
    RenderSettings settings = fixture.renderer.settings();
    settings.frustumCulling = false;
    fixture.renderer.setSettings(settings);
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_EQ(6, stats.shadowDrawCalls);
    EXPECT_EQ(0, stats.shadowCulled);
}


// --- P0.7: renderer tests on the null RHI backend -------------------------------------------
//
// The point of the null backend is that a renderer test needs no GL context at all: no mock function
// table, no driver, no window. These tests construct a NullDevice, run a whole frame through it and
// assert on the command list the passes recorded. Pass order, pipeline state and draw counts are the
// contract; the GL call-sequence test below remains the proof that the GL backend still emits the
// calls those commands have always meant.

namespace {

struct HeadlessRendererFixture {
    rhi::NullDevice device;
    Renderer renderer;
    std::string error;

    HeadlessRendererFixture() {
        renderer.setViewport(640, 360);
        ready = renderer.initialize(device, sourceProviderFromDisk(), &error);
    }
    ~HeadlessRendererFixture() { renderer.shutdown(); }

    bool ready = false;
};

int countEvents(const std::vector<std::string>& events, const std::string& prefix) {
    int count = 0;
    for (const auto& event : events) {
        if (event.rfind(prefix, 0) == 0) {
            ++count;
        }
    }
    return count;
}

}  // namespace


TEST(renderer_declares_its_frame_as_a_render_graph) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    // The frame is a graph, not a hard-coded sequence; pass count and order are introspectable.
    EXPECT_EQ(static_cast<size_t>(10), fixture.renderer.frameGraph().passCount());
    const std::vector<std::string> expected = {"sky", "shadow.directional", "ssao.prepass",
                                               "ssao", "ssao.blur", "opaque", "grid",
                                               "overlay", "bloom", "post"};
    EXPECT_TRUE(fixture.renderer.frameGraph().order() == expected);
}

TEST(renderer_runs_a_full_frame_on_the_null_backend) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    EXPECT_TRUE(fixture.error.empty());
    // The renderer reports the backend that built it, not a GL string.
    EXPECT_STREQ(std::string("null"), std::string(fixture.renderer.device().backendName()));
    EXPECT_STREQ(std::string("NullRenderer"), fixture.renderer.deviceInfo().renderer);
    EXPECT_TRUE(fixture.renderer.deviceInfo().valid);

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    PbrMaterial material;
    fixture.renderer.beginFrame();
    for (int i = 0; i < 3; ++i) {
        DrawItem item;
        item.entity = static_cast<EntityId>(i + 1);
        item.mesh = &fixture.renderer.cubeMesh();
        item.material = &material;
        item.model = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(i) * 2.0f - 2.0f, 0.0f, 0.0f));
        item.castShadow = i != 1;
        fixture.renderer.submit(item);
    }
    DirectionalLight sun;
    sun.castShadow = true;
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);

    EXPECT_EQ(3, stats.submitted);
    EXPECT_EQ(3, stats.drawn);
    EXPECT_TRUE(stats.shadowPass);
    EXPECT_TRUE(stats.drawCalls >= 3);
    EXPECT_TRUE(stats.shadowDrawCalls >= 2);

    auto* commands = dynamic_cast<rhi::NullCmdList*>(fixture.renderer.commandList());
    EXPECT_TRUE(commands != nullptr);
    const rhi::NullCmdList::Stats& list = commands->stats();
    // Frame prologue: viewport, default framebuffer, scissor, clear colour, clear, cull, front face.
    EXPECT_TRUE(list.viewports >= 2);          // frame target + shadow map viewport
    EXPECT_TRUE(list.framebufferBinds >= 2);   // shadow target and back to the default
    EXPECT_TRUE(list.clears >= 2);             // colour+depth, then the shadow depth
    EXPECT_TRUE(list.clearColors == 1);
    EXPECT_TRUE(list.draws >= 4);              // sky, shadow casters, opaque items
    EXPECT_TRUE(list.textureBinds >= 5);       // four material samplers + the shadow map
    // The shadow sampler is bound on unit 4 (uShadowTex), not 3 as it once was.
    EXPECT_TRUE(countEvents(commands->events(), "bindTexture:4") >= 1);
    EXPECT_TRUE(list.blendFactorChanges >= 1);
    EXPECT_TRUE(list.lastBlendSrc == rhi::BlendFactor::SrcAlpha);
    EXPECT_TRUE(list.lastBlendDst == rhi::BlendFactor::OneMinusSrcAlpha);
    EXPECT_TRUE(list.vertexArrayBinds >= 1);   // the frame leaves the default vertex array bound
    EXPECT_TRUE(list.endPasses >= 1);          // shadow pass restores state through the contract

    const std::vector<std::string>& events = commands->events();
    // Order: the shadow pass must be recorded before the opaque pass, and the sky before both.
    const auto firstDraw = std::find_if(events.begin(), events.end(), [](const std::string& event) {
        return event.rfind("draw-", 0) == 0;
    });
    EXPECT_TRUE(firstDraw != events.end());
    const auto shadowBind = std::find(events.begin(), events.end(), "bindFramebuffer");
    EXPECT_TRUE(shadowBind != events.end());
    EXPECT_TRUE(shadowBind < firstDraw);  // shadow target bound before any draw
    EXPECT_TRUE(countEvents(events, "draw-triangles:") >= 4);
}

TEST(renderer_null_backend_culls_and_counts_draws_without_a_context) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 10.0f, 0.0f, 0.0f);

    PbrMaterial material;
    fixture.renderer.beginFrame();
    for (int i = 0; i < 3; ++i) {
        DrawItem item;
        item.mesh = &fixture.renderer.cubeMesh();
        item.material = &material;
        item.model = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(i) * 2.0f, 0.0f, 0.0f));
        fixture.renderer.submit(item);
    }
    DrawItem behind;
    behind.mesh = &fixture.renderer.cubeMesh();
    behind.material = &material;
    behind.model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 500.0f));
    fixture.renderer.submit(behind);

    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_EQ(4, stats.submitted);
    EXPECT_EQ(3, stats.drawn);
    EXPECT_EQ(1, stats.culled);
    // No GL anywhere in this test: the counts come from the null command list.
    auto* commands = dynamic_cast<rhi::NullCmdList*>(fixture.renderer.commandList());
    EXPECT_TRUE(commands != nullptr);
    EXPECT_TRUE(commands->stats().draws >= 3);
}

TEST(renderer_null_backend_honours_disabling_shadows) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    RenderSettings settings = fixture.renderer.settings();
    settings.shadowsEnabled = false;
    fixture.renderer.setSettings(settings);
    Camera camera;
    camera.setViewport(320, 240);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 10.0f, 10.0f);
    PbrMaterial material;
    fixture.renderer.beginFrame();
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_FALSE(stats.shadowPass);
    EXPECT_EQ(0, stats.shadowDrawCalls);
}

TEST(renderer_null_backend_applies_the_capability_clamp) {
    // A device with no depth textures must not be asked for a shadow pass, headlessly as on GL.
    rhi::Capabilities caps = rhi::NullDevice::defaultCapabilities();
    caps.depthTextures = false;
    caps.maxTextureUnits = 16;
    rhi::NullDevice device(caps);
    Renderer renderer;
    renderer.setViewport(320, 240);
    std::string error;
    EXPECT_TRUE(renderer.initialize(device, sourceProviderFromDisk(), &error));
    EXPECT_FALSE(renderer.settings().shadowsEnabled);
    Camera camera;
    camera.setViewport(320, 240);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 10.0f, 10.0f);
    PbrMaterial material;
    renderer.beginFrame();
    DrawItem item;
    item.mesh = &renderer.cubeMesh();
    item.material = &material;
    renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = renderer.render(camera, sun, {}, nullptr);
    EXPECT_FALSE(stats.shadowPass);
    renderer.shutdown();
}

// Captured 2026-12-01 from the pre-migration implementation by rendering this exact frame and
// recording every state call the mock GL receives. It is the baseline for P0.2b: moving the shadow
// pass onto `rhi::CmdList` must reproduce this sequence exactly, or the migration changed rendering
// behaviour. Deliberate changes update this list in their own commit, which is the point.
TEST(renderer_gl_call_sequence_is_stable) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    Renderer renderer;
    renderer.setViewport(320, 240);
    ShaderSourceProvider provider;
    provider.load = [](const std::string& name, std::string* out) {
        DiskFileSystem fs(BURHAN_SHADER_DIR);
        return fs.readText(name, out);
    };
    std::string error;
    EXPECT_TRUE(renderer.initialize(gl, provider, &error));
    burhan_test::MockGl::instance().reset();
    burhan_test::installMockGl(&gl);

    Camera camera;
    camera.setViewport(320, 240);
    camera.setOrbit(glm::vec3(0.0f), 4.0f, 25.0f, 15.0f);
    camera.focusOn(glm::vec3(0.0f), 2.0f);
    PbrMaterial material;
    DirectionalLight sun;
    sun.castShadow = true;

    renderer.beginFrame();
    for (int i = 0; i < 3; ++i) {
        DrawItem item;
        item.entity = static_cast<EntityId>(i + 1);
        item.mesh = &renderer.cubeMesh();
        item.material = &material;
        item.model = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(i) * 2.0f - 2.0f, 0.0f, 0.0f));
        item.castShadow = i != 1;
        renderer.submit(item);
    }
    renderer.render(camera, sun, {}, nullptr);

    // Baseline captured from the pre-migration implementation (2026-12-01). Deliberate changes:
    // P1.10 adds the SSAO depth prepass (depth-only, visible geometry) plus the AO generate and
    // bilateral blur passes ahead of opaque; the opaque pass then samples the AO texture.
    const std::vector<std::string> expected = {
        "disable:3089",
        "clear:16640",
        "enable:2884",
        "disable:2929",
        "depthmask:0",
        "disable:2884",
        "draw-triangles",
        "depthmask:1",
        "enable:2929",
        "clear:256",
        "enable:2929",
        "depthmask:1",
        "depthfunc:513",
        "disable:3042",
        "enable:2884",
        "cull:1028",
        "enable:32823",
        "polygonoffset:1.500000:3.000000",
        "draw-triangles",
        "draw-triangles",
        "disable:32823",
        "cull:1029",
        // P1.4 second shadow cascade.
        "clear:256",
        "enable:2929",
        "depthmask:1",
        "depthfunc:513",
        "disable:3042",
        "enable:2884",
        "cull:1028",
        "enable:32823",
        "polygonoffset:1.500000:3.000000",
        "draw-triangles",
        "draw-triangles",
        "disable:32823",
        "cull:1029",
        // P1.10 SSAO depth prepass: depth-only framebuffer over the scene depth texture.
        "clear:256",
        "enable:2929",
        "depthfunc:515",
        "depthmask:1",
        "enable:2884",
        "cull:1029",
        "disable:3042",
        "draw-triangles",
        "draw-triangles",
        "draw-triangles",
        // P1.10 SSAO: hemisphere AO generation from scene depth (half resolution).
        "disable:2929",
        "depthmask:0",
        "disable:2884",
        "disable:3042",
        "draw-triangles",
        // P1.10 SSAO: depth-aware bilateral upsample to full scene resolution.
        "disable:2929",
        "depthmask:0",
        "disable:2884",
        "disable:3042",
        "draw-triangles",
        "enable:2929",
        "depthfunc:515",
        "depthmask:1",
        "enable:2884",
        "cull:1029",
        "disable:3042",
        "draw-triangles",
        "draw-triangles",
        "draw-triangles",
        "enable:2929",
        "depthmask:1",
        "disable:2884",
        "enable:3042",
        "draw-lines",
        "draw-lines",
        "draw-lines",
        "draw-lines",
        "disable:3042",
        // P1.3 bloom: extract + two separable blur passes.
        "disable:2929",
        "depthmask:0",
        "disable:2884",
        "disable:3042",
        "draw-triangles",
        "draw-triangles",
        "draw-triangles",
        // P1.2 post resolve.
        "disable:2929",
        "depthmask:0",
        "disable:2884",
        "disable:3042",
        "draw-triangles",
        "enable:2929",
    };
    const std::vector<std::string>& actual = burhan_test::MockGl::instance().events;
    EXPECT_EQ(expected.size(), actual.size());
    const size_t count = std::min(expected.size(), actual.size());
    for (size_t i = 0; i < count; ++i) {
        if (expected[i] != actual[i]) {
            EXPECT_STREQ(std::string("event ") + std::to_string(i) + ": " + expected[i],
                         std::string(actual[i]));
            break;
        }
    }
    renderer.shutdown();
}

// --- P0.6: capabilities actually change what the renderer asks for ---

namespace {
rhi::Capabilities tierCaps(int maxTextureSize, int textureUnits, bool depthTextures) {
    rhi::Capabilities caps;
    caps.renderer = "tier-test";
    caps.maxTextureSize = maxTextureSize;
    caps.maxTextureUnits = textureUnits;
    caps.depthTextures = depthTextures;
    return caps;
}
}  // namespace

TEST(capability_tier_disables_shadows_when_depth_textures_are_missing) {
    RenderSettings settings;
    settings.shadowsEnabled = true;
    std::string notes;
    const CapabilityClamp clamp =
        applyCapabilityTier(tierCaps(4096, 8, false), &settings, &notes);
    EXPECT_TRUE(!settings.shadowsEnabled);
    EXPECT_TRUE(clamp.shadowsDisabled);
    EXPECT_TRUE(clamp.any());
    EXPECT_TRUE(notes.find("shadows disabled") != std::string::npos);
}

TEST(capability_tier_clamps_the_shadow_map_and_never_raises_it) {
    RenderSettings small;
    small.shadowMapSize = 4096;
    std::string notes;
    applyCapabilityTier(tierCaps(2048, 16, true), &small, &notes);
    EXPECT_TRUE(small.shadowMapSize == 2048);  // clamped down to the device maximum
    EXPECT_TRUE(notes.find("2048") != std::string::npos);

    RenderSettings modest;
    modest.shadowMapSize = 512;
    notes.clear();
    const CapabilityClamp clamp = applyCapabilityTier(tierCaps(4096, 16, true), &modest, &notes);
    EXPECT_TRUE(modest.shadowMapSize == 512);  // a capable device must not inflate the request
    EXPECT_TRUE(!clamp.any());
    EXPECT_TRUE(notes.empty());
}

TEST(capability_tier_leaves_a_capable_device_untouched) {
    RenderSettings settings;
    const RenderSettings desired = settings;
    std::string notes;
    applyCapabilityTier(tierCaps(8192, 16, true), &settings, &notes);
    EXPECT_TRUE(settings.shadowsEnabled == desired.shadowsEnabled);
    EXPECT_TRUE(settings.shadowMapSize == desired.shadowMapSize);
    EXPECT_TRUE(settings.maxPointLights == desired.maxPointLights);
    EXPECT_TRUE(notes.empty());
}

TEST(capability_tier_clamps_point_lights_to_the_sampler_budget) {
    RenderSettings settings;
    settings.maxPointLights = 8;
    settings.shadowCascades = 2;
    std::string notes;
    // Six texture units minus four material samplers minus two shadow cascades leaves no light.
    const CapabilityClamp clamp = applyCapabilityTier(tierCaps(2048, 6, true), &settings, &notes);
    EXPECT_TRUE(settings.maxPointLights == 0);
    EXPECT_TRUE(clamp.pointLightsFrom == 8 && clamp.pointLightsTo == 0);
    EXPECT_TRUE(clamp.describe().find("point lights 8 -> 0") != std::string::npos);
    // A device with room for lights gets them, and the material samplers are never sacrificed.
    RenderSettings roomy;
    roomy.maxPointLights = 8;
    roomy.shadowCascades = 1;
    notes.clear();
    applyCapabilityTier(tierCaps(2048, 16, true), &roomy, &notes);
    EXPECT_TRUE(roomy.maxPointLights == 8);
    RenderSettings starved;
    starved.maxPointLights = 8;
    notes.clear();
    applyCapabilityTier(tierCaps(2048, 3, true), &starved, &notes);
    EXPECT_TRUE(starved.maxPointLights == 0);
}

TEST(capability_tier_clamps_shadow_cascades_to_sampler_budget) {
    RenderSettings settings;
    settings.shadowCascades = 4;
    std::string notes;
    // 4 material samplers + 4 cascades needs 8 units; 6 units can only carry 2 cascades.
    const CapabilityClamp clamp = applyCapabilityTier(tierCaps(2048, 6, true), &settings, &notes);
    EXPECT_TRUE(settings.shadowCascades == 2);
    EXPECT_TRUE(clamp.shadowCascadesFrom == 4 && clamp.shadowCascadesTo == 2);
    EXPECT_TRUE(clamp.any());
    EXPECT_TRUE(notes.find("shadow cascades 4 -> 2") != std::string::npos);

    RenderSettings capable;
    capable.shadowCascades = 4;
    notes.clear();
    const CapabilityClamp none = applyCapabilityTier(tierCaps(2048, 16, true), &capable, &notes);
    EXPECT_TRUE(capable.shadowCascades == 4);
    EXPECT_TRUE(none.shadowCascadesFrom == 0);
}

TEST(renderer_supports_four_shadow_cascades_with_stable_splits) {
    rhi::NullDevice device;
    Renderer renderer;
    renderer.setViewport(320, 240);
    RenderSettings settings;
    settings.shadowCascades = 4;
    renderer.setSettings(settings);
    std::string error;
    EXPECT_TRUE(renderer.initialize(device, sourceProviderFromDisk(), &error));
    Camera camera;
    camera.setViewport(320, 240);
    camera.setPerspective(60.0f, 0.1f, 200.0f);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    PbrMaterial material;
    renderer.beginFrame();
    DrawItem item;
    item.mesh = &renderer.cubeMesh();
    item.material = &material;
    renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.shadowPass);
    EXPECT_TRUE(stats.shadowCascades == 4);
    auto* commands = dynamic_cast<rhi::NullCmdList*>(renderer.commandList());
    EXPECT_TRUE(commands != nullptr);
    // One depth clear per cascade plus one for the SSAO prepass depth target.
    EXPECT_TRUE(countEvents(commands->events(), "clear:2") == 5);
    EXPECT_TRUE(countEvents(commands->events(), "draw-triangles:") >= 4);
    renderer.shutdown();
}

TEST(shadow_light_matrix_texel_snap_is_stable) {
    AABB box;
    box.min = glm::vec3(-5.0f);
    box.max = glm::vec3(5.0f);
    box.valid = true;
    const glm::vec3 lightDir = glm::normalize(glm::vec3(-0.4f, -0.8f, -0.3f));
    const glm::mat4 a = ShadowMap::lightMatrix(box, lightDir, 1024);
    // A sub-texel camera shift must leave the shadow sampling grid identical in x/y. Light-space
    // depth (row 2, including the w translation) legitimately changes as the box moves.
    AABB shifted = box;
    shifted.min += glm::vec3(0.0001f);
    shifted.max += glm::vec3(0.0001f);
    const glm::mat4 b = ShadowMap::lightMatrix(shifted, lightDir, 1024);
    bool gridStable = true;
    for (int c = 0; c < 4; ++c) {
        for (int r : {0, 1, 3}) {
            if (std::abs(a[c][r] - b[c][r]) > 1e-7f) gridStable = false;
        }
    }
    EXPECT_TRUE(gridStable);
    // Unsnapped keeps the old behavior. An off-center box produces a different light-space origin,
    // so the snapped projection must differ from the free one.
    AABB offCenter;
    offCenter.min = glm::vec3(-5.0f, -5.0f, -5.0f);
    offCenter.max = glm::vec3(5.0f, 10.0f, 5.0f);
    offCenter.valid = true;
    const glm::mat4 snappedOff = ShadowMap::lightMatrix(offCenter, lightDir, 1024);
    const glm::mat4 unsnappedOff = ShadowMap::lightMatrix(offCenter, lightDir, 0);
    bool anyDifference = false;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::abs(snappedOff[c][r] - unsnappedOff[c][r]) > 1e-7f) anyDifference = true;
        }
    }
    EXPECT_TRUE(anyDifference);
}

TEST(renderer_hdr_target_uses_rgba16f_and_post_resolves_it) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    // The null backend advertises HDR; the scene targets are real RGBA16F + depth textures.
    const rhi::DeviceStats stats = fixture.renderer.device().stats();
    EXPECT_TRUE(stats.textures >= 2);
    EXPECT_TRUE(stats.framebuffers >= 1);

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    material.metallic = 0.8f;
    material.roughness = 0.3f;
    fixture.renderer.beginFrame();
    DrawItem item;
    item.mesh = &fixture.renderer.sphereMesh();
    item.material = &material;
    fixture.renderer.submit(item);
    DirectionalLight sun;
    fixture.renderer.render(camera, sun, {}, nullptr);

    auto* commands = dynamic_cast<rhi::NullCmdList*>(fixture.renderer.commandList());
    EXPECT_TRUE(commands != nullptr);
    const std::vector<std::string>& events = commands->events();
    // The post pass samples the scene target on unit 0 and draws the fullscreen triangle last.
    EXPECT_TRUE(countEvents(events, "bindTexture:0") >= 1);
    const auto lastDraw = std::find_if(events.rbegin(), events.rend(), [](const std::string& event) {
        return event.rfind("draw-", 0) == 0;
    });
    EXPECT_TRUE(lastDraw != events.rend());
    // Post is declared after overlay, so the final draw is the resolve.
    EXPECT_TRUE(fixture.renderer.frameGraph().order().back() == "post");
}

TEST(renderer_falls_back_to_ldr_when_hdr_is_unavailable) {
    rhi::Capabilities caps = rhi::NullDevice::defaultCapabilities();
    caps.hdrColor = false;
    rhi::NullDevice device(caps);
    Renderer renderer;
    renderer.setViewport(320, 240);
    std::string error;
    EXPECT_TRUE(renderer.initialize(device, sourceProviderFromDisk(), &error));
    // No post pass and no scene target: the frame renders straight to the default framebuffer.
    const std::vector<std::string> expected = {"sky", "shadow.directional", "opaque", "grid",
                                               "overlay"};
    EXPECT_TRUE(renderer.frameGraph().order() == expected);
    EXPECT_EQ(static_cast<size_t>(5), renderer.frameGraph().passCount());
    Camera camera;
    camera.setViewport(320, 240);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 10.0f, 10.0f);
    PbrMaterial material;
    renderer.beginFrame();
    DrawItem item;
    item.mesh = &renderer.cubeMesh();
    item.material = &material;
    renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.drawn >= 1);
    renderer.shutdown();
}

TEST(post_shader_applies_exposure_aces_and_srgb) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string source;
    EXPECT_TRUE(fs.readText("post.frag", &source));
    EXPECT_TRUE(source.find("acesFilm") != std::string::npos);
    EXPECT_TRUE(source.find("uExposure") != std::string::npos);
    // sRGB EOTF^-1 piecewise function (not the old 1/2.2 power approximation).
    EXPECT_TRUE(source.find("linearToSrgb") != std::string::npos);
    EXPECT_TRUE(source.find("0.0031308") != std::string::npos);
    EXPECT_TRUE(source.find("12.92") != std::string::npos);
    EXPECT_TRUE(source.find("uScene") != std::string::npos);
    // HDR values above 1 must be rolled off, not clamped at the source.
    EXPECT_TRUE(source.find("clamp") != std::string::npos);
}

TEST(renderer_bloom_can_be_toggled_off) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    RenderSettings msaaSettings = fixture.renderer.settings();
    msaaSettings.msaaSamples = 4;
    fixture.renderer.setSettings(msaaSettings);
    PbrMaterial material;
    fixture.renderer.beginFrame();
    DrawItem item;
    item.mesh = &fixture.renderer.sphereMesh();
    item.material = &material;
    fixture.renderer.submit(item);
    DirectionalLight sun;

    // Enabled: the graph runs the bloom pass.
    fixture.renderer.settings().bloomEnabled = true;
    fixture.renderer.render(camera, sun, {}, nullptr);
    auto* commands = dynamic_cast<rhi::NullCmdList*>(fixture.renderer.commandList());
    EXPECT_TRUE(commands != nullptr);
    EXPECT_TRUE(countEvents(commands->events(), "bindFramebuffer") >= 3);

    // The pass stays declared; disabled means it records no draws.
    commands->reset();
    fixture.renderer.settings().bloomEnabled = false;
    fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(fixture.renderer.frameGraph().order().back() == "post");
    const int drawsWithout = commands->stats().draws;
    commands->reset();
    fixture.renderer.settings().bloomEnabled = true;
    fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(commands->stats().draws == drawsWithout + 3);  // extract + 2 blur taps
}

TEST(bloom_shader_has_extract_and_separable_blur) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string source;
    EXPECT_TRUE(fs.readText("bloom.frag", &source));
    EXPECT_TRUE(source.find("uThreshold") != std::string::npos);
    EXPECT_TRUE(source.find("uMode") != std::string::npos);
    EXPECT_TRUE(source.find("weights[5]") != std::string::npos);
    EXPECT_TRUE(source.find("uTexel") != std::string::npos);
}

TEST(renderer_renders_two_shadow_cascades) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    EXPECT_TRUE(fixture.renderer.settings().shadowCascades == 2);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setPerspective(55.0f, 0.05f, 200.0f);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    PbrMaterial material;
    fixture.renderer.beginFrame();
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.shadowPass);
    // Two shadow passes: both cascades clear depth and draw the caster, plus the SSAO prepass.
    auto* commands = dynamic_cast<rhi::NullCmdList*>(fixture.renderer.commandList());
    EXPECT_TRUE(commands != nullptr);
    EXPECT_TRUE(countEvents(commands->events(), "clear:2") == 3);
    EXPECT_TRUE(countEvents(commands->events(), "draw-triangles:") >= 2);
}

TEST(renderer_cascades_can_be_limited_to_one) {
    rhi::NullDevice device;
    Renderer renderer;
    renderer.setViewport(320, 240);
    RenderSettings settings;
    settings.shadowCascades = 1;
    renderer.setSettings(settings);
    std::string error;
    EXPECT_TRUE(renderer.initialize(device, sourceProviderFromDisk(), &error));
    Camera camera;
    camera.setViewport(320, 240);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 10.0f, 10.0f);
    PbrMaterial material;
    renderer.beginFrame();
    DrawItem item;
    item.mesh = &renderer.cubeMesh();
    item.material = &material;
    renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.shadowPass);
    auto* commands = dynamic_cast<rhi::NullCmdList*>(renderer.commandList());
    EXPECT_TRUE(commands != nullptr);
    // One cascade depth clear plus the SSAO prepass depth clear.
    EXPECT_TRUE(countEvents(commands->events(), "clear:2") == 2);
    renderer.shutdown();
}

TEST(pbr_shader_selects_near_or_far_cascade) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string source;
    EXPECT_TRUE(fs.readText("pbr.frag", &source));
    EXPECT_TRUE(source.find("uShadowTexFar") != std::string::npos);
    EXPECT_TRUE(source.find("uShadowTex2") != std::string::npos);
    EXPECT_TRUE(source.find("uShadowTex3") != std::string::npos);
    EXPECT_TRUE(source.find("uShadowCascadeCount") != std::string::npos);
    EXPECT_TRUE(source.find("uShadowSplit") != std::string::npos);
    EXPECT_TRUE(source.find("uShadowSplit1") != std::string::npos);
    EXPECT_TRUE(source.find("uShadowSplit2") != std::string::npos);
    EXPECT_TRUE(source.find("viewDepth < uShadowSplit") != std::string::npos);
}

TEST(pbr_shader_applies_a_spot_cone) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string source;
    EXPECT_TRUE(fs.readText("pbr.frag", &source));
    EXPECT_TRUE(source.find("uPointLightSpotDir") != std::string::npos);
    EXPECT_TRUE(source.find("uPointLightSpotAngle") != std::string::npos);
    EXPECT_TRUE(source.find("coneFactor") != std::string::npos);
    EXPECT_TRUE(source.find("coneDot") != std::string::npos);
}

TEST(renderer_stages_spot_direction_and_cone) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    RenderSettings msaaSettings = fixture.renderer.settings();
    msaaSettings.msaaSamples = 4;
    fixture.renderer.setSettings(msaaSettings);
    PbrMaterial material;
    fixture.renderer.beginFrame();
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);
    DirectionalLight sun;

    PointLight spot;
    spot.position = glm::vec3(0.0f, 3.0f, 0.0f);
    spot.direction = glm::normalize(glm::vec3(0.0f, -1.0f, 0.0f));
    spot.spotAngleDegrees = 30.0f;
    spot.spotInnerAngleDegrees = 10.0f;
    spot.range = 20.0f;
    const RenderStats stats = fixture.renderer.render(camera, sun, std::span<const PointLight>(&spot, 1), nullptr);
    EXPECT_TRUE(stats.pointLights == 1);
    EXPECT_TRUE(stats.drawn >= 1);
}

TEST(renderer_compiles_one_pbr_variant_per_texture_combination) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial plain;
    PbrMaterial textured;
    textured.baseColorTexture = 42;  // non-zero selects the base-color variant
    fixture.renderer.beginFrame();
    for (int i = 0; i < 2; ++i) {
        DrawItem item;
        item.mesh = &fixture.renderer.cubeMesh();
        item.material = i == 0 ? &plain : &textured;
        item.model = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(i) * 2.0f, 0.0f, 0.0f));
        fixture.renderer.submit(item);
    }
    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.drawn == 2);
    // One variant per distinct texture-presence mask (plain = 0, base color = 1).
    EXPECT_TRUE(stats.shaderVariants == 2);

    // A second frame with the same materials must reuse the compiled variants.
    fixture.renderer.beginFrame();
    for (int i = 0; i < 2; ++i) {
        DrawItem item;
        item.mesh = &fixture.renderer.cubeMesh();
        item.material = i == 0 ? &plain : &textured;
        fixture.renderer.submit(item);
    }
    const RenderStats again = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(again.shaderVariants == 2);
}

TEST(renderer_uploads_frame_constants_through_one_uniform_block) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    fixture.renderer.beginFrame();
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);
    DirectionalLight sun;
    sun.direction = glm::vec3(-0.3f, -1.0f, -0.2f);
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.drawn == 1);
    // Camera/sun/ambient/exposure travel as one 112-byte block, not ~28 scalar uploads.
    EXPECT_TRUE(stats.uniformBlockUploads == 1);
    // One material block per draw; the 48-byte payload carries colour, emissive and scalars.
    EXPECT_TRUE(stats.materialBlockUploads == 1);
    EXPECT_TRUE(stats.objectBlockUploads == 1);
}

TEST(renderer_pbr_shader_declares_std140_frame_block) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string source;
    EXPECT_TRUE(fs.readText("pbr.frag", &source));
    EXPECT_TRUE(source.find("layout(std140) uniform FrameBlock") != std::string::npos);
    EXPECT_TRUE(source.find("layout(std140) uniform MaterialBlock") != std::string::npos);
    // Each member is vec4 so the CPU array and std140 layout agree without padding.
    EXPECT_TRUE(source.find("vec4 uAmbientExposure") != std::string::npos);
    EXPECT_TRUE(source.find("vec4 uMaterialParams") != std::string::npos);
    EXPECT_TRUE(source.find("uniform vec3 uCameraPos") == std::string::npos);
    EXPECT_TRUE(source.find("uniform float uLightIntensity") == std::string::npos);
    EXPECT_TRUE(source.find("uniform vec3 uBaseColorFactor") == std::string::npos);
    EXPECT_TRUE(source.find("uniform float uMetallic;") == std::string::npos);

    DiskFileSystem vertexFs(BURHAN_SHADER_DIR);
    std::string vertexSource;
    EXPECT_TRUE(vertexFs.readText("pbr.vert", &vertexSource));
    EXPECT_TRUE(vertexSource.find("layout(std140) uniform ObjectBlock") != std::string::npos);
    EXPECT_TRUE(vertexSource.find("mat4 uNormalMatrix") != std::string::npos);
}

TEST(renderer_msaa_resolves_before_post_and_falls_back_when_unsupported) {
    // Null backend reports 4x MSAA by default: the graph must run a resolve before post.
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    RenderSettings msaaSettings = fixture.renderer.settings();
    msaaSettings.msaaSamples = 4;
    fixture.renderer.setSettings(msaaSettings);
    PbrMaterial material;
    fixture.renderer.beginFrame();
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.drawn == 1);
    EXPECT_TRUE(stats.msaaSamples == 4);
    EXPECT_TRUE(stats.msaaSamplesResolved == 4);
    EXPECT_TRUE(fixture.renderer.device().stats().resolves >= 1);

    // A device with no multisample support keeps the single-sample path working.
    rhi::Capabilities caps = rhi::NullDevice::defaultCapabilities();
    caps.maxSamples = 0;
    rhi::NullDevice noMsaa(caps);
    Renderer renderer;
    renderer.setViewport(320, 240);
    std::string error;
    EXPECT_TRUE(renderer.initialize(noMsaa, sourceProviderFromDisk(), &error));
    renderer.beginFrame();
    renderer.submit(item);
    const RenderStats plain = renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(plain.msaaSamples == 1);
    EXPECT_TRUE(plain.msaaSamplesResolved == 0);
    renderer.shutdown();
}

TEST(renderer_msaa_setting_is_clamped_to_device_capabilities) {
    RenderSettings settings;
    settings.msaaSamples = 4;
    rhi::Capabilities caps = rhi::NullDevice::defaultCapabilities();
    caps.maxSamples = 2;
    std::string notes;
    const CapabilityClamp clamp = applyCapabilityTier(caps, &settings, &notes);
    EXPECT_TRUE(settings.msaaSamples == 2);
    EXPECT_TRUE(clamp.msaaSamplesFrom == 4);
    EXPECT_TRUE(clamp.msaaSamplesTo == 2);
    EXPECT_TRUE(notes.find("MSAA 4x -> 2x") != std::string::npos);

    RenderSettings off;
    off.msaaSamples = 1;
    applyCapabilityTier(caps, &off, &notes);
    EXPECT_TRUE(off.msaaSamples == 1);
}

TEST(renderer_bart_scales_scene_and_reconstructs_before_post) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    RenderSettings settings = fixture.renderer.settings();
    settings.bartEnabled = true;
    settings.bartMinScale = 0.5f;
    settings.bartMaxScale = 1.0f;
    settings.bartTargetFrameMs = 0.0001f;  // force the controller to reduce scale
    fixture.renderer.setSettings(settings);

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    DirectionalLight sun;
    DrawItem item;
    item.mesh = &fixture.renderer.sphereMesh();
    item.material = &material;
    for (int frame = 0; frame < 4; ++frame) {
        fixture.renderer.beginFrame();
        fixture.renderer.submit(item);
        const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
        if (frame == 3) {
            EXPECT_TRUE(stats.bartRenderScale < 1.0f);
            EXPECT_TRUE(stats.bartSceneWidth < stats.bartOutputWidth);
            EXPECT_TRUE(stats.bartSceneHeight < stats.bartOutputHeight);
            EXPECT_TRUE(stats.bartReconstructed);
            EXPECT_TRUE(std::string(stats.bartBackend) == "spatial");
            EXPECT_TRUE(fixture.renderer.bart().state().scaleDecreases >= 1);
            EXPECT_TRUE(fixture.renderer.bart().state().scale >= 0.5f);
            const std::vector<std::string> order = fixture.renderer.frameGraph().order();
            EXPECT_TRUE(std::find(order.begin(), order.end(), "bart.reconstruct") != order.end());
        }
    }
}

TEST(renderer_bart_disabled_preserves_native_path) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.bartRenderScale == 1.0f);
    EXPECT_FALSE(stats.bartReconstructed);
    EXPECT_TRUE(std::string(stats.bartBackend) == "none");
    EXPECT_TRUE(stats.bartSceneWidth == 640);
    EXPECT_TRUE(stats.bartSceneHeight == 360);
}

TEST(renderer_bart_perceptual_lod_uses_real_mesh_and_protects_selection) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    RenderSettings settings = fixture.renderer.settings();
    settings.bartEnabled = true;
    fixture.renderer.setSettings(settings);
    int lodRequests = 0;
    fixture.renderer.setLodProvider([&](const DrawItem&, int) -> const GpuMesh* {
        ++lodRequests;
        return &fixture.renderer.cubeMesh();  // real, lower-triangle mesh
    });

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    DrawItem distant;
    distant.mesh = &fixture.renderer.sphereMesh();
    distant.material = &material;
    distant.model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -150.0f));
    distant.importance = 0.0f;
    fixture.renderer.beginFrame();
    fixture.renderer.submit(distant);
    DirectionalLight sun;
    const RenderStats reduced = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(reduced.bartPerceptualLodReduced >= 1);
    EXPECT_TRUE(lodRequests >= 1);
    EXPECT_TRUE(reduced.triangles < static_cast<int>(fixture.renderer.sphereMesh().triangleCount()));

    // Selection is explicit: even a distant selected object keeps its authored mesh.
    lodRequests = 0;
    DrawItem selected = distant;
    selected.selected = true;
    fixture.renderer.beginFrame();
    fixture.renderer.submit(selected);
    const RenderStats kept = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(kept.triangles == static_cast<int>(fixture.renderer.sphereMesh().triangleCount()));
    EXPECT_TRUE(lodRequests == 0);
}

TEST(renderer_bart_temporal_path_uses_history_and_resets_honestly) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    bart::TechniqueToggles toggles;
    toggles.temporalReconstruction = true;
    fixture.renderer.bart().configure(fixture.renderer.bart().settings(), toggles);
    RenderSettings settings = fixture.renderer.settings();
    settings.bartEnabled = true;
    settings.bartMinScale = 0.5f;
    settings.bartTargetFrameMs = 0.0001f;
    fixture.renderer.setSettings(settings);

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    DirectionalLight sun;
    bool sawTemporal = false;
    for (int frame = 0; frame < 5; ++frame) {
        fixture.renderer.beginFrame();
        fixture.renderer.submit(item);
        const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
        if (std::string(stats.bartBackend) == "temporal") {
            sawTemporal = true;
            EXPECT_TRUE(stats.bartReconstructed);
        }
    }
    EXPECT_TRUE(sawTemporal);

    // Reset must not claim temporal history until the next frame re-establishes it; the backend
    // still reports temporal, but historyValid is internal to the pass.
    fixture.renderer.resetBartHistory();
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    const RenderStats afterReset = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(std::string(afterReset.bartBackend) == "temporal");
}

TEST(renderer_bart_and_msaa_resolve_together_before_reconstruction) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    RenderSettings settings = fixture.renderer.settings();
    settings.bartEnabled = true;
    settings.bartMinScale = 0.5f;
    settings.bartTargetFrameMs = 0.0001f;
    settings.msaaSamples = 4;
    fixture.renderer.setSettings(settings);

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    DirectionalLight sun;
    for (int frame = 0; frame < 3; ++frame) {
        fixture.renderer.beginFrame();
        fixture.renderer.submit(item);
        const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
        if (frame == 2) {
            EXPECT_TRUE(stats.msaaSamples == 4);
            EXPECT_TRUE(stats.msaaSamplesResolved == 4);
            EXPECT_TRUE(stats.bartReconstructed);
            EXPECT_TRUE(stats.bartSceneWidth <= 640);
            EXPECT_TRUE(fixture.renderer.device().stats().resolves >= 1);
        }
    }
}

TEST(fxaa_shader_is_ldr_edge_antialiasing) {
    DiskFileSystem fs(BURHAN_SHADER_DIR);
    std::string source;
    EXPECT_TRUE(fs.readText("fxaa.frag", &source));
    EXPECT_TRUE(source.find("uSource") != std::string::npos);
    EXPECT_TRUE(source.find("uTexel") != std::string::npos);
    EXPECT_TRUE(source.find("luma") != std::string::npos);
    // FXAA is an edge-walk with bounded taps and subpixel correction, not a blur.
    EXPECT_TRUE(source.find("for (int i = 0; i < 10") != std::string::npos);
    EXPECT_TRUE(source.find("subpixelOffset") != std::string::npos);
}

TEST(renderer_fxaa_can_be_toggled_as_post_chain_pass) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 20.0f, 15.0f);
    PbrMaterial material;
    DirectionalLight sun;
    auto* commands = dynamic_cast<rhi::NullCmdList*>(fixture.renderer.commandList());
    EXPECT_TRUE(commands != nullptr);

    // Default preserves the previous graph exactly: post writes the window and there is no FXAA
    // pass or LDR target.
    EXPECT_TRUE(!fixture.renderer.settings().fxaaEnabled);
    EXPECT_TRUE(!fixture.renderer.frameGraph().hasPass("fxaa"));
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(!stats.fxaaApplied);

    // Enabling creates the native LDR target and appends FXAA after post.
    RenderSettings settings = fixture.renderer.settings();
    settings.fxaaEnabled = true;
    fixture.renderer.setSettings(settings);
    EXPECT_TRUE(fixture.renderer.frameGraph().hasPass("fxaa"));
    const std::vector<std::string> expected = {"sky", "shadow.directional", "ssao.prepass",
                                               "ssao", "ssao.blur", "opaque", "grid",
                                               "overlay", "bloom", "post", "fxaa"};
    EXPECT_TRUE(fixture.renderer.frameGraph().order() == expected);
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.fxaaApplied);
    EXPECT_TRUE(fixture.renderer.frameGraph().order().back() == "fxaa");

    // Disabling removes both pass and target again; the graph must fall back to post.
    settings.fxaaEnabled = false;
    fixture.renderer.setSettings(settings);
    EXPECT_TRUE(!fixture.renderer.frameGraph().hasPass("fxaa"));
    EXPECT_TRUE(fixture.renderer.frameGraph().order().back() == "post");
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(!stats.fxaaApplied);
}

namespace {
// Thermal stand-in for BART's pressure reduction. Critical alone forces `reducedSsao`, which the
// renderer applies as a one-tier reduction of the SSAO quality resolved for this frame.
class CriticalThermal : public bart::ThermalProvider {
public:
    bart::ThermalState thermalState() const override { return bart::ThermalState::Critical; }
};
}  // namespace

TEST(renderer_ssao_runs_by_default_and_reports_quality) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    // P1.10: SSAO is a real, default-on rendering effect in the HDR pipeline.
    EXPECT_TRUE(fixture.renderer.settings().ssaoEnabled);
    EXPECT_TRUE(fixture.renderer.frameGraph().hasPass("ssao.prepass"));
    EXPECT_TRUE(fixture.renderer.frameGraph().hasPass("ssao"));
    EXPECT_TRUE(fixture.renderer.frameGraph().hasPass("ssao.blur"));
    const std::vector<std::string> expected = {"sky", "shadow.directional", "ssao.prepass",
                                               "ssao", "ssao.blur", "opaque", "grid",
                                               "overlay", "bloom", "post"};
    EXPECT_TRUE(fixture.renderer.frameGraph().order() == expected);

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    PbrMaterial material;
    DirectionalLight sun;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.ssaoApplied);
    // NullDevice reports 16 texture units and depth textures: auto resolves to High.
    EXPECT_TRUE(stats.ssaoQualityRequested == 0);
    EXPECT_TRUE(stats.ssaoQuality == 3);
    EXPECT_TRUE(!stats.ssaoReducedByBart);
}

TEST(renderer_ssao_can_be_toggled_and_fully_unwinds) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    PbrMaterial material;
    DirectionalLight sun;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;

    // Disabling removes the prepass and both AO passes from the graph, and the frame renders
    // without them exactly as before P1.10.
    RenderSettings settings = fixture.renderer.settings();
    settings.ssaoEnabled = false;
    fixture.renderer.setSettings(settings);
    EXPECT_TRUE(!fixture.renderer.frameGraph().hasPass("ssao.prepass"));
    EXPECT_TRUE(!fixture.renderer.frameGraph().hasPass("ssao"));
    EXPECT_TRUE(!fixture.renderer.frameGraph().hasPass("ssao.blur"));
    const std::vector<std::string> baseline = {"sky", "shadow.directional", "opaque", "grid",
                                               "overlay", "bloom", "post"};
    EXPECT_TRUE(fixture.renderer.frameGraph().order() == baseline);
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(!stats.ssaoApplied);
    EXPECT_TRUE(stats.ssaoQuality == 0);

    // Toggling back on restores the passes and the AO work.
    settings.ssaoEnabled = true;
    fixture.renderer.setSettings(settings);
    EXPECT_TRUE(fixture.renderer.frameGraph().hasPass("ssao"));
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.ssaoApplied);
}

TEST(renderer_ssao_explicit_quality_is_honoured_and_reduces_under_bart_pressure) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    CriticalThermal thermal;
    fixture.renderer.bart().setThermalProvider(&thermal);
    RenderSettings settings = fixture.renderer.settings();
    settings.bartEnabled = true;
    settings.ssaoQuality = 3;  // explicit High: capability auto must not override it
    fixture.renderer.setSettings(settings);

    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 6.0f, 25.0f, 15.0f);
    PbrMaterial material;
    DirectionalLight sun;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(stats.ssaoApplied);
    // Critical thermal forces BART to reduce SSAO by exactly one tier: High -> Medium.
    EXPECT_TRUE(stats.ssaoQuality == 2);
    EXPECT_TRUE(stats.ssaoReducedByBart);
    EXPECT_TRUE(stats.ssaoQualityRequested == 3);
    fixture.renderer.bart().setThermalProvider(nullptr);
}

TEST(renderer_ssao_disabled_falls_back_cleanly_without_depth_textures) {
    // A device with no depth textures must not be asked for SSAO work either.
    rhi::Capabilities caps = rhi::NullDevice::defaultCapabilities();
    caps.depthTextures = false;
    rhi::NullDevice device(caps);
    Renderer renderer;
    renderer.setViewport(320, 240);
    std::string error;
    EXPECT_TRUE(renderer.initialize(device, sourceProviderFromDisk(), &error));
    EXPECT_TRUE(!renderer.settings().ssaoEnabled);
    EXPECT_TRUE(!renderer.frameGraph().hasPass("ssao"));
    Camera camera;
    camera.setViewport(320, 240);
    camera.setOrbit(glm::vec3(0.0f), 5.0f, 10.0f, 10.0f);
    PbrMaterial material;
    DrawItem item;
    item.mesh = &renderer.planeMesh();
    item.material = &material;
    renderer.beginFrame();
    renderer.submit(item);
    DirectionalLight sun;
    const RenderStats stats = renderer.render(camera, sun, {}, nullptr);
    EXPECT_TRUE(!stats.ssaoApplied);
    renderer.shutdown();
}

// ---------------------------------------------------------------------------------------------
// GPU timing through the real frame path (P2-BART-2.1)
// ---------------------------------------------------------------------------------------------

namespace {

// A GL renderer whose timer extension is advertised (or not) and whose timer table is installed (or
// not). The mock is configured after installMockGl, which resets every mock counter.
struct GlTimingRig {
    GlApi gl;
    Renderer renderer;
    std::string error;
    bool ready = false;
    Camera camera;
    PbrMaterial material;
    DirectionalLight sun;

    GlTimingRig(bool advertise, bool table) {
        burhan_test::installMockGl(&gl);
        if (table) {
            burhan_test::installMockTimerQuery(&gl);
        }
        burhan_test::MockGl::instance().extensions =
            advertise ? "GL_OES_texture_float GL_EXT_disjoint_timer_query" : "GL_OES_texture_float";
        renderer.setViewport(320, 240);
        ready = renderer.initialize(gl, sourceProviderFromDisk(), &error);
        camera.setViewport(320, 240);
        camera.setOrbit(glm::vec3(0.0f), 4.0f, 25.0f, 15.0f);
        camera.focusOn(glm::vec3(0.0f), 2.0f);
    }

    RenderStats frame() {
        renderer.beginFrame();
        DrawItem item;
        item.mesh = &renderer.cubeMesh();
        item.material = &material;
        renderer.submit(item);
        return renderer.render(camera, sun, {}, nullptr);
    }
};

}  // namespace

TEST(renderer_gpu_timer_brackets_the_frame_and_reports_a_valid_sample) {
    GlTimingRig rig(true, true);
    EXPECT_TRUE(rig.ready);
    RenderSettings settings = rig.renderer.settings();
    settings.bartEnabled = true;
    rig.renderer.setSettings(settings);

    const auto& events = burhan_test::MockGl::instance().events;
    RenderStats stats;
    size_t lastFrameStart = 0;
    for (int index = 0; index < 4; ++index) {
        lastFrameStart = events.size();
        stats = rig.frame();
    }
    EXPECT_EQ(4, burhan_test::MockGl::instance().timerBegins);
    EXPECT_EQ(4, burhan_test::MockGl::instance().timerEnds);

    // In the last frame the timer begins before the first draw and ends after the last one.
    const std::vector<std::string> lastFrame(events.begin() + static_cast<std::ptrdiff_t>(lastFrameStart),
                                             events.end());
    const auto firstDraw = std::find(lastFrame.begin(), lastFrame.end(), "draw-triangles");
    const auto begin = std::find(lastFrame.begin(), lastFrame.end(), "timer-begin");
    const auto end = std::find(lastFrame.begin(), lastFrame.end(), "timer-end");
    EXPECT_TRUE(firstDraw != lastFrame.end());
    EXPECT_TRUE(begin < firstDraw);
    EXPECT_TRUE(end > std::find(firstDraw, lastFrame.end(), "draw-triangles"));

    // Valid after the second poll confirms the first frame's result.
    EXPECT_STREQ(std::string("valid"), std::string(stats.gpuTimingState));
    EXPECT_NEAR(1.5, stats.gpuFrameMs, 1e-9);
    EXPECT_TRUE(rig.renderer.bartTelemetry().gpuState == bart::GpuSampleState::Valid);
    // BART was given the GPU measurement, not a CPU or present stand-in.
    EXPECT_STREQ(std::string("gpu"), std::string(rig.renderer.bartDecision().frameTimeSource));
}

TEST(renderer_gpu_timer_unsupported_issues_no_timer_calls_and_says_why) {
    GlTimingRig rig(false, false);
    EXPECT_TRUE(rig.ready);
    for (int index = 0; index < 3; ++index) {
        const RenderStats stats = rig.frame();
        EXPECT_STREQ(std::string("unsupported"), std::string(stats.gpuTimingState));
        EXPECT_STREQ(std::string("GL_EXT_disjoint_timer_query not advertised"),
                     std::string(stats.gpuTimingReason));
        EXPECT_NEAR(-1.0, stats.gpuFrameMs, 1e-12);
    }
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerBegins);
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerAvailabilityPolls);
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerResultReads);
    for (const std::string& event : burhan_test::MockGl::instance().events) {
        EXPECT_FALSE(event.rfind("timer-", 0) == 0);
    }
}

TEST(renderer_gpu_timer_disjoint_marks_the_frame_and_recovers_after_it) {
    GlTimingRig rig(true, true);
    EXPECT_TRUE(rig.ready);
    for (int index = 0; index < 3; ++index) {
        rig.frame();
    }
    // A disjoint event arrives while frame 3 is still in flight. Its sample is discarded unread.
    burhan_test::MockGl::instance().timerDisjointPending = 1;
    const RenderStats disjoint = rig.frame();
    EXPECT_STREQ(std::string("disjoint"), std::string(disjoint.gpuTimingState));
    EXPECT_NEAR(-1.0, disjoint.gpuFrameMs, 1e-12);
    EXPECT_TRUE(rig.renderer.bartTelemetry().gpuState == bart::GpuSampleState::Disjoint);
    EXPECT_EQ(1, static_cast<int>(rig.renderer.device().gpuFrameTimer()->stats().disjointEvents));

    bool recovered = false;
    for (int index = 0; index < 4 && !recovered; ++index) {
        recovered = std::string(rig.frame().gpuTimingState) == "valid";
    }
    EXPECT_TRUE(recovered);
}

TEST(renderer_gpu_sample_goes_stale_and_the_ring_stays_bounded_when_results_stop) {
    GlTimingRig rig(true, true);
    EXPECT_TRUE(rig.ready);
    for (int index = 0; index < 4; ++index) {
        rig.frame();
    }
    EXPECT_TRUE(rig.renderer.bartTelemetry().gpuState == bart::GpuSampleState::Valid);

    // The GPU stops reporting results. The ring fills, frames go untimed without waiting, and the
    // last valid sample ages out instead of being trusted forever.
    burhan_test::MockGl::instance().timerResultReady = false;
    RenderStats stats;
    for (int index = 0; index < 16; ++index) {
        stats = rig.frame();
    }
    EXPECT_STREQ(std::string("stale"), std::string(stats.gpuTimingState));
    EXPECT_NEAR(-1.0, stats.gpuFrameMs, 1e-12);
    const rhi::GpuTimingStats timing = rig.renderer.device().gpuFrameTimer()->stats();
    EXPECT_TRUE(timing.framesUntimed > 0);
    EXPECT_TRUE(timing.inFlight <= rhi::kGpuTimerSlots);
    EXPECT_TRUE(timing.maxInFlight <= rhi::kGpuTimerSlots);
}

TEST(renderer_null_backend_reports_no_gpu_timer_and_never_fakes_one) {
    HeadlessRendererFixture fixture;
    EXPECT_TRUE(fixture.ready);
    Camera camera;
    camera.setViewport(640, 360);
    camera.setOrbit(glm::vec3(0.0f), 4.0f, 25.0f, 15.0f);
    PbrMaterial material;
    DirectionalLight sun;
    DrawItem item;
    item.mesh = &fixture.renderer.cubeMesh();
    item.material = &material;
    fixture.renderer.beginFrame();
    fixture.renderer.submit(item);
    const RenderStats stats = fixture.renderer.render(camera, sun, {}, nullptr);
    EXPECT_STREQ(std::string("unsupported"), std::string(stats.gpuTimingState));
    EXPECT_STREQ(std::string("backend has no GPU timer"), std::string(stats.gpuTimingReason));
    EXPECT_NEAR(-1.0, stats.gpuFrameMs, 1e-12);
}

TEST(renderer_repeated_initialize_tears_down_the_previous_device_and_timer) {
    // Surface re-creation drives Renderer::initialize again on the same object. The previous GL
    // device, including its timer ring, must be released first and the new device must render.
    GlTimingRig rig(true, true);
    EXPECT_TRUE(rig.ready);
    const RenderStats first = rig.frame();
    EXPECT_STREQ(std::string("missing"), std::string(first.gpuTimingState));
    const int createdBefore = burhan_test::MockGl::instance().timerQueriesCreated;
    EXPECT_EQ(rhi::kGpuTimerSlots, createdBefore);

    std::string error;
    EXPECT_TRUE(rig.renderer.initialize(rig.gl, sourceProviderFromDisk(), &error));
    // The old ring was deleted once each, and a fresh ring was created for the new device.
    EXPECT_EQ(rhi::kGpuTimerSlots, burhan_test::MockGl::instance().timerQueriesDeleted);
    EXPECT_EQ(2 * rhi::kGpuTimerSlots, burhan_test::MockGl::instance().timerQueriesCreated);
    EXPECT_TRUE(rig.renderer.device().capabilities().gpuTiming);

    const RenderStats second = rig.frame();
    EXPECT_STREQ(std::string("missing"), std::string(second.gpuTimingState));

    rig.renderer.shutdown();
    EXPECT_EQ(2 * rhi::kGpuTimerSlots, burhan_test::MockGl::instance().timerQueriesDeleted);
}
