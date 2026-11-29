#include "ai/tool_registry.hpp"
#include "assets/asset_database.hpp"
#include "platform/file_system.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {

struct ToolHarness {
    Scene scene{"AI Test"};
    UndoStack undo;
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_ai_project")};
    AssetDatabase assets;
    ToolRegistry registry = createDefaultToolRegistry();

    ToolHarness() {
        projectFs.createDirectories("scripts");
        assets.setFileSystem(&projectFs);
        for (const char* name : {"cube", "sphere", "plane", "cylinder"}) {
            assets.registerBuiltinMesh(name);
        }
    }

    ToolContext context(AiPermissionMode mode) {
        ToolContext ctx;
        ctx.scene = &scene;
        ctx.undo = &undo;
        ctx.assets = &assets;
        ctx.projectFiles = &projectFs;
        ctx.mode = mode;
        return ctx;
    }

    ToolResult run(AiPermissionMode mode, const std::string& tool, const Json& args) {
        ToolContext ctx = context(mode);
        return registry.execute(ctx, tool, args);
    }
};

}  // namespace

TEST(tool_registry_exposes_schemas_for_both_providers) {
    ToolHarness harness;
    EXPECT_TRUE(harness.registry.size() >= 20);
    const Json catalog = harness.registry.catalogJson();
    EXPECT_TRUE(catalog.is_array());
    const Json openAi = harness.registry.openAiToolsJson();
    EXPECT_TRUE(openAi.is_array());
    EXPECT_STREQ(std::string("function"), openAi[0]["type"].get<std::string>());
    EXPECT_TRUE(openAi[0]["function"].contains("parameters"));
    const Json gemini = harness.registry.geminiToolsJson();
    EXPECT_TRUE(gemini.is_array());
    EXPECT_TRUE(gemini[0].contains("functionDeclarations"));
    EXPECT_TRUE(harness.registry.find("create_object") != nullptr);
    EXPECT_TRUE(harness.registry.find("does_not_exist") == nullptr);
}

TEST(assisted_mode_blocks_mutating_tools) {
    ToolHarness harness;
    const ToolResult result = harness.run(AiPermissionMode::Assisted, "create_object", Json{{"name", "Blocked"}});
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.error.find("permission denied") != std::string::npos);
    EXPECT_EQ(static_cast<size_t>(0), harness.scene.entityCount());
}

TEST(autonomous_scene_mode_creates_undoable_objects) {
    ToolHarness harness;
    const ToolResult result = harness.run(AiPermissionMode::AutonomousScene, "create_object",
                                          Json{{"name", "House"}, {"mesh", "cube"}, {"position", {2, 0, -3}},
                                               {"scale", 2.0}, {"color", {0.8, 0.2, 0.1}}});
    EXPECT_TRUE(result.ok);
    EXPECT_EQ(static_cast<size_t>(1), harness.scene.entityCount());
    const EntityId id = harness.scene.allEntities().front();
    EXPECT_STREQ(std::string("House"), harness.scene.find(id)->name);
    EXPECT_NEAR(2.0, harness.scene.find(id)->transform.position.x, 1e-4);
    EXPECT_TRUE(harness.scene.find(id)->hasMesh());
    EXPECT_TRUE(harness.scene.material(harness.scene.find(id)->mesh->materialAsset) != nullptr);
    EXPECT_EQ(static_cast<size_t>(1), harness.undo.undoDepth());

    EXPECT_TRUE(harness.undo.undo(harness.scene));
    EXPECT_EQ(static_cast<size_t>(0), harness.scene.entityCount());
}

TEST(tool_set_transform_and_list_objects) {
    ToolHarness harness;
    harness.run(AiPermissionMode::AutonomousScene, "create_object", Json{{"name", "Box"}});
    const EntityId id = harness.scene.allEntities().front();
    const ToolResult moved = harness.run(AiPermissionMode::AutonomousScene, "set_transform",
                                         Json{{"name", "Box"}, {"position", {5, 1, 2}}});
    EXPECT_TRUE(moved.ok);
    EXPECT_NEAR(5.0, harness.scene.find(id)->transform.position.x, 1e-4);

    const ToolResult listed = harness.run(AiPermissionMode::Assisted, "list_objects", Json::object());
    EXPECT_TRUE(listed.ok);
    EXPECT_EQ(1, listed.data["count"].get<int>());
    EXPECT_STREQ(std::string("Box"), listed.data["objects"][0]["name"].get<std::string>());
}

TEST(tool_generate_terrain_registers_mesh_asset) {
    ToolHarness harness;
    const ToolResult result = harness.run(AiPermissionMode::AutonomousScene, "generate_terrain",
                                          Json{{"name", "Mountain"}, {"resolution", 17}, {"amplitude", 8}});
    EXPECT_TRUE(result.ok);
    EXPECT_TRUE(result.data["vertices"].get<int>() > 100);
    const std::string meshId = result.data["mesh"].get<std::string>();
    AssetId decoded = 0;
    EXPECT_TRUE(idFromHex(meshId, &decoded));
    EXPECT_TRUE(harness.assets.find(decoded) != nullptr);
    EXPECT_TRUE(harness.scene.entityCount() >= 1);
}

TEST(tool_scatter_vegetation_creates_hierarchy) {
    ToolHarness harness;
    const ToolResult result = harness.run(AiPermissionMode::AutonomousScene, "scatter_vegetation",
                                          Json{{"count", 5}, {"radius", 10.0}, {"seed", 42}});
    EXPECT_TRUE(result.ok);
    // root + 5 trees x (tree + trunk + crown)
    EXPECT_EQ(16u, result.data["entities"].get<unsigned>());
    EXPECT_TRUE(harness.scene.entityCount() >= 16);
    // Undo removes all of it in one step.
    EXPECT_TRUE(harness.undo.undo(harness.scene));
    EXPECT_EQ(static_cast<size_t>(0), harness.scene.entityCount());
}

TEST(tool_environment_and_lights) {
    ToolHarness harness;
    const ToolResult sunset = harness.run(AiPermissionMode::AutonomousScene, "set_environment",
                                          Json{{"skyTop", {0.15, 0.08, 0.25}},
                                               {"skyHorizon", {0.95, 0.45, 0.15}},
                                               {"sunIntensity", 2.5}});
    EXPECT_TRUE(sunset.ok);
    EXPECT_NEAR(0.95, harness.scene.environment().skyHorizon.r, 1e-4);

    const ToolResult light = harness.run(AiPermissionMode::AutonomousScene, "add_light",
                                         Json{{"type", "point"}, {"position", {0, 3, 0}}, {"intensity", 12.0},
                                              {"color", {1.0, 0.6, 0.2}}});
    EXPECT_TRUE(light.ok);
    bool foundLight = false;
    for (EntityId id : harness.scene.allEntities()) {
        if (harness.scene.find(id)->hasLight()) {
            foundLight = true;
            EXPECT_NEAR(12.0, harness.scene.find(id)->light->intensity, 1e-4);
        }
    }
    EXPECT_TRUE(foundLight);
}

TEST(tool_create_player_controller_sets_rigidbody_and_camera) {
    ToolHarness harness;
    const ToolResult result = harness.run(AiPermissionMode::AutonomousScene, "create_player_controller",
                                          Json{{"name", "Hero"}, {"position", {0, 1, 0}}});
    EXPECT_TRUE(result.ok);
    EntityId player = 0;
    EntityId camera = 0;
    idFromHex(result.data["entity"].get<std::string>(), &player);
    idFromHex(result.data["camera"].get<std::string>(), &camera);
    EXPECT_TRUE(harness.scene.contains(player));
    EXPECT_TRUE(harness.scene.find(player)->hasRigidBody());
    EXPECT_TRUE(harness.scene.find(player)->rigidBody->bodyType == BodyType::DynamicBody);
    EXPECT_TRUE(harness.scene.find(camera)->hasCamera());
    EXPECT_EQ(camera, harness.scene.primaryCamera());
}

TEST(project_file_tools_sandbox_paths) {
    ToolHarness harness;
    const ToolResult traversal = harness.run(AiPermissionMode::AutonomousProject, "write_project_file",
                                             Json{{"path", "../outside.lua"}, {"content", "print('x')"}});
    EXPECT_FALSE(traversal.ok);
    const ToolResult absolute = harness.run(AiPermissionMode::AutonomousProject, "write_project_file",
                                            Json{{"path", "/etc/passwd"}, {"content", "x"}});
    EXPECT_FALSE(absolute.ok);
    const ToolResult script = harness.run(AiPermissionMode::AutonomousProject, "create_script",
                                          Json{{"name", "player"}, {"content",
                                                 "local s = {}\nfunction s.on_update(dt) end\nreturn s\n"}});
    EXPECT_TRUE(script.ok);
    EXPECT_TRUE(harness.projectFs.exists("scripts/player.lua"));

    const ToolResult read = harness.run(AiPermissionMode::Assisted, "read_project_file",
                                        Json{{"path", "scripts/player.lua"}});
    EXPECT_TRUE(read.ok);
    EXPECT_TRUE(read.data["content"].get<std::string>().find("on_update") != std::string::npos);
}

TEST(project_writes_require_project_mode) {
    ToolHarness harness;
    const ToolResult blocked = harness.run(AiPermissionMode::AutonomousScene, "create_script",
                                           Json{{"name", "blocked"}, {"content", "return {}"}});
    EXPECT_FALSE(blocked.ok);
    EXPECT_TRUE(blocked.error.find("permission") != std::string::npos);
}

TEST(tool_duplicate_object_copies_children) {
    ToolHarness harness;
    harness.run(AiPermissionMode::AutonomousScene, "create_object", Json{{"name", "Parent"}});
    const EntityId parent = harness.scene.allEntities().front();
    harness.run(AiPermissionMode::AutonomousScene, "create_object",
                Json{{"name", "Child"}, {"parent", idToHex(parent)}});
    EXPECT_EQ(static_cast<size_t>(2), harness.scene.entityCount());
    const ToolResult duplicated = harness.run(AiPermissionMode::AutonomousScene, "duplicate_object",
                                              Json{{"entity", idToHex(parent)}, {"offset", {5, 0, 0}}});
    EXPECT_TRUE(duplicated.ok);
    EXPECT_EQ(2u, duplicated.data["created"].get<unsigned>());
    EXPECT_EQ(static_cast<size_t>(4), harness.scene.entityCount());
}

TEST(tool_delete_object_is_undoable) {
    ToolHarness harness;
    harness.run(AiPermissionMode::AutonomousScene, "create_object", Json{{"name", "Doomed"}});
    const EntityId id = harness.scene.allEntities().front();
    const ToolResult deleted = harness.run(AiPermissionMode::AutonomousScene, "delete_object",
                                           Json{{"entity", idToHex(id)}});
    EXPECT_TRUE(deleted.ok);
    EXPECT_EQ(static_cast<size_t>(0), harness.scene.entityCount());
    EXPECT_TRUE(harness.undo.undo(harness.scene));
    EXPECT_EQ(static_cast<size_t>(1), harness.scene.entityCount());
}

TEST(describe_scene_reports_structure) {
    ToolHarness harness;
    harness.run(AiPermissionMode::AutonomousScene, "create_object", Json{{"name", "A"}});
    harness.run(AiPermissionMode::AutonomousScene, "add_light", Json{{"type", "point"}});
    const ToolResult described = harness.run(AiPermissionMode::Assisted, "describe_scene", Json::object());
    EXPECT_TRUE(described.ok);
    EXPECT_EQ(2, described.data["entities"].get<int>());
    EXPECT_EQ(1, described.data["meshes"].get<int>());
    EXPECT_EQ(1, described.data["lights"].get<int>());
}
