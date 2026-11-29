#include "mock_gl.hpp"
#include "platform/file_system.hpp"
#include "rendering/procedural.hpp"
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
