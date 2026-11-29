#include "physics/physics_world.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {
EntityId makeBody(Scene& scene, const char* name, BodyType type, const glm::vec3& position,
                  const glm::vec3& halfExtents) {
    const EntityId id = scene.createEntity(name);
    Entity* entity = scene.find(id);
    entity->transform.position = position;
    RigidBodyComponent body;
    body.bodyType = type;
    body.shape = ColliderShape::Box;
    body.halfExtents = halfExtents;
    body.mass = 2.0f;
    entity->rigidBody = body;
    return id;
}
}  // namespace

TEST(dynamic_body_falls_and_rests_on_the_ground) {
    Scene scene("Physics");
    PhysicsWorld world;
    const EntityId cube = makeBody(scene, "Cube", BodyType::DynamicBody, glm::vec3(0.0f, 5.0f, 0.0f),
                                   glm::vec3(0.5f));
    world.setGroundHeight(0.0f);
    for (int i = 0; i < 240; ++i) {
        world.step(scene, 1.0 / 60.0);
    }
    const float y = scene.find(cube)->transform.position.y;
    EXPECT_TRUE(y < 5.0f);
    EXPECT_NEAR(0.5, y, 0.08);
    EXPECT_NEAR(0.0, static_cast<double>(world.velocityOf(cube).y), 0.4);
    EXPECT_EQ(static_cast<size_t>(1), world.bodyCount());
}

TEST(static_body_never_moves) {
    Scene scene("Physics");
    PhysicsWorld world;
    const EntityId wall = makeBody(scene, "Wall", BodyType::StaticBody, glm::vec3(0.0f, 1.0f, 0.0f),
                                   glm::vec3(1.0f));
    for (int i = 0; i < 60; ++i) {
        world.step(scene, 1.0 / 60.0);
    }
    EXPECT_NEAR(1.0, scene.find(wall)->transform.position.y, 1e-5);
}

TEST(physics_raycast_hits_the_nearest_body) {
    Scene scene("Physics");
    PhysicsWorld world;
    makeBody(scene, "Near", BodyType::StaticBody, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f));
    makeBody(scene, "Far", BodyType::StaticBody, glm::vec3(0.0f, 1.0f, -5.0f), glm::vec3(1.0f));
    world.syncFromScene(scene);

    Ray ray;
    ray.origin = glm::vec3(0.0f, 1.0f, 5.0f);
    ray.direction = glm::vec3(0.0f, 0.0f, -1.0f);
    const RaycastHit hit = world.raycast(scene, ray, 100.0f);
    EXPECT_TRUE(hit.hit);
    EXPECT_NEAR(4.0, hit.distance, 0.05);
    EXPECT_NEAR(1.0, hit.point.z, 0.05);

    const RaycastHit miss = world.raycast(scene, ray, 2.0f);
    EXPECT_FALSE(miss.hit);
}

TEST(character_controller_stops_at_a_wall) {
    Scene scene("Physics");
    PhysicsWorld world;
    const EntityId player = makeBody(scene, "Player", BodyType::KinematicBody, glm::vec3(0.0f, 1.0f, 0.0f),
                                     glm::vec3(0.4f));
    makeBody(scene, "Wall", BodyType::StaticBody, glm::vec3(0.0f, 1.0f, -2.0f), glm::vec3(1.0f));
    world.syncFromScene(scene);

    CharacterState state;
    state.position = glm::vec3(0.0f, 1.0f, 0.0f);
    world.moveCharacter(scene, player, &state, glm::vec3(0.0f, 0.0f, -5.0f), 1.0 / 60.0);
    // Must be blocked by the wall instead of passing through it.
    EXPECT_TRUE(state.position.z > -3.0f);
    EXPECT_TRUE(state.position.z < 0.0f);
}

TEST(impulses_change_velocity_only_for_dynamic_bodies) {
    Scene scene("Physics");
    PhysicsWorld world;
    const EntityId cube = makeBody(scene, "Cube", BodyType::DynamicBody, glm::vec3(0.0f, 1.0f, 0.0f),
                                   glm::vec3(0.5f));
    const EntityId wall = makeBody(scene, "Wall", BodyType::StaticBody, glm::vec3(4.0f, 1.0f, 0.0f),
                                   glm::vec3(1.0f));
    world.syncFromScene(scene);
    world.applyImpulse(cube, glm::vec3(0.0f, 8.0f, 0.0f));
    EXPECT_TRUE(world.velocityOf(cube).y > 1.0f);
    world.applyImpulse(wall, glm::vec3(0.0f, 8.0f, 0.0f));
    EXPECT_NEAR(0.0, static_cast<double>(world.velocityOf(wall).y), 1e-6);
}
