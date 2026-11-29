#include "platform/file_system.hpp"
#include "scripting/script_system.hpp"
#include "test_framework.hpp"

using namespace burhan;

TEST(lua_script_moves_an_entity) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_script_test"));
    fs.createDirectories("scripts");
    EXPECT_TRUE(fs.writeText("scripts/mover.lua",
                             "local script = {}\n"
                             "function script.on_start()\n"
                             "  burhan.log('mover started for handle ' .. tostring(self))\n"
                             "  local x, y, z = burhan.get_position(self)\n"
                             "  burhan.set_position(self, x + 1.0, y, z)\n"
                             "end\n"
                             "function script.on_update(dt)\n"
                             "  local x, y, z = burhan.get_position(self)\n"
                             "  burhan.set_position(self, x, y + dt, z)\n"
                             "end\n"
                             "return script\n"));

    ScriptSystem scripts;
    scripts.setFileSystem(&fs);
    std::string error;
    EXPECT_TRUE(scripts.initialize(&error));
    EXPECT_TRUE(scripts.ready());

    Scene scene("Lua Test");
    const EntityId id = scene.createEntity("Mover");
    ScriptComponent component;
    component.scriptPath = "scripts/mover.lua";
    scene.find(id)->script = component;

    scripts.update(scene, 0.0);
    EXPECT_NEAR(1.0, scene.find(id)->transform.position.x, 1e-4);
    scripts.update(scene, 0.5);
    scripts.update(scene, 0.5);
    EXPECT_NEAR(1.0, scene.find(id)->transform.position.y, 1e-3);
    EXPECT_EQ(static_cast<size_t>(1), scripts.activeInstanceCount());
    EXPECT_EQ(static_cast<size_t>(0), scripts.errors().size());
    scripts.shutdown();
}

TEST(lua_errors_are_captured_not_fatal) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_script_error_test"));
    fs.createDirectories("scripts");
    EXPECT_TRUE(fs.writeText("scripts/broken.lua", "return { on_update = function() this_is_not_lua( end }\n"));

    ScriptSystem scripts;
    scripts.setFileSystem(&fs);
    std::string error;
    EXPECT_TRUE(scripts.initialize(&error));
    Scene scene("Lua Error Test");
    const EntityId id = scene.createEntity("Broken");
    ScriptComponent component;
    component.scriptPath = "scripts/broken.lua";
    scene.find(id)->script = component;
    scripts.update(scene, 0.016);
    EXPECT_EQ(static_cast<size_t>(1), scripts.errors().size());
    EXPECT_TRUE(scripts.activeInstanceCount() == 0);
    scripts.shutdown();
}

TEST(lua_missing_script_reports_error) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_script_missing_test"));
    ScriptSystem scripts;
    scripts.setFileSystem(&fs);
    std::string error;
    EXPECT_TRUE(scripts.initialize(&error));
    Scene scene("Lua Missing Test");
    const EntityId id = scene.createEntity("Ghost");
    ScriptComponent component;
    component.scriptPath = "scripts/does_not_exist.lua";
    scene.find(id)->script = component;
    scripts.update(scene, 0.016);
    EXPECT_EQ(static_cast<size_t>(1), scripts.errors().size());
    scripts.shutdown();
}

TEST(lua_can_spawn_and_find_entities) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_script_spawn_test"));
    fs.createDirectories("scripts");
    EXPECT_TRUE(fs.writeText("scripts/spawner.lua",
                             "local script = {}\n"
                             "function script.on_start()\n"
                             "  local handle = burhan.spawn('Spawned Box', 3.0, 1.0, -2.0)\n"
                             "  local found = burhan.find('Spawned Box')\n"
                             "  burhan.log('spawned=' .. tostring(handle) .. ' found=' .. tostring(found))\n"
                             "end\n"
                             "return script\n"));
    ScriptSystem scripts;
    scripts.setFileSystem(&fs);
    std::string error;
    EXPECT_TRUE(scripts.initialize(&error));
    Scene scene("Spawn Test");
    const EntityId id = scene.createEntity("Spawner");
    ScriptComponent component;
    component.scriptPath = "scripts/spawner.lua";
    scene.find(id)->script = component;
    scripts.update(scene, 0.0);
    EXPECT_EQ(static_cast<size_t>(2), scene.entityCount());
    bool foundSpawn = false;
    for (EntityId entityId : scene.allEntities()) {
        if (scene.find(entityId)->name == "Spawned Box") {
            foundSpawn = true;
            EXPECT_NEAR(3.0, scene.find(entityId)->transform.position.x, 1e-4);
        }
    }
    EXPECT_TRUE(foundSpawn);
    scripts.shutdown();
}
