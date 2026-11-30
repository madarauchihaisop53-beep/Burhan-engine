// Stage 2 — play mode, pause/resume and scene restoration.
//
// The contract under test:
//   * entering play mode never mutates the editable scene;
//   * the runtime may create, delete and edit entities freely while playing;
//   * stop restores the scene exactly (serialized form, ids, components, hierarchy,
//     selection) and releases the snapshot;
//   * pause freezes simulation time, physics and scripts; resume continues from the
//     paused state and never spends a clamped delta in one frame;
//   * invalid transitions are errors, and no sequence of presses leaves a stuck mode.
#include <algorithm>
#include <cmath>

#include "core/uuid.hpp"
#include "editor_bridge/editor_session.hpp"
#include "mock_gl.hpp"
#include "runtime/engine.hpp"
#include "scene/serializer.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {

struct PlayFixture {
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_play_mode_test")};
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    EditorSession session;
    GlApi gl;
    bool initialized = false;
    bool graphics = false;

    PlayFixture() {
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
    ~PlayFixture() { session.shutdown(); }

    Engine& engine() { return session.engine(); }
    Scene& scene() { return session.engine().scene(); }

    Json command(const std::string& cmd, Json extra = Json::object()) {
        extra["cmd"] = cmd;
        return session.handleCommand(extra);
    }

    // Serialized scene, used as the equivalence oracle. Top-level arrays are sorted by
    // id first: entities and materials live in unordered maps, so their serialization
    // order is an artefact of the container, not of the scene content.
    std::string dump() {
        Json serialized = SceneSerializer::toJson(scene());
        auto sortById = [](Json& array) {
            std::sort(array.begin(), array.end(), [](const Json& a, const Json& b) {
                return a["id"].get<std::string>() < b["id"].get<std::string>();
            });
        };
        sortById(serialized["entities"]);
        sortById(serialized["materials"]);
        return serialized.dump();
    }

    EntityId findByName(const std::string& name) {
        for (EntityId id : session.engine().scene().allEntities()) {
            const Entity* entity = session.engine().scene().find(id);
            if (entity != nullptr && entity->name == name) {
                return id;
            }
        }
        return kInvalidEntity;
    }
};

}  // namespace

// --- entering play mode -----------------------------------------------------------

TEST(play_requires_an_initialized_engine) {
    Engine engine;  // deliberately never initialized
    const Status status = engine.play();
    EXPECT_TRUE(!status);
    EXPECT_FALSE(engine.playing());
    EXPECT_FALSE(engine.hasRuntimeSnapshot());
}

TEST(play_takes_a_runtime_snapshot_and_reports_its_size) {
    PlayFixture fixture;
    EXPECT_TRUE(fixture.initialized);
    EXPECT_FALSE(fixture.engine().hasRuntimeSnapshot());
    EXPECT_EQ(static_cast<size_t>(0), fixture.engine().runtimeSnapshotBytesEstimate());

    const Json play = fixture.command("play");
    EXPECT_TRUE(play["ok"].get<bool>());
    EXPECT_TRUE(fixture.engine().playing());
    EXPECT_FALSE(fixture.engine().paused());
    EXPECT_TRUE(fixture.engine().hasRuntimeSnapshot());
    EXPECT_TRUE(fixture.engine().runtimeSnapshotBytesEstimate() > 0);
    EXPECT_TRUE(play["snapshotBytes"].get<size_t>() > 0);
    EXPECT_TRUE(play["playStartCostMs"].get<double>() >= 0.0);

    // The snapshot is a read-only artefact: taking it must not touch the scene.
    const Json status = fixture.command("status");
    EXPECT_TRUE(status["playing"].get<bool>());
    EXPECT_EQ(play["snapshotBytes"].get<size_t>(), status["runtimeSnapshotBytes"].get<size_t>());
}

// --- stop restores the editable scene ---------------------------------------------

TEST(stop_restores_the_scene_exactly_after_simulated_frames) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    EXPECT_TRUE(cube != kInvalidEntity);
    const std::string before = fixture.dump();
    const float startY = fixture.scene().find(cube)->transform.position.y;

    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    for (int i = 0; i < 120; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    // Physics really ran on the live scene while playing.
    EXPECT_TRUE(fixture.scene().find(cube)->transform.position.y < startY);
    EXPECT_TRUE(fixture.engine().playTime() > 1.9);

    const Json stop = fixture.command("stop");
    EXPECT_TRUE(stop["ok"].get<bool>());
    EXPECT_FALSE(fixture.engine().playing());
    EXPECT_FALSE(fixture.engine().hasRuntimeSnapshot());
    EXPECT_EQ(static_cast<size_t>(0), fixture.engine().runtimeSnapshotBytesEstimate());
    EXPECT_EQ(before, fixture.dump());
    EXPECT_NEAR(startY, fixture.scene().find(cube)->transform.position.y, 1e-6f);
}

TEST(stop_removes_entities_created_while_playing) {
    PlayFixture fixture;
    const size_t before = fixture.scene().allEntities().size();
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());

    const EntityId spawned = fixture.scene().createEntity("Runtime Spawn");
    EXPECT_TRUE(spawned != kInvalidEntity);
    EXPECT_EQ(before + 1, fixture.scene().allEntities().size());

    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_EQ(before, fixture.scene().allEntities().size());
    EXPECT_FALSE(fixture.scene().contains(spawned));
    EXPECT_TRUE(fixture.findByName("Runtime Spawn") == kInvalidEntity);
}

TEST(stop_restores_entities_deleted_while_playing) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    EXPECT_TRUE(cube != kInvalidEntity);
    const Json cubeBefore = fixture.scene().find(cube)->toJson();

    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    EXPECT_TRUE(fixture.scene().destroyEntity(cube));
    EXPECT_FALSE(fixture.scene().contains(cube));

    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    const Entity* restored = fixture.scene().find(cube);
    EXPECT_TRUE(restored != nullptr);
    if (restored != nullptr) {
        EXPECT_EQ(cubeBefore.dump(), restored->toJson().dump());
        EXPECT_TRUE(restored->hasMesh());
    }
}

TEST(stop_restores_component_and_material_edits_made_while_playing) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    EXPECT_TRUE(cube != kInvalidEntity);
    const std::string before = fixture.dump();
    const Entity* entity = fixture.scene().find(cube);
    const AssetId materialId = entity->mesh ? entity->mesh->materialAsset : 0;

    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    Entity* live = fixture.scene().find(cube);
    live->name = "Renamed In Play";
    live->transform.position = glm::vec3(7.0f, 8.0f, 9.0f);
    live->transform.scale = glm::vec3(2.0f);
    live->enabled = false;
    if (live->rigidBody.has_value()) {
        live->rigidBody->mass = 42.0f;
    } else {
        live->rigidBody = RigidBodyComponent{};
        live->rigidBody->mass = 42.0f;
    }
    if (materialId != 0 && fixture.scene().material(materialId) != nullptr) {
        fixture.scene().material(materialId)->baseColor = glm::vec3(1.0f, 0.0f, 0.0f);
    }

    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_EQ(before, fixture.dump());
    const Entity* restored = fixture.scene().find(cube);
    EXPECT_TRUE(restored != nullptr);
    if (restored != nullptr) {
        EXPECT_EQ(std::string("Cube 1"), restored->name);
        EXPECT_TRUE(restored->enabled);
        if (materialId != 0 && fixture.scene().material(materialId) != nullptr) {
            EXPECT_TRUE(fixture.scene().material(materialId)->baseColor.r < 0.95f);
        }
    }
}

// --- editor state survives a play session -----------------------------------------

TEST(play_and_stop_preserve_undo_redo_history) {
    PlayFixture fixture;
    EXPECT_TRUE(fixture.command("createObject",
                                Json{{"arguments", Json{{"name", "Undo A"}, {"mesh", "cube"}}}})["ok"]
                    .get<bool>());
    EXPECT_TRUE(fixture.command("createObject",
                                Json{{"arguments", Json{{"name", "Undo B"}, {"mesh", "cube"}}}})["ok"]
                    .get<bool>());
    EXPECT_TRUE(fixture.command("undo")["ok"].get<bool>());
    const int undoDepth = fixture.command("status")["undoDepth"].get<int>();
    const int redoDepth = fixture.command("status")["redoDepth"].get<int>();
    EXPECT_TRUE(undoDepth > 0);
    EXPECT_TRUE(redoDepth > 0);

    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    for (int i = 0; i < 10; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());

    const Json status = fixture.command("status");
    EXPECT_EQ(undoDepth, status["undoDepth"].get<int>());
    EXPECT_EQ(redoDepth, status["redoDepth"].get<int>());
    // History is still live after the session, not merely preserved.
    EXPECT_TRUE(fixture.command("redo")["ok"].get<bool>());
    EXPECT_TRUE(fixture.command("undo")["ok"].get<bool>());
}

TEST(play_and_stop_preserve_selection_scene_name_and_editor_camera) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    const EntityId light = fixture.findByName("Sun");
    EXPECT_TRUE(cube != kInvalidEntity);
    EXPECT_TRUE(light != kInvalidEntity);

    EXPECT_TRUE(fixture.command("select", Json{{"entity", idToHex(cube)}})["ok"].get<bool>());
    const Json cameraBefore = fixture.command("camera")["camera"];
    const std::string sceneName = fixture.scene().name();

    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    fixture.scene().select(light);  // simulated runtime/UI change
    fixture.session.renderFrame(1.0 / 60.0);

    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_EQ(static_cast<EntityId>(cube), fixture.scene().selected());
    EXPECT_EQ(sceneName, fixture.scene().name());
    EXPECT_EQ(cameraBefore.dump(), fixture.command("camera")["camera"].dump());
}

// --- pause and resume -------------------------------------------------------------

TEST(pause_freezes_physics_time_and_scripts) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    for (int i = 0; i < 20; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    const float yAtPause = fixture.scene().find(cube)->transform.position.y;
    const double timeAtPause = fixture.engine().playTime();

    const Json pause = fixture.command("pause");
    EXPECT_TRUE(pause["ok"].get<bool>());
    EXPECT_TRUE(pause["paused"].get<bool>());

    for (int i = 0; i < 60; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    EXPECT_NEAR(yAtPause, fixture.scene().find(cube)->transform.position.y, 1e-9f);
    EXPECT_NEAR(timeAtPause, fixture.engine().playTime(), 1e-9);
    EXPECT_TRUE(fixture.engine().playing());
    EXPECT_TRUE(fixture.engine().paused());
    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
}

TEST(resume_continues_from_the_paused_state_without_a_delta_spike) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    // Start well above the ground so the cube is still falling when we pause.
    fixture.scene().find(cube)->transform.position.y = 5.0f;
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    for (int i = 0; i < 30; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    EXPECT_TRUE(fixture.command("pause")["ok"].get<bool>());
    const float yAtPause = fixture.scene().find(cube)->transform.position.y;
    const double timeAtPause = fixture.engine().playTime();

    const Json resume = fixture.command("resume");
    EXPECT_TRUE(resume["ok"].get<bool>());
    EXPECT_FALSE(resume["paused"].get<bool>());

    // The first frame after resume must not spend an accumulated delta: a 500 ms stall
    // arrives here and simulation may advance by at most the 100 ms clamp, and the
    // resume frame itself advances by nothing.
    fixture.session.renderFrame(0.5);
    EXPECT_NEAR(timeAtPause, fixture.engine().playTime(), 1e-9);
    EXPECT_NEAR(yAtPause, fixture.scene().find(cube)->transform.position.y, 1e-9f);

    // Subsequent frames run normally again.
    for (int i = 0; i < 30; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    EXPECT_TRUE(fixture.engine().playTime() > timeAtPause);
    EXPECT_TRUE(fixture.scene().find(cube)->transform.position.y < yAtPause);
    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
}

TEST(pause_is_idempotent_and_resume_requires_a_paused_session) {
    PlayFixture fixture;
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    EXPECT_TRUE(fixture.command("pause")["ok"].get<bool>());
    const Json second = fixture.command("pause");
    EXPECT_TRUE(second["ok"].get<bool>());
    EXPECT_TRUE(second["paused"].get<bool>());
    EXPECT_TRUE(fixture.command("resume")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("resume")["ok"].get<bool>());
    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
}

TEST(invalid_transitions_are_rejected_without_wedging_the_state) {
    PlayFixture fixture;
    EXPECT_FALSE(fixture.command("pause")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("resume")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_FALSE(fixture.engine().playing());

    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("play")["ok"].get<bool>());
    EXPECT_TRUE(fixture.engine().playing());

    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_FALSE(fixture.engine().playing());
    EXPECT_TRUE(fixture.command("status")["ok"].get<bool>());
}

TEST(a_long_frame_is_clamped_to_one_simulation_step) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    fixture.scene().find(cube)->transform.position.y = 20.0f;
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    fixture.session.renderFrame(1.0 / 60.0);  // play's own zero-dt frame
    const float yBefore = fixture.scene().find(cube)->transform.position.y;
    const double timeBefore = fixture.engine().playTime();

    fixture.session.renderFrame(30.0);  // backgrounding / debugger stall
    const float drop = yBefore - fixture.scene().find(cube)->transform.position.y;
    EXPECT_TRUE(fixture.engine().playTime() - timeBefore <= 0.1 + 1e-9);
    // Free fall for 100 ms under gravity is ~5 cm; 30 s would be kilometres.
    EXPECT_TRUE(drop > 0.005f);
    EXPECT_TRUE(drop < 0.25f);
    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
}

TEST(negative_and_non_finite_deltas_are_ignored) {
    PlayFixture fixture;
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    fixture.session.renderFrame(1.0 / 60.0);
    const std::string before = fixture.dump();
    fixture.session.renderFrame(-5.0);
    fixture.session.renderFrame(std::nan(""));
    EXPECT_EQ(before, fixture.dump());
    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
}

// --- failure paths ----------------------------------------------------------------

TEST(a_failing_script_does_not_break_play_or_restore) {
    PlayFixture fixture;
    fixture.projectFs.createDirectories("scripts");
    EXPECT_TRUE(fixture.projectFs.writeText("scripts/broken.lua",
                                            "function script.on_update(dt)\n"
                                            "  this is not valid lua\n"
                                            "end\n"));
    const EntityId cube = fixture.findByName("Cube 1");
    EXPECT_TRUE(cube != kInvalidEntity);
    ScriptComponent component;
    component.scriptPath = "scripts/broken.lua";
    fixture.scene().find(cube)->script = component;
    const std::string before = fixture.dump();
    const size_t entityCount = fixture.scene().allEntities().size();

    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    for (int i = 0; i < 3; ++i) {
        fixture.session.renderFrame(1.0 / 60.0);
    }
    EXPECT_TRUE(fixture.engine().scripts().errors().size() >= 1);
    // A broken script is reported, never fatal: the session keeps running.
    EXPECT_TRUE(fixture.engine().playing());
    const Json status = fixture.command("status");
    EXPECT_TRUE(status["ok"].get<bool>());
    EXPECT_TRUE(status["scriptErrors"].get<size_t>() >= 1);

    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_EQ(entityCount, fixture.scene().allEntities().size());
    EXPECT_EQ(before, fixture.dump());
}

TEST(loading_a_scene_is_refused_while_playing) {
    PlayFixture fixture;
    const std::string before = fixture.dump();
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    const Status load = fixture.engine().loadScene();
    EXPECT_TRUE(!load);
    EXPECT_TRUE(load.error.find("playing") != std::string::npos);
    EXPECT_TRUE(fixture.engine().playing());
    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_EQ(before, fixture.dump());
}

TEST(repeated_play_stop_cycles_leave_the_scene_identical) {
    PlayFixture fixture;
    const std::string before = fixture.dump();
    const size_t entities = fixture.scene().allEntities().size();
    for (int cycle = 0; cycle < 5; ++cycle) {
        EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
        fixture.scene().createEntity("Cycle Spawn");
        for (int i = 0; i < 12; ++i) {
            fixture.session.renderFrame(1.0 / 60.0);
        }
        EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
        EXPECT_EQ(entities, fixture.scene().allEntities().size());
        EXPECT_EQ(before, fixture.dump());
        EXPECT_EQ(static_cast<size_t>(0), fixture.engine().runtimeSnapshotBytesEstimate());
    }
}

// --- editor surface while playing -------------------------------------------------

TEST(session_blocks_scene_edits_while_playing) {
    PlayFixture fixture;
    const EntityId cube = fixture.findByName("Cube 1");
    EXPECT_TRUE(cube != kInvalidEntity);
    EXPECT_TRUE(fixture.command("select", Json{{"entity", idToHex(cube)}})["ok"].get<bool>());
    EXPECT_TRUE(fixture.command("play")["ok"].get<bool>());
    const std::string playing = fixture.dump();

    const Json create = fixture.command(
        "createObject", Json{{"arguments", Json{{"name", "Not Allowed"}, {"mesh", "cube"}}}});
    EXPECT_FALSE(create["ok"].get<bool>());
    EXPECT_TRUE(create["error"].get<std::string>().find("play mode") != std::string::npos);

    EXPECT_FALSE(fixture.command("setTransform",
                                 Json{{"entity", idToHex(fixture.scene().selected())},
                                      {"position", Json::array({1.0f, 2.0f, 3.0f})}})["ok"]
                     .get<bool>());
    EXPECT_FALSE(fixture.command("undo")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("redo")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("saveScene")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("reloadScene")["ok"].get<bool>());
    EXPECT_FALSE(fixture.command("setEnvironment", Json{{"arguments", Json::object()}})["ok"]
                     .get<bool>());

    // Reading still works, and the scene did not change behind the guard.
    EXPECT_TRUE(fixture.command("status")["ok"].get<bool>());
    EXPECT_TRUE(fixture.command("hierarchy")["ok"].get<bool>());
    EXPECT_TRUE(fixture.command("inspector",
                                Json{{"entity", idToHex(fixture.scene().selected())}})["ok"]
                    .get<bool>());
    EXPECT_EQ(playing, fixture.dump());

    // Viewport input cannot edit the runtime scene or the game camera.
    const Json down = fixture.session.viewportEvent(Json{{"type", "down"}, {"x", 640.0f}, {"y", 360.0f}});
    const Json move = fixture.session.viewportEvent(Json{{"type", "move"}, {"x", 700.0f}, {"y", 380.0f}});
    const Json up = fixture.session.viewportEvent(Json{{"type", "up"}, {"x", 700.0f}, {"y", 380.0f}});
    EXPECT_TRUE(down["ok"].get<bool>());
    EXPECT_TRUE(move["ok"].get<bool>());
    EXPECT_TRUE(up["ok"].get<bool>());
    EXPECT_FALSE(up["picked"].get<bool>());
    EXPECT_EQ(playing, fixture.dump());

    EXPECT_TRUE(fixture.command("stop")["ok"].get<bool>());
    EXPECT_TRUE(fixture.command("createObject",
                                Json{{"arguments", Json{{"name", "Allowed Again"}, {"mesh", "cube"}}}})["ok"]
                    .get<bool>());
}

TEST(session_reports_play_pause_resume_stop_state_for_the_toolbar) {
    PlayFixture fixture;
    Json status = fixture.command("status");
    EXPECT_FALSE(status["playing"].get<bool>());

    const Json play = fixture.command("play");
    EXPECT_TRUE(play["ok"].get<bool>());
    EXPECT_TRUE(play["playing"].get<bool>());
    EXPECT_FALSE(play["paused"].get<bool>());
    EXPECT_TRUE(play.contains("scriptErrors"));

    const Json pause = fixture.command("pause", Json{{"paused", true}});
    EXPECT_TRUE(pause["paused"].get<bool>());
    status = fixture.command("status");
    EXPECT_TRUE(status["playing"].get<bool>());
    EXPECT_TRUE(status["paused"].get<bool>());

    const Json unpause = fixture.command("pause", Json{{"paused", false}});
    EXPECT_FALSE(unpause["paused"].get<bool>());

    const Json stop = fixture.command("stop");
    EXPECT_FALSE(stop["playing"].get<bool>());
    EXPECT_EQ(fixture.scene().allEntities().size(), stop["entities"].get<size_t>());
    EXPECT_EQ(static_cast<size_t>(0), stop["snapshotBytes"].get<size_t>());
}
