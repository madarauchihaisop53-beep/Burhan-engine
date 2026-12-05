// Tests for the JNI-facing bridge. These run the exact code path Kotlin drives:
// create engine -> surface created (GL resolution) -> command -> render -> logs.
#include <string>

#include "editor_bridge/native_bridge.hpp"
#include "rhi/gpu_timing.hpp"
#include "mock_gl.hpp"
#include "platform/file_system.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {
struct BridgeFixture {
    DiskFileSystem assets{burhan_test::freshDir("/tmp/burhan_bridge_assets")};
    DiskFileSystem project{burhan_test::freshDir("/tmp/burhan_bridge_project")};

    BridgeFixture() {
        assets.createDirectories("shaders");
        // Copy the real shaders so graphics initialisation compiles the real programs.
        DiskFileSystem source{std::string(BURHAN_ASSET_DIR)};
        for (const std::string& name : source.list("shaders")) {
            std::string text;
            if (source.readText("shaders/" + name, &text)) {
                assets.writeText("shaders/" + name, text);
            }
        }
    }

};
}  // namespace

TEST(bridge_reports_missing_engine_before_creation) {
    NativeBridge bridge;
    EXPECT_FALSE(bridge.created());
    const Json result = bridge.command("{\"cmd\":\"status\"}");
    EXPECT_FALSE(result["ok"].get<bool>());
}

TEST(bridge_creates_engine_and_serves_commands) {
    BridgeFixture fixture;
    NativeBridge bridge;
    const Json created = bridge.createEngine(&fixture.assets, &fixture.project);
    EXPECT_TRUE(created["ok"].get<bool>());
    EXPECT_TRUE(bridge.created());

    const Json hierarchy = bridge.command("{\"cmd\":\"hierarchy\"}");
    EXPECT_TRUE(hierarchy["ok"].get<bool>());
    EXPECT_TRUE(hierarchy.contains("nodes") && hierarchy["nodes"].size() > 0);

    // Malformed payloads must be rejected, not crash the render thread.
    EXPECT_FALSE(bridge.command("not json")["ok"].get<bool>());
    EXPECT_FALSE(bridge.command("[1,2,3]")["ok"].get<bool>());
}

TEST(bridge_rejects_null_file_systems) {
    NativeBridge bridge;
    EXPECT_FALSE(bridge.createEngine(nullptr, nullptr)["ok"].get<bool>());
    EXPECT_FALSE(bridge.created());
}

TEST(bridge_surface_created_resolves_gl_and_reports_device) {
    BridgeFixture fixture;
    NativeBridge bridge;
    EXPECT_TRUE(bridge.createEngine(&fixture.assets, &fixture.project)["ok"].get<bool>());

    const Json surface = bridge.surfaceCreated(1920, 1080, &burhan_test::mockGlProcLoader, "mock");
    EXPECT_TRUE(surface.value("ok", false));
    EXPECT_TRUE(surface.value("renderer", std::string()) == "MockRenderer");
    EXPECT_TRUE(surface.value("glVersion", std::string()).find("OpenGL ES 3.0") != std::string::npos);
    EXPECT_TRUE(surface.value("maxTextureSize", 0) >= 4096);
    EXPECT_TRUE(bridge.graphicsReady());
    EXPECT_EQ(1920, burhan_test::MockGl::instance().viewportWidth);
    EXPECT_EQ(1080, burhan_test::MockGl::instance().viewportHeight);

    const Json frame = bridge.renderFrame(1.0 / 60.0);
    EXPECT_TRUE(frame["ready"].get<bool>());
    EXPECT_TRUE(frame["drawCalls"].get<int>() > 0);

    // Resize and destroy must be safe and keep the session consistent.
    EXPECT_TRUE(bridge.surfaceChanged(1280, 720)["ok"].get<bool>());
    EXPECT_EQ(1280, burhan_test::MockGl::instance().viewportWidth);
    EXPECT_TRUE(bridge.surfaceDestroyed()["ok"].get<bool>());
    EXPECT_FALSE(bridge.graphicsReady());
}

TEST(bridge_rejects_a_loader_that_resolves_nothing) {
    BridgeFixture fixture;
    NativeBridge bridge;
    EXPECT_TRUE(bridge.createEngine(&fixture.assets, &fixture.project)["ok"].get<bool>());
    const Json surface = bridge.surfaceCreated(800, 600, [](const char*) -> void* { return nullptr; }, "empty");
    EXPECT_FALSE(surface["ok"].get<bool>());
    EXPECT_TRUE(surface["missing"].get<int>() > 10);
    EXPECT_FALSE(bridge.graphicsReady());
}

TEST(bridge_returns_log_entries_since_a_sequence) {
    BridgeFixture fixture;
    NativeBridge bridge;
    EXPECT_TRUE(bridge.createEngine(&fixture.assets, &fixture.project)["ok"].get<bool>());
    const Json logs = bridge.logs(0, 50);
    EXPECT_TRUE(logs.contains("lastSeq"));
    EXPECT_TRUE(logs["entries"].is_array());
    const uint64_t last = logs["lastSeq"].get<uint64_t>();
    const Json none = bridge.logs(last, 50);
    EXPECT_EQ(static_cast<size_t>(0), none["entries"].size());
}

TEST(bridge_exposes_bart_statistics_and_hardware_profile) {
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_bart_stats")};
    projectFs.createDirectories(".");
    Engine engine;
    EngineConfig config;
    config.assetFiles = &assetFs;
    config.projectFiles = &projectFs;
    config.shaderDirectory = "shaders";
    EXPECT_TRUE(engine.initialize(config).ok);
    engine.setBartEnabled(true);
    engine.setBartTargetFrameMs(8.0f);
    engine.setGpuFrameTime(12.5);
    EXPECT_TRUE(engine.hardwareProfile().maxTextureSize > 0 ||
                engine.capabilityTier() == bart::CapabilityTier::Unknown);
    const Json stats = engine.statsJson();
    EXPECT_TRUE(stats.find("bart") != stats.end());
    EXPECT_TRUE(stats["bart"]["enabled"] == true);
    EXPECT_TRUE(stats["bart"]["tier"].is_string());
    EXPECT_TRUE(stats["bart"].find("adaptations") != stats["bart"].end());
    engine.shutdown();
}

TEST(bridge_surface_recreation_releases_the_previous_device_and_timer_ring) {
    // Android re-creates the surface after a background/foreground cycle, and can in principle
    // create it twice without a destroy. Each device owns a timer ring; no ring may outlive its device.
    // The first call into the mock proc loader resets the mock state, so prime it before configuring.
    burhan_test::mockGlProcLoader("glFinish");
    burhan_test::MockGl::instance().extensions = "GL_OES_texture_float GL_EXT_disjoint_timer_query";
    burhan_test::MockGl::instance().timerCounterBits = 36;
    const auto loader = [](const char* name) -> void* {
        void* pointer = burhan_test::mockTimerProcLoader(name);
        return pointer != nullptr ? pointer : burhan_test::mockGlProcLoader(name);
    };

    BridgeFixture fixture;
    NativeBridge bridge;
    EXPECT_TRUE(bridge.createEngine(&fixture.assets, &fixture.project)["ok"].get<bool>());
    const int ring = rhi::kGpuTimerSlots;

    EXPECT_TRUE(bridge.surfaceCreated(640, 360, loader, "mock")["ok"].get<bool>());
    EXPECT_EQ(ring, burhan_test::MockGl::instance().timerQueriesCreated);
    EXPECT_TRUE(bridge.surfaceDestroyed()["ok"].get<bool>());
    EXPECT_EQ(ring, burhan_test::MockGl::instance().timerQueriesDeleted);

    EXPECT_TRUE(bridge.surfaceCreated(640, 360, loader, "mock")["ok"].get<bool>());
    EXPECT_EQ(2 * ring, burhan_test::MockGl::instance().timerQueriesCreated);
    // Created again with no destroy in between: the first device is released before the second.
    EXPECT_TRUE(bridge.surfaceCreated(640, 360, loader, "mock")["ok"].get<bool>());
    EXPECT_TRUE(bridge.graphicsReady());
    EXPECT_EQ(2 * ring, burhan_test::MockGl::instance().timerQueriesDeleted);
    EXPECT_EQ(3 * ring, burhan_test::MockGl::instance().timerQueriesCreated);
    EXPECT_TRUE(bridge.renderFrame(1.0 / 60.0)["ready"].get<bool>());

    EXPECT_TRUE(bridge.surfaceDestroyed()["ok"].get<bool>());
    EXPECT_EQ(3 * ring, burhan_test::MockGl::instance().timerQueriesDeleted);
}
