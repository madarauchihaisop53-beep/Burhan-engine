#include "scene/scene.hpp"
#include "test_framework.hpp"

using namespace burhan;

TEST(scene_creates_hierarchy_and_world_matrices) {
    Scene scene("Test");
    const EntityId root = scene.createEntity("Root");
    const EntityId child = scene.createEntity("Child", root);
    const EntityId grandChild = scene.createEntity("GrandChild", child);

    scene.find(root)->transform.position = glm::vec3(1.0f, 0.0f, 0.0f);
    scene.find(child)->transform.position = glm::vec3(0.0f, 2.0f, 0.0f);
    scene.find(grandChild)->transform.position = glm::vec3(0.0f, 0.0f, 3.0f);

    const glm::vec3 world = scene.worldPosition(grandChild);
    EXPECT_NEAR(1.0, world.x, 1e-4);
    EXPECT_NEAR(2.0, world.y, 1e-4);
    EXPECT_NEAR(3.0, world.z, 1e-4);
    EXPECT_EQ(static_cast<size_t>(3), scene.entityCount());
    EXPECT_EQ(static_cast<size_t>(1), scene.rootEntities().size());
}

TEST(scene_rejects_parent_cycles) {
    Scene scene("Test");
    const EntityId a = scene.createEntity("A");
    const EntityId b = scene.createEntity("B", a);
    EXPECT_FALSE(scene.setParent(a, b));
    EXPECT_FALSE(scene.setParent(a, a));
    EXPECT_TRUE(scene.setParent(b, kInvalidEntity));
    EXPECT_EQ(static_cast<size_t>(2), scene.rootEntities().size());
}

TEST(scene_destroys_subtree_and_unparents) {
    Scene scene("Test");
    const EntityId root = scene.createEntity("Root");
    const EntityId child = scene.createEntity("Child", root);
    scene.createEntity("GrandChild", child);
    scene.select(child);
    EXPECT_TRUE(scene.destroyEntity(root));
    EXPECT_EQ(static_cast<size_t>(0), scene.entityCount());
    EXPECT_EQ(kInvalidEntity, scene.selected());
    EXPECT_FALSE(scene.destroyEntity(root));
}

TEST(scene_bounds_wrap_children) {
    Scene scene("Test");
    const EntityId root = scene.createEntity("Root");
    const EntityId child = scene.createEntity("Child", root);
    scene.find(child)->transform.position = glm::vec3(4.0f, 0.0f, 0.0f);
    scene.find(child)->mesh = MeshRendererComponent{};
    const AABB bounds = scene.worldBounds(root);
    EXPECT_TRUE(bounds.valid);
    EXPECT_TRUE(bounds.max.x >= 4.0f);
}

TEST(scene_materials_are_unique_and_clamped) {
    Scene scene("Test");
    PbrMaterial material;
    material.roughness = 5.0f;
    material.metallic = -2.0f;
    const AssetId id = scene.createMaterial("Clamped", material);
    const PbrMaterial* stored = scene.material(id);
    EXPECT_TRUE(stored != nullptr);
    EXPECT_NEAR(1.0, stored->roughness, 1e-4);
    EXPECT_NEAR(0.0, stored->metallic, 1e-4);
    EXPECT_TRUE(scene.removeMaterial(id));
    EXPECT_TRUE(scene.material(id) == nullptr);
}

TEST(entity_json_round_trip_preserves_components) {
    Entity entity;
    entity.id = 1234567;
    entity.name = "RoundTrip";
    entity.transform.position = glm::vec3(1.5f, -2.5f, 3.5f);
    entity.transform.setEulerDegrees(glm::vec3(10.0f, 20.0f, 30.0f));
    entity.transform.scale = glm::vec3(2.0f);
    MeshRendererComponent renderer;
    renderer.meshAsset = 42;
    renderer.materialAsset = 43;
    renderer.castShadow = false;
    entity.mesh = renderer;
    LightComponent light;
    light.type = LightType::Spot;
    light.range = 17.0f;
    entity.light = light;
    RigidBodyComponent body;
    body.bodyType = BodyType::DynamicBody;
    body.mass = 12.0f;
    entity.rigidBody = body;
    ScriptComponent script;
    script.scriptPath = "scripts/test.lua";
    entity.script = script;

    const Entity restored = Entity::fromJson(entity.toJson());
    EXPECT_EQ(entity.id, restored.id);
    EXPECT_STREQ("RoundTrip", restored.name);
    EXPECT_NEAR(1.5, restored.transform.position.x, 1e-4);
    EXPECT_NEAR(2.0, restored.transform.scale.y, 1e-4);
    EXPECT_TRUE(restored.mesh.has_value());
    EXPECT_EQ(static_cast<AssetId>(42), restored.mesh->meshAsset);
    EXPECT_FALSE(restored.mesh->castShadow);
    EXPECT_TRUE(restored.light.has_value());
    EXPECT_TRUE(restored.light->type == LightType::Spot);
    EXPECT_NEAR(17.0, restored.light->range, 1e-4);
    EXPECT_TRUE(restored.rigidBody.has_value());
    EXPECT_TRUE(restored.rigidBody->bodyType == BodyType::DynamicBody);
    EXPECT_TRUE(restored.script.has_value());
    EXPECT_STREQ("scripts/test.lua", restored.script->scriptPath);
}
