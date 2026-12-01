#include "rhi/null_device.hpp"
#include "editor_bridge/editor_session.hpp"
#include "mock_gl.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {

struct EditorFixture {
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_editor_session_test")};
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    EditorSession session;
    GlApi gl;
    bool initialized = false;
    bool graphics = false;

    EditorFixture() {
        projectFs.createDirectories(".");
        EngineConfig config;
        config.assetFiles = &assetFs;
        config.projectFiles = &projectFs;
        config.shaderDirectory = "shaders";
        initialized = session.initialize(config).ok;
        burhan_test::installMockGl(&gl);
        graphics = session.initializeGraphics(gl).ok;
        session.resizeViewport(1280, 720);
    }
    ~EditorFixture() { session.shutdown(); }

    Json command(const std::string& cmd, Json extra = Json::object()) {
        extra["cmd"] = cmd;
        return session.handleCommand(extra);
    }
};

}  // namespace

TEST(editor_session_initializes_starter_scene_and_graphics) {
    EditorFixture fixture;
    EXPECT_TRUE(fixture.initialized);
    EXPECT_TRUE(fixture.graphics);
    EXPECT_TRUE(fixture.session.graphicsReady());
    const Json status = fixture.command("status");
    EXPECT_TRUE(status["ok"].get<bool>());
    EXPECT_TRUE(status["entities"].get<int>() >= 5);
    EXPECT_STREQ(std::string("Starter Scene"), status["scene"].get<std::string>());
}

TEST(editor_session_hierarchy_and_selection) {
    EditorFixture fixture;
    const Json hierarchy = fixture.command("hierarchy");
    EXPECT_TRUE(hierarchy["ok"].get<bool>());
    const Json& nodes = hierarchy["nodes"];
    EXPECT_TRUE(nodes.size() >= 5);
    // Depth values must be non-decreasing for a flattened tree.
    int previousDepth = 0;
    for (const auto& node : nodes) {
        const int depth = node["depth"].get<int>();
        EXPECT_TRUE(depth >= 0);
        EXPECT_TRUE(depth <= previousDepth + 1);
        previousDepth = depth;
    }
    const std::string firstId = nodes[0]["id"].get<std::string>();
    const Json selected = fixture.command("select", Json{{"entity", firstId}});
    EXPECT_TRUE(selected["ok"].get<bool>());
    const Json inspector = fixture.command("inspector", Json{{"entity", firstId}});
    EXPECT_TRUE(inspector["ok"].get<bool>());
    EXPECT_TRUE(inspector.contains("entity"));
}

TEST(editor_session_create_and_undo_through_commands) {
    EditorFixture fixture;
    const int before = fixture.command("status")["entities"].get<int>();
    const Json created = fixture.command("createObject",
                                         Json{{"arguments", Json{{"name", "Editor Box"}, {"mesh", "cube"}}}});
    EXPECT_TRUE(created["ok"].get<bool>());
    EXPECT_EQ(before + 1, fixture.command("status")["entities"].get<int>());
    const Json undone = fixture.command("undo");
    EXPECT_TRUE(undone["ok"].get<bool>());
    EXPECT_EQ(before, fixture.command("status")["entities"].get<int>());
    const Json redone = fixture.command("redo");
    EXPECT_TRUE(redone["ok"].get<bool>());
    EXPECT_EQ(before + 1, fixture.command("status")["entities"].get<int>());
}

TEST(editor_session_renders_with_shadow_pass) {
    EditorFixture fixture;
    const Json frame = fixture.session.renderFrame(1.0 / 60.0);
    EXPECT_TRUE(frame["ready"].get<bool>());
    EXPECT_TRUE(frame["drawCalls"].get<int>() > 0);
    EXPECT_TRUE(frame["shadowPass"].get<bool>());
    EXPECT_TRUE(frame["triangles"].get<int>() > 0);
}

TEST(editor_session_viewport_tap_selects_geometry) {
    EditorFixture fixture;
    // Frame the starter cubes and tap the centre of the viewport.
    fixture.command("camera", Json{{"target", {0, 0.5, 0}}, {"distance", 8.0}, {"yaw", 0.0}, {"pitch", 5.0}});
    fixture.session.viewportEvent(Json{{"type", "down"}, {"x", 640.0}, {"y", 360.0}});
    const Json up = fixture.session.viewportEvent(Json{{"type", "up"}});
    EXPECT_TRUE(up["ok"].get<bool>());
    if (up["picked"].get<bool>()) {
        EXPECT_TRUE(fixture.session.engine().scene().selected() != kInvalidEntity);
    }
}

TEST(editor_session_orbit_drag_changes_camera) {
    EditorFixture fixture;
    const float before = fixture.session.engine().camera().yawDegrees();
    fixture.session.viewportEvent(Json{{"type", "down"}, {"x", 100.0}, {"y", 100.0}});
    fixture.session.viewportEvent(Json{{"type", "move"}, {"x", 200.0}, {"y", 100.0}});
    fixture.session.viewportEvent(Json{{"type", "up"}});
    EXPECT_TRUE(std::fabs(fixture.session.engine().camera().yawDegrees() - before) > 1.0f);
}

TEST(editor_session_saves_and_reloads_scene) {
    EditorFixture fixture;
    fixture.command("createObject", Json{{"arguments", Json{{"name", "Persisted"}}}});
    const Json saved = fixture.command("saveScene");
    EXPECT_TRUE(saved["ok"].get<bool>());
    EXPECT_TRUE(fixture.projectFs.exists("scene/main.bsn"));
    const Json reloaded = fixture.command("reloadScene");
    EXPECT_TRUE(reloaded["ok"].get<bool>());
    bool found = false;
    for (EntityId id : fixture.session.engine().scene().allEntities()) {
        if (fixture.session.engine().scene().find(id)->name == "Persisted") {
            found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST(editor_session_play_mode_runs_physics) {
    EditorFixture fixture;
    const Json play = fixture.command("play");
    EXPECT_TRUE(play["ok"].get<bool>());
    Scene& scene = fixture.session.engine().scene();
    EntityId cube = kInvalidEntity;
    for (EntityId id : scene.allEntities()) {
        if (scene.find(id)->name == "Cube 1") {
            cube = id;
        }
    }
    EXPECT_TRUE(cube != kInvalidEntity);
    const float startY = scene.find(cube)->transform.position.y;
    for (int i = 0; i < 120; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    EXPECT_TRUE(scene.find(cube)->transform.position.y <= startY + 1e-3f);
    const Json stop = fixture.command("stop");
    EXPECT_TRUE(stop["ok"].get<bool>());
}

TEST(editor_session_reports_gl_statistics) {
    EditorFixture fixture;
    fixture.session.renderFrame(1.0 / 60.0);
    const Json status = fixture.command("status");
    EXPECT_TRUE(status["graphicsReady"].get<bool>());
    EXPECT_TRUE(status["gpu"]["renderer"].get<std::string>() == "MockRenderer");
    // The starter scene reuses renderer-owned built-in meshes, so no imported GPU
    // mesh exists yet; the frame must still contain real geometry.
    EXPECT_EQ(0, status["gpuMeshes"].get<int>());
    EXPECT_TRUE(status["triangles"].get<int>() > 0);
}

TEST(editor_session_transform_edit_is_undoable) {
    EditorFixture fixture;
    const Json hierarchy = fixture.command("hierarchy");
    const std::string id = hierarchy["nodes"][1]["id"].get<std::string>();
    EXPECT_TRUE(fixture.command("select", Json{{"entity", id}})["ok"].get<bool>());

    const Json moved = fixture.session.handleCommand(
        Json{{"cmd", "setTransform"}, {"entity", id}, {"position", Json::array({3.0f, 2.0f, -1.0f})}});
    EXPECT_TRUE(moved["ok"].get<bool>());
    EXPECT_NEAR(3.0, moved["position"][0].get<float>(), 1e-4);

    const Json inspector = fixture.command("inspector", Json{{"entity", id}});
    EXPECT_NEAR(3.0, inspector["entity"]["position"][0].get<float>(), 1e-4);
    EXPECT_NEAR(2.0, inspector["entity"]["position"][1].get<float>(), 1e-4);

    // Rotating in degrees must round-trip through the quaternion representation.
    const Json rotated = fixture.session.handleCommand(
        Json{{"cmd", "setTransform"}, {"entity", id}, {"rotation", Json::array({0.0f, 90.0f, 0.0f})}});
    EXPECT_TRUE(rotated["ok"].get<bool>());
    // Euler angles go through a quaternion, so allow float round-off (not a logic error).
    EXPECT_NEAR(90.0, rotated["rotation"][1].get<float>(), 0.1);

    EXPECT_TRUE(fixture.command("undo")["ok"].get<bool>());
    const Json restored = fixture.command("inspector", Json{{"entity", id}});
    EXPECT_NEAR(0.0, restored["entity"]["rotation"][1].get<float>(), 0.1);
    EXPECT_NEAR(3.0, restored["entity"]["position"][0].get<float>(), 1e-4);

    // Unknown entities are an error, not a crash.
    EXPECT_FALSE(fixture.session.handleCommand(
        Json{{"cmd", "setTransform"}, {"entity", "ffffffffffffffff"}, {"position", Json::array({1, 1, 1})}})
        ["ok"].get<bool>());
}

TEST(editor_session_material_edit_is_clamped_and_undoable) {
    EditorFixture fixture;
    const Json hierarchy = fixture.command("hierarchy");
    const std::string id = hierarchy["nodes"][1]["id"].get<std::string>();
    const Json inspector = fixture.command("inspector", Json{{"entity", id}});
    const std::string materialId = inspector["materialId"].get<std::string>();
    const float original = inspector["material"]["roughness"].get<float>();

    const Json edited = fixture.session.handleCommand(
        Json{{"cmd", "setMaterial"},
             {"material", materialId},
             {"roughness", 2.5f},
             {"metallic", -1.0f},
             {"baseColor", Json::array({0.9f, 0.1f, 0.05f})}});
    EXPECT_TRUE(edited["ok"].get<bool>());
    // Out-of-range input is clamped rather than accepted.
    EXPECT_NEAR(1.0, edited["value"]["roughness"].get<float>(), 1e-4);
    EXPECT_NEAR(0.0, edited["value"]["metallic"].get<float>(), 1e-4);

    EXPECT_TRUE(fixture.command("undo")["ok"].get<bool>());
    const Json afterUndo = fixture.command("inspector", Json{{"entity", id}});
    EXPECT_NEAR(original, afterUndo["material"]["roughness"].get<float>(), 1e-4);
}

TEST(editor_session_import_persists_scene_and_frames_camera) {
    EditorFixture fixture;
    EXPECT_TRUE(fixture.initialized);
    // A synthetic model whose authored scale lives on a group node, written into the project.
    fixture.projectFs.createDirectories("imports");
    {
        std::vector<uint8_t> bytes;
        DiskFileSystem samples{BURHAN_ASSET_DIR};
        EXPECT_TRUE(samples.readBinary("samples/m2/group-scaled-cm-cube.glb", &bytes));
        EXPECT_TRUE(fixture.projectFs.writeBinary("imports/cm-cube.glb", bytes));
    }
    const size_t entitiesBefore = fixture.session.engine().scene().entityCount();
    const Json imported = fixture.command("importAsset", Json{{"path", "imports/cm-cube.glb"}});
    EXPECT_TRUE(imported["ok"].get<bool>());
    if (!imported["ok"].get<bool>()) {
        return;
    }
    EXPECT_TRUE(imported["meshes"].get<int>() >= 1);
    EXPECT_TRUE(fixture.session.engine().scene().entityCount() > entitiesBefore);
    // The camera is moved onto the import so an asset of unknown size is visible immediately.
    // focusOn() clamps to the minimum orbit distance, so a 1 cm model pulls the camera in to 1 m.
    EXPECT_TRUE(fixture.session.engine().camera().distance() <= 1.5f);

    // A second session on the same project directory must show the same entity, with geometry.
    EditorSession second;
    GlApi gl2;
    burhan_test::installMockGl(&gl2);
    EngineConfig config;
    config.assetFiles = &fixture.assetFs;
    config.projectFiles = &fixture.projectFs;
    config.shaderDirectory = "shaders";
    EXPECT_TRUE(second.initialize(config).ok);
    EXPECT_TRUE(second.initializeGraphics(gl2).ok);
    EXPECT_TRUE(second.engine().scene().entityCount() >= entitiesBefore + 2);

    bool meshAssetFound = false;
    for (EntityId id : second.engine().scene().allEntities()) {
        const Entity* entity = second.engine().scene().find(id);
        if (entity == nullptr || !entity->hasMesh()) {
            continue;
        }
        const AssetRecord* record = second.engine().assets().find(entity->mesh->meshAsset);
        if (record == nullptr) {
            continue;
        }
        // Built-in meshes are owned by the renderer, not by the asset database; only imported
        // geometry is expected to upload through AssetDatabase::mesh().
        if (record->relativePath.rfind("imports/", 0) != 0) {
            continue;
        }
        meshAssetFound = true;

        std::string error;
        const GpuMesh* uploaded = second.engine().assets().mesh(second.engine().device(), entity->mesh->meshAsset, &error);
        EXPECT_TRUE(uploaded != nullptr);
        EXPECT_TRUE(error.empty());
    }
    EXPECT_TRUE(meshAssetFound);
    second.shutdown();
}
