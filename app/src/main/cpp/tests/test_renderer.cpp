#include <algorithm>

#include "core/jobs.hpp"
#include "mock_gl.hpp"
#include "platform/file_system.hpp"
#include "rendering/procedural.hpp"
#include "rendering/capability_tier.hpp"
#include "rendering/renderer.hpp"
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
    // Four shader programs, each built from a vertex + fragment stage.
    EXPECT_EQ(8, burhan_test::MockGl::instance().shaderCompiles);
    EXPECT_EQ(4, burhan_test::MockGl::instance().programLinks);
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
    EXPECT_TRUE(source.find("shadowVisibility(n, l)") != std::string::npos);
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
    std::string notes;
    // Six texture units minus the four material samplers leaves room for two lights.
    const CapabilityClamp clamp = applyCapabilityTier(tierCaps(2048, 6, true), &settings, &notes);
    EXPECT_TRUE(settings.maxPointLights == 2);
    EXPECT_TRUE(clamp.pointLightsFrom == 8 && clamp.pointLightsTo == 2);
    EXPECT_TRUE(clamp.describe().find("point lights 8 -> 2") != std::string::npos);
    // The material samplers are never sacrificed to make room for lights.
    RenderSettings starved;
    starved.maxPointLights = 8;
    notes.clear();
    applyCapabilityTier(tierCaps(2048, 3, true), &starved, &notes);
    EXPECT_TRUE(starved.maxPointLights == 0);
}
