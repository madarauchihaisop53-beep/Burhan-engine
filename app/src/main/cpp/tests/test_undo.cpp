#include "scene/commands.hpp"
#include "test_framework.hpp"

using namespace burhan;

TEST(undo_create_and_delete_entity) {
    Scene scene("Test");
    UndoStack undo;

    const EntityId id = scene.createEntity("Box");
    undo.record(createEntityCommand(scene, id));
    EXPECT_EQ(static_cast<size_t>(1), scene.entityCount());
    EXPECT_EQ(static_cast<size_t>(1), undo.undoDepth());

    EXPECT_TRUE(undo.undo(scene));
    EXPECT_EQ(static_cast<size_t>(0), scene.entityCount());
    EXPECT_TRUE(undo.redo(scene));
    EXPECT_EQ(static_cast<size_t>(1), scene.entityCount());
    EXPECT_TRUE(scene.contains(id));
}

TEST(undo_delete_restores_children_and_components) {
    Scene scene("Test");
    UndoStack undo;
    const EntityId parent = scene.createEntity("Parent");
    const EntityId child = scene.createEntity("Child", parent);
    scene.find(child)->transform.position = glm::vec3(3.0f, 0.0f, 0.0f);
    MeshRendererComponent renderer;
    scene.find(child)->mesh = renderer;

    auto command = deleteEntityCommand(scene, parent);
    scene.destroyEntity(parent);
    undo.record(std::move(command));
    EXPECT_EQ(static_cast<size_t>(0), scene.entityCount());

    EXPECT_TRUE(undo.undo(scene));
    EXPECT_EQ(static_cast<size_t>(2), scene.entityCount());
    const EntityId restoredParent = scene.allEntities().front();
    const std::vector<EntityId> subtree = scene.subtree(restoredParent);
    EXPECT_EQ(static_cast<size_t>(2), subtree.size());
    EXPECT_TRUE(scene.find(subtree[1])->hasMesh());
    EXPECT_NEAR(3.0, scene.worldPosition(subtree[1]).x, 1e-4);
}

TEST(undo_edit_entity_transform_and_name) {
    Scene scene("Test");
    UndoStack undo;
    const EntityId id = scene.createEntity("Cube");
    const Json before = scene.find(id)->toJson();
    scene.find(id)->transform.position = glm::vec3(5.0f, 0.0f, 0.0f);
    scene.renameEntity(id, "Moved Cube");
    undo.record(editEntityCommand(scene, id, before, "Edit"));
    EXPECT_STREQ("Moved Cube", scene.find(id)->name);

    EXPECT_TRUE(undo.undo(scene));
    EXPECT_STREQ("Cube", scene.find(id)->name);
    EXPECT_NEAR(0.0, scene.find(id)->transform.position.x, 1e-4);
    EXPECT_TRUE(undo.redo(scene));
    EXPECT_NEAR(5.0, scene.find(id)->transform.position.x, 1e-4);
}

TEST(undo_reparent_and_composite) {
    Scene scene("Test");
    UndoStack undo;
    const EntityId a = scene.createEntity("A");
    const EntityId b = scene.createEntity("B");
    undo.push(scene, reparentEntityCommand(scene, a, b));
    EXPECT_EQ(b, scene.find(a)->parent);
    EXPECT_TRUE(undo.undo(scene));
    EXPECT_EQ(kInvalidEntity, scene.find(a)->parent);

    // Composite: two creations undone as a single step.
    std::vector<std::unique_ptr<Command>> commands;
    const EntityId c = scene.createEntity("C");
    commands.push_back(createEntityCommand(scene, c));
    const EntityId d = scene.createEntity("D");
    commands.push_back(createEntityCommand(scene, d));
    undo.pushComposite(scene, "Batch", std::move(commands));
    EXPECT_EQ(static_cast<size_t>(4), scene.entityCount());
    EXPECT_TRUE(undo.undo(scene));
    EXPECT_EQ(static_cast<size_t>(2), scene.entityCount());
}

TEST(undo_material_edit) {
    Scene scene("Test");
    UndoStack undo;
    PbrMaterial material;
    material.name = "Metal";
    material.metallic = 0.1f;
    const AssetId id = scene.createMaterial("Metal", material);
    const Json before = scene.material(id)->toJson();
    scene.material(id)->metallic = 0.95f;
    undo.record(editSceneMaterialCommand(scene, id, before, "Material"));
    EXPECT_NEAR(0.95, scene.material(id)->metallic, 1e-4);
    EXPECT_TRUE(undo.undo(scene));
    EXPECT_NEAR(0.1, scene.material(id)->metallic, 1e-4);
}

TEST(undo_stack_respects_capacity) {
    Scene scene("Test");
    UndoStack undo(2);
    for (int i = 0; i < 5; ++i) {
        const EntityId id = scene.createEntity("E" + std::to_string(i));
        undo.record(createEntityCommand(scene, id));
    }
    EXPECT_EQ(static_cast<size_t>(2), undo.undoDepth());
}
