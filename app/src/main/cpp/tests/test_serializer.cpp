#include "platform/file_system.hpp"
#include "scene/serializer.hpp"
#include "test_framework.hpp"

using namespace burhan;

TEST(scene_serialization_round_trip) {
    Scene scene("RoundTrip Scene");
    const EntityId root = scene.createEntity("Root");
    const EntityId child = scene.createEntity("Child", root);
    scene.find(root)->transform.position = glm::vec3(1.0f, 2.0f, 3.0f);
    scene.find(child)->transform.setEulerDegrees(glm::vec3(0.0f, 45.0f, 0.0f));
    MeshRendererComponent renderer;
    renderer.meshAsset = scene.createMaterial("Mat", PbrMaterial{});
    scene.find(child)->mesh = renderer;
    scene.environment().sun.intensity = 4.5f;
    scene.select(child);

    const Json json = SceneSerializer::toJson(scene);
    EXPECT_TRUE(json.contains("entities"));
    EXPECT_EQ(static_cast<int>(2), static_cast<int>(json["entities"].size()));

    Scene restored("Restored");
    const Status status = SceneSerializer::fromJson(&restored, json);
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(static_cast<size_t>(2), restored.entityCount());
    EXPECT_STREQ("RoundTrip Scene", restored.name());
    EXPECT_NEAR(4.5, restored.environment().sun.intensity, 1e-4);
    EXPECT_EQ(child, restored.selected());

    const std::vector<EntityId> roots = restored.rootEntities();
    EXPECT_EQ(static_cast<size_t>(1), roots.size());
    EXPECT_NEAR(1.0, restored.worldPosition(roots.front()).x, 1e-4);
    const std::vector<EntityId> subtree = restored.subtree(roots.front());
    EXPECT_EQ(static_cast<size_t>(2), subtree.size());
    EXPECT_TRUE(restored.find(subtree[1])->hasMesh());
}

TEST(serializer_persists_to_disk_and_back) {
    DiskFileSystem fs(burhan_test::freshDir("/tmp/burhan_test_project"));
    fs.createDirectories("scenes");

    Scene scene("Disk Scene");
    scene.createEntity("Saved");
    const Status saved = SceneSerializer::save(scene, fs, "scenes/test.bsn");
    EXPECT_TRUE(saved.ok);
    EXPECT_TRUE(fs.exists("scenes/test.bsn"));

    Scene loaded("Empty");
    const Status loadStatus = SceneSerializer::load(&loaded, fs, "scenes/test.bsn");
    EXPECT_TRUE(loadStatus.ok);
    EXPECT_EQ(static_cast<size_t>(1), loaded.entityCount());
    EXPECT_STREQ("Disk Scene", loaded.name());
}

TEST(serializer_recovers_from_dangling_parent_links) {
    Json json;
    json["format"] = "burhan.scene";
    json["version"] = 1;
    json["name"] = "Broken";
    json["entities"] = Json::array(
        {Json{{"id", idToHex(7)}, {"name", "Orphan"}, {"parent", "ffffffffffffffff"}}});
    Scene scene("Target");
    const Status status = SceneSerializer::fromJson(&scene, json);
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(static_cast<size_t>(1), scene.entityCount());
    EXPECT_EQ(kInvalidEntity, scene.allEntities().empty() ? kInvalidEntity : scene.find(scene.allEntities().front())->parent);
}

TEST(serializer_rejects_newer_format_version) {
    Json json;
    json["format"] = "burhan.scene";
    json["version"] = 99;
    Scene scene("Target");
    const Status status = SceneSerializer::fromJson(&scene, json);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(status.error.find("newer") != std::string::npos);
}

TEST(serializer_rejects_foreign_files) {
    Json json;
    json["format"] = "some.other.format";
    Scene scene("Target");
    EXPECT_FALSE(SceneSerializer::fromJson(&scene, json).ok);
}
