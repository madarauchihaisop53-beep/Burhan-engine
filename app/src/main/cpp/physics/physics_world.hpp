// Physics world.
//
// Current implementation (milestone 1) is the engine's own rigid body solver:
// axis-aligned box / sphere bodies, gravity, impulses, restitution, friction,
// collision layers, raycasting and a swept character controller. It is deliberately
// simple and deterministic, and it is the seam where Jolt Physics will be dropped in
// later - the public API (bodies, raycast, character move) is shaped for that swap.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "core/json.hpp"
#include "math/ray.hpp"
#include "scene/scene.hpp"

namespace burhan {

struct RaycastHit {
    bool hit = false;
    EntityId entity = kInvalidEntity;
    float distance = 0.0f;
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
};

// A capsule-ish character represented by a box for the purpose of the interim solver.
struct CharacterState {
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    bool grounded = false;
};

class PhysicsWorld {
public:
    void setGravity(const glm::vec3& gravity) { gravity_ = gravity; }
    const glm::vec3& gravity() const { return gravity_; }
    void setGroundHeight(float height) { groundHeight_ = height; }
    float groundHeight() const { return groundHeight_; }

    // Creates/updates bodies for every entity with a RigidBodyComponent.
    void syncFromScene(Scene& scene);
    // Advances the simulation and writes dynamic body transforms back into the scene.
    void step(Scene& scene, double deltaSeconds);
    void clear();

    size_t bodyCount() const { return bodies_.size(); }
    glm::vec3 velocityOf(EntityId entity) const;
    void setVelocity(EntityId entity, const glm::vec3& velocity);
    void applyImpulse(EntityId entity, const glm::vec3& impulse);

    // Ray against all colliders, nearest hit wins. `ignore` skips one entity.
    RaycastHit raycast(const Scene& scene, const Ray& ray, float maxDistance = 1000.0f,
                       EntityId ignore = kInvalidEntity) const;

    // Moves a character with sliding response; returns the applied translation.
    glm::vec3 moveCharacter(Scene& scene, EntityId entity, CharacterState* state, const glm::vec3& desiredDelta,
                            double deltaSeconds);

    Json statsJson() const;

private:
    struct Body {
        EntityId entity = kInvalidEntity;
        BodyType type = BodyType::StaticBody;
        ColliderShape shape = ColliderShape::Box;
        glm::vec3 halfExtents{0.5f};
        float radius = 0.5f;
        glm::vec3 position{0.0f};
        glm::vec3 velocity{0.0f};
        float inverseMass = 0.0f;
        float friction = 0.6f;
        float restitution = 0.1f;
        bool useGravity = true;
        uint32_t layer = 1;
        uint32_t layerMask = 0xFFFFFFFFu;
        bool sleeping = false;
        bool active = false;
        AABB bounds() const;
    };

    Body* findBody(EntityId entity);
    const Body* findBody(EntityId entity) const;
    void resolveBodyAgainstStatic(Body& body, const Body& other);
    void integrate(Body& body, double deltaSeconds);

    std::unordered_map<EntityId, Body> bodies_;
    glm::vec3 gravity_{0.0f, -9.81f, 0.0f};
    float groundHeight_ = 0.0f;
    uint64_t steps_ = 0;
};

}  // namespace burhan
