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

// ---------------------------------------------------------------------------------------------
// Engine lifecycle & ModuleHost integration. These drive Engine directly, headless.
// ---------------------------------------------------------------------------------------------

namespace {

struct LifecycleRig {
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    DiskFileSystem projectFs;

    explicit LifecycleRig(const std::string& dir) : projectFs(burhan_test::freshDir(dir)) {
        projectFs.createDirectories(".");
    }

    EngineConfig config() {
        EngineConfig config;
        config.assetFiles = &assetFs;
        config.projectFiles = &projectFs;
        config.shaderDirectory = "shaders";
        return config;
    }
};

std::string lifecycleNames(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& name : names) {
        out += (out.empty() ? "" : ",") + name;
    }
    return out;
}

}  // namespace

TEST(engine_initialises_modules_in_dependency_order_and_reports_them) {
    LifecycleRig rig("/tmp/burhan_lifecycle_order");
    Engine engine;
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Uninitialized);
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Initialized);
    const ModuleInitReport& report = engine.initReport();
    EXPECT_TRUE(report.success);
    EXPECT_STREQ("config,assets,jobs,physics,reflection,config_reflect,scripting,scene,scene_reflect",
                 lifecycleNames(report.dependencyOrder));
    EXPECT_STREQ(lifecycleNames(report.dependencyOrder), lifecycleNames(report.initialized));
    EXPECT_EQ(ModuleState::Ready, engine.moduleHost().moduleState("scene_reflect"));
    engine.shutdown();
}

TEST(engine_duplicate_initialize_is_rejected_and_keeps_unsaved_edits) {
    LifecycleRig rig("/tmp/burhan_lifecycle_duplicate");
    Engine engine;
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    engine.scene().createEntity("UnsavedEdit");
    const std::size_t before = engine.scene().entityCount();
    const Status again = engine.initialize(rig.config());
    EXPECT_FALSE(again.ok);
    EXPECT_TRUE(again.error.find("already initialized") != std::string::npos);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Initialized);
    // A silent re-init would reload the scene from disk and lose the unsaved entity.
    EXPECT_EQ(before, engine.scene().entityCount());
    EXPECT_TRUE(engine.lifecycle().rejectedOperations() >= 1);
    engine.shutdown();
}

TEST(engine_failed_initialize_rolls_back_partial_modules_and_recovers) {
    LifecycleRig rig("/tmp/burhan_lifecycle_failure");
    auto log = std::make_shared<std::vector<std::string>>();
    auto failing = std::make_shared<bool>(true);
    Engine engine;
    ModuleDescriptor fault;
    fault.name = "fault";
    fault.dependencies = {"assets"};
    struct Ctx {
        std::shared_ptr<std::vector<std::string>> log;
        std::shared_ptr<bool> failing;
    };
    auto ctx = std::make_shared<Ctx>(Ctx{log, failing});
    fault.context = ctx.get();
    fault.initialize = [](void* raw) -> Status {
        auto* c = static_cast<Ctx*>(raw);
        c->log->push_back("init:fault");
        return *c->failing ? Status::failure("injected") : Status::success();
    };
    fault.shutdown = [](void* raw) {
        auto* c = static_cast<Ctx*>(raw);
        c->log->push_back("down:fault");
    };
    EXPECT_TRUE(engine.registerModule(std::move(fault)).ok);

    ModuleDescriptor after;
    after.name = "after";
    after.dependencies = {"fault"};
    after.context = ctx.get();
    after.initialize = [](void* raw) -> Status {
        static_cast<Ctx*>(raw)->log->push_back("init:after");
        return Status::success();
    };
    EXPECT_TRUE(engine.registerModule(std::move(after)).ok);

    const Status status = engine.initialize(rig.config());
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Failed);
    EXPECT_TRUE(engine.lifecycle().lastFailure().find("injected") != std::string::npos);
    const ModuleInitReport& report = engine.initReport();
    EXPECT_FALSE(report.success);
    EXPECT_EQ(static_cast<size_t>(1), report.failures.size());
    EXPECT_STREQ("fault", report.failures.front().module);
    // `after` depends on `fault` so it was skipped; every module that reached Ready was rolled back.
    EXPECT_EQ(ModuleState::Failed, engine.moduleHost().moduleState("fault"));
    EXPECT_EQ(ModuleState::Skipped, engine.moduleHost().moduleState("after"));
    EXPECT_TRUE(std::find(report.skipped.begin(), report.skipped.end(), "after") !=
                report.skipped.end());
    EXPECT_STREQ("init:fault", lifecycleNames(*log));  // failed module itself is not shut down
    EXPECT_FALSE(report.rolledBack.empty());
    EXPECT_FALSE(engine.scripts().ready());
    EXPECT_FALSE(engine.play().ok);  // Failed refuses runtime work

    // Safe recovery: shutdown from Failed, then a clean initialise.
    engine.shutdown();
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Stopped);
    EXPECT_TRUE(engine.shutdownReport().ownershipClean());
    EXPECT_TRUE(engine.shutdownReport().modulesTornDown.empty());  // rollback already tore them down
    *failing = false;
    log->clear();
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Initialized);
    EXPECT_STREQ("init:fault,init:after", lifecycleNames(*log));
    engine.shutdown();
}

TEST(engine_rejects_invalid_config_without_changing_state) {
    Engine engine;
    EngineConfig config;  // no project filesystem
    EXPECT_FALSE(engine.initialize(config).ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Uninitialized);
    EXPECT_TRUE(engine.lifecycle().lastFailure().empty());
}

TEST(engine_shutdown_is_dependency_ordered_and_idempotent) {
    LifecycleRig rig("/tmp/burhan_lifecycle_shutdown");
    Engine engine;
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    engine.shutdown();
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Stopped);
    const ShutdownReport& report = engine.shutdownReport();
    EXPECT_TRUE(report.performed);
    // Exact reverse of init order.
    EXPECT_STREQ("scene_reflect,scene,scripting,config_reflect,reflection,physics,jobs,assets,config",
                 lifecycleNames(report.modulesTornDown));
    EXPECT_TRUE(report.ownershipClean());
    // Repeated shutdown does nothing and keeps the first report.
    engine.shutdown();
    engine.shutdown();
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Stopped);
    EXPECT_STREQ("scene_reflect,scene,scripting,config_reflect,reflection,physics,jobs,assets,config",
                 lifecycleNames(engine.shutdownReport().modulesTornDown));
}

TEST(engine_shutdown_before_initialize_is_a_no_op) {
    Engine engine;
    engine.shutdown();
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Uninitialized);
    EXPECT_FALSE(engine.shutdownReport().performed);
}

TEST(engine_rejects_operations_after_shutdown) {
    LifecycleRig rig("/tmp/burhan_lifecycle_after_shutdown");
    Engine engine;
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    engine.shutdown();
    const std::uint64_t rejectedBefore = engine.lifecycle().rejectedOperations();
    EXPECT_FALSE(engine.play().ok);
    EXPECT_FALSE(engine.saveScene().ok);
    EXPECT_FALSE(engine.loadScene().ok);
    GlApi gl;
    EXPECT_FALSE(engine.initializeGraphics(gl).ok);
    engine.update(0.016);  // must be a harmless no-op
    EXPECT_FALSE(engine.playing());
    EXPECT_FALSE(engine.graphicsReady());
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Stopped);
    EXPECT_TRUE(engine.lifecycle().rejectedOperations() >= rejectedBefore + 4);
}

TEST(engine_pause_resume_and_stop_while_running) {
    LifecycleRig rig("/tmp/burhan_lifecycle_play");
    Engine engine;
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    const std::size_t editorCount = engine.scene().entityCount();
    EXPECT_TRUE(engine.play().ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Running);
    EXPECT_TRUE(engine.pause(true).ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Paused);
    EXPECT_TRUE(engine.pause(true).ok);  // idempotent
    EXPECT_FALSE(engine.play().ok);      // already in play mode
    EXPECT_TRUE(engine.resume().ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Running);
    EXPECT_FALSE(engine.resume().ok);    // not paused
    engine.scene().createEntity("RuntimeOnly");
    EXPECT_TRUE(engine.stop().ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Initialized);
    EXPECT_EQ(editorCount, engine.scene().entityCount());  // runtime change discarded
    EXPECT_FALSE(engine.stop().ok);

    // Stop while paused is also a clean exit from the play session.
    EXPECT_TRUE(engine.play().ok);
    EXPECT_TRUE(engine.pause(true).ok);
    EXPECT_TRUE(engine.stop().ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Initialized);
    engine.shutdown();
}

TEST(engine_runtime_failure_discards_play_session_and_refuses_work) {
    LifecycleRig rig("/tmp/burhan_lifecycle_runtime_failure");
    Engine engine;
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    const std::size_t editorCount = engine.scene().entityCount();
    EXPECT_TRUE(engine.play().ok);
    engine.scene().createEntity("RuntimeOnly");
    EXPECT_TRUE(engine.failRuntime("device lost").ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Failed);
    EXPECT_STREQ("device lost", engine.lifecycle().lastFailure());
    EXPECT_FALSE(engine.playing());
    EXPECT_EQ(editorCount, engine.scene().entityCount());  // the editor scene is what remains
    EXPECT_FALSE(engine.play().ok);
    EXPECT_FALSE(engine.pause(true).ok);
    engine.update(0.1);
    EXPECT_FALSE(engine.failRuntime("second fault").ok);  // not live any more
    EXPECT_STREQ("device lost", engine.lifecycle().lastFailure());

    engine.shutdown();
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Stopped);
    EXPECT_STREQ("scene_reflect,scene,scripting,config_reflect,reflection,physics,jobs,assets,config",
                 lifecycleNames(engine.shutdownReport().modulesTornDown));
    EXPECT_TRUE(engine.shutdownReport().ownershipClean());
    EXPECT_TRUE(engine.initialize(rig.config()).ok);  // recovers
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Initialized);
    engine.shutdown();
}

TEST(engine_app_background_pauses_running_session_and_foreground_resumes_only_its_own_pause) {
    LifecycleRig rig("/tmp/burhan_lifecycle_app");
    Engine engine;
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    // Backgrounding an editing session changes no engine state, but is recorded.
    EXPECT_TRUE(engine.setAppState(AppState::Background).ok);
    EXPECT_TRUE(engine.appState() == AppState::Background);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Initialized);
    EXPECT_TRUE(engine.setAppState(AppState::Foreground).ok);

    // A running session pauses on background and resumes on foreground.
    EXPECT_TRUE(engine.play().ok);
    EXPECT_TRUE(engine.setAppState(AppState::Background).ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Paused);
    EXPECT_TRUE(engine.setAppState(AppState::Background).ok);  // repeated event: unchanged
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Paused);
    EXPECT_TRUE(engine.setAppState(AppState::Foreground).ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Running);

    // A pause the user asked for is not undone by the app returning to the foreground.
    EXPECT_TRUE(engine.pause(true).ok);
    EXPECT_TRUE(engine.setAppState(AppState::Background).ok);
    EXPECT_TRUE(engine.setAppState(AppState::Foreground).ok);
    EXPECT_TRUE(engine.lifecycleState() == EngineState::Paused);
    EXPECT_TRUE(engine.stop().ok);
    engine.shutdown();
}

TEST(engine_statistics_expose_the_lifecycle_block) {
    LifecycleRig rig("/tmp/burhan_lifecycle_stats");
    Engine engine;
    EXPECT_TRUE(engine.initialize(rig.config()).ok);
    const Json stats = engine.statsJson();
    EXPECT_TRUE(stats.find("lifecycle") != stats.end());
    EXPECT_STREQ("Initialized", stats["lifecycle"]["state"].get<std::string>());
    EXPECT_STREQ("Foreground", stats["lifecycle"]["app"].get<std::string>());
    EXPECT_TRUE(stats["lifecycle"]["init"]["ok"] == true);
    EXPECT_EQ(9u, stats["lifecycle"]["modules"].size());
    engine.shutdown();
    const Json after = engine.statsJson();
    EXPECT_STREQ("Stopped", after["lifecycle"]["state"].get<std::string>());
    EXPECT_TRUE(after["lifecycle"]["shutdown"]["ownershipClean"] == true);
}

TEST(bridge_refuses_a_second_create_and_keeps_the_first_engine) {
    DiskFileSystem assets{BURHAN_ASSET_DIR};
    DiskFileSystem project{burhan_test::freshDir("/tmp/burhan_lifecycle_bridge_twice")};
    project.createDirectories(".");
    NativeBridge bridge;
    EXPECT_TRUE(bridge.createEngine(&assets, &project).value("ok", false));
    const Json second = bridge.createEngine(&assets, &project);
    EXPECT_FALSE(second.value("ok", true));
    EXPECT_STREQ("engine already created", second.value("error", std::string()));
    EXPECT_TRUE(bridge.created());
    EXPECT_TRUE(bridge.session()->engine().lifecycleState() == EngineState::Initialized);
}

TEST(bridge_app_lifecycle_command_is_routed_to_the_engine) {
    DiskFileSystem assets{BURHAN_ASSET_DIR};
    DiskFileSystem project{burhan_test::freshDir("/tmp/burhan_lifecycle_bridge_command")};
    project.createDirectories(".");
    NativeBridge bridge;
    EXPECT_TRUE(bridge.createEngine(&assets, &project).value("ok", false));
    const Json background = bridge.command(R"({"cmd":"appLifecycle","state":"background"})");
    EXPECT_TRUE(background.value("ok", false));
    EXPECT_STREQ("Background", background.value("app", std::string()));
    EXPECT_TRUE(bridge.session()->engine().appState() == AppState::Background);
    const Json foreground = bridge.command(R"({"cmd":"appLifecycle","state":"foreground"})");
    EXPECT_TRUE(foreground.value("ok", false));
    EXPECT_TRUE(bridge.session()->engine().appState() == AppState::Foreground);
    const Json bad = bridge.command(R"({"cmd":"appLifecycle","state":"sideways"})");
    EXPECT_FALSE(bad.value("ok", true));
}
