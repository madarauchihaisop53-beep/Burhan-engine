#include "physics/physics_world.hpp"

#include <algorithm>
#include <cmath>

namespace burhan {

AABB PhysicsWorld::Body::bounds() const {
    AABB box;
    if (shape == ColliderShape::Sphere) {
        box.grow(position - glm::vec3(radius));
        box.grow(position + glm::vec3(radius));
    } else {
        box.grow(position - halfExtents);
        box.grow(position + halfExtents);
    }
    return box;
}

namespace {
// Penetration depth and push-out normal for two axis aligned boxes (MTV on the
// smallest overlap axis). Good enough for stacked crates and level geometry.
bool boxOverlap(const AABB& a, const AABB& b, glm::vec3* normal, float* penetration) {
    if (a.max.x < b.min.x || a.min.x > b.max.x || a.max.y < b.min.y || a.min.y > b.max.y ||
        a.max.z < b.min.z || a.min.z > b.max.z) {
        return false;
    }
    const float overlapX = std::min(a.max.x, b.max.x) - std::max(a.min.x, b.min.x);
    const float overlapY = std::min(a.max.y, b.max.y) - std::max(a.min.y, b.min.y);
    const float overlapZ = std::min(a.max.z, b.max.z) - std::max(a.min.z, b.min.z);
    float best = overlapX;
    glm::vec3 axis(1.0f, 0.0f, 0.0f);
    if (overlapY < best) {
        best = overlapY;
        axis = glm::vec3(0.0f, 1.0f, 0.0f);
    }
    if (overlapZ < best) {
        best = overlapZ;
        axis = glm::vec3(0.0f, 0.0f, 1.0f);
    }
    const glm::vec3 centerA = a.center();
    const glm::vec3 centerB = b.center();
    if (glm::dot(centerB - centerA, axis) < 0.0f) {
        axis = -axis;
    }
    *normal = axis;
    *penetration = best;
    return true;
}
}  // namespace

void PhysicsWorld::clear() {
    bodies_.clear();
    steps_ = 0;
}

void PhysicsWorld::syncFromScene(Scene& scene) {
    for (EntityId id : scene.allEntities()) {
        Entity* entity = scene.find(id);
        if (entity == nullptr || !entity->rigidBody.has_value()) {
            if (bodies_.count(id) > 0) {
                bodies_.erase(id);
            }
            continue;
        }
        const RigidBodyComponent& rb = *entity->rigidBody;
        Body body;
        body.entity = id;
        body.type = rb.bodyType;
        body.shape = rb.shape;
        body.halfExtents = rb.halfExtents;
        body.radius = rb.radius;
        body.friction = rb.friction;
        body.restitution = rb.restitution;
        body.useGravity = rb.useGravity;
        body.layer = rb.layer;
        body.layerMask = rb.layerMask;
        body.inverseMass = rb.bodyType == BodyType::DynamicBody ? 1.0f / std::max(0.001f, rb.mass) : 0.0f;
        const glm::vec3 worldPosition = scene.worldPosition(id);
        const auto existing = bodies_.find(id);
        if (existing != bodies_.end()) {
            body.velocity = existing->second.velocity;
            body.sleeping = existing->second.sleeping;
            body.position = worldPosition;
            if (existing->second.type != rb.bodyType) {
                body.velocity = glm::vec3(0.0f);
            }
        } else {
            body.position = worldPosition;
        }
        body.active = true;
        bodies_[id] = body;
    }
}

PhysicsWorld::Body* PhysicsWorld::findBody(EntityId entity) {
    const auto it = bodies_.find(entity);
    return it == bodies_.end() ? nullptr : &it->second;
}

const PhysicsWorld::Body* PhysicsWorld::findBody(EntityId entity) const {
    const auto it = bodies_.find(entity);
    return it == bodies_.end() ? nullptr : &it->second;
}

glm::vec3 PhysicsWorld::velocityOf(EntityId entity) const {
    const Body* body = findBody(entity);
    return body != nullptr ? body->velocity : glm::vec3(0.0f);
}

void PhysicsWorld::setVelocity(EntityId entity, const glm::vec3& velocity) {
    if (Body* body = findBody(entity)) {
        body->velocity = velocity;
        body->sleeping = false;
    }
}

void PhysicsWorld::applyImpulse(EntityId entity, const glm::vec3& impulse) {
    Body* body = findBody(entity);
    if (body == nullptr || body->inverseMass <= 0.0f) {
        return;
    }
    body->velocity += impulse * body->inverseMass;
    body->sleeping = false;
}

void PhysicsWorld::integrate(Body& body, double deltaSeconds) {
    if (body.type != BodyType::DynamicBody) {
        return;
    }
    if (body.useGravity) {
        body.velocity += gravity_ * static_cast<float>(deltaSeconds);
    }
    // Linear damping keeps stacks from jittering forever.
    body.velocity *= std::pow(0.995f, static_cast<float>(deltaSeconds) * 60.0f);
    body.position += body.velocity * static_cast<float>(deltaSeconds);
}

void PhysicsWorld::resolveBodyAgainstStatic(Body& body, const Body& other) {
    if (body.type != BodyType::DynamicBody || other.type == BodyType::DynamicBody) {
        return;
    }
    if ((body.layer & other.layerMask) == 0 || (other.layer & body.layerMask) == 0) {
        return;
    }
    glm::vec3 normal(0.0f);
    float penetration = 0.0f;
    if (!boxOverlap(body.bounds(), other.bounds(), &normal, &penetration)) {
        return;
    }
    body.position += normal * (penetration + 0.0005f);
    const float velocityAlongNormal = glm::dot(body.velocity, normal);
    if (velocityAlongNormal < 0.0f) {
        body.velocity -= normal * velocityAlongNormal * (1.0f + body.restitution);
        // Tangential friction.
        const glm::vec3 tangential = body.velocity - normal * glm::dot(body.velocity, normal);
        body.velocity -= tangential * clampf(body.friction, 0.0f, 1.0f);
    }
}

void PhysicsWorld::step(Scene& scene, double deltaSeconds) {
    const double clamped = std::clamp(deltaSeconds, 0.0, 0.05);
    if (clamped <= 0.0) {
        return;
    }
    syncFromScene(scene);
    ++steps_;

    // Kinematic bodies follow their transform; dynamic bodies integrate.
    for (auto& entry : bodies_) {
        Body& body = entry.second;
        if (body.type == BodyType::KinematicBody) {
            body.position = scene.worldPosition(body.entity);
        } else {
            integrate(body, clamped);
        }
    }

    // Vertical ground plane (keeps the interim solver stable on flat levels).
    for (auto& entry : bodies_) {
        Body& body = entry.second;
        if (body.type != BodyType::DynamicBody) {
            continue;
        }
        const AABB bounds = body.bounds();
        if (bounds.min.y < groundHeight_) {
            const float penetration = groundHeight_ - bounds.min.y;
            body.position.y += penetration;
            if (body.velocity.y < 0.0f) {
                body.velocity.y = -body.velocity.y * body.restitution;
                if (std::fabs(body.velocity.y) < 0.35f) {
                    body.velocity.y = 0.0f;
                    body.velocity.x *= (1.0f - clampf(body.friction, 0.0f, 1.0f));
                    body.velocity.z *= (1.0f - clampf(body.friction, 0.0f, 1.0f));
                }
            }
        }
    }

    // Two iterations of static resolution is enough for the shapes we support.
    for (int iteration = 0; iteration < 2; ++iteration) {
        for (auto& entry : bodies_) {
            Body& body = entry.second;
            if (body.type != BodyType::DynamicBody) {
                continue;
            }
            for (const auto& otherEntry : bodies_) {
                if (otherEntry.first == entry.first) {
                    continue;
                }
                resolveBodyAgainstStatic(body, otherEntry.second);
            }
        }
    }

    // Write dynamic transforms back into the scene.
    for (const auto& entry : bodies_) {
        const Body& body = entry.second;
        if (body.type != BodyType::DynamicBody) {
            continue;
        }
        Entity* entity = scene.find(body.entity);
        if (entity == nullptr) {
            continue;
        }
        // Preserve the parent-relative offset so physics only writes world Y/X/Z.
        if (entity->parent != kInvalidEntity) {
            const glm::mat4 parentWorld = scene.worldMatrix(entity->parent);
            const glm::vec3 parentPos(parentWorld[3]);
            entity->transform.position = body.position - parentPos;
        } else {
            entity->transform.position = body.position;
        }
    }
    scene.bumpRevision();
}

RaycastHit PhysicsWorld::raycast(const Scene& scene, const Ray& ray, float maxDistance, EntityId ignore) const {
    RaycastHit best;
    float bestDistance = maxDistance;
    for (const auto& entry : bodies_) {
        const Body& body = entry.second;
        if (body.entity == ignore) {
            continue;
        }
        RayHit hit;
        bool intersects = false;
        glm::vec3 normal(0.0f, 1.0f, 0.0f);
        if (body.shape == ColliderShape::Sphere) {
            intersects = intersectRaySphere(ray, body.position, body.radius, &hit);
            if (intersects) {
                normal = glm::normalize(hit.point - body.position);
            }
        } else {
            intersects = intersectRayAABB(ray, body.bounds(), &hit);
            if (intersects) {
                // Derive the face normal from the entry point.
                const glm::vec3 local = hit.point - body.position;
                const glm::vec3 normalized = local / glm::max(body.halfExtents, glm::vec3(1e-5f));
                const glm::vec3 absN = glm::abs(normalized);
                if (absN.x >= absN.y && absN.x >= absN.z) {
                    normal = glm::vec3(normalized.x > 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f);
                } else if (absN.y >= absN.z) {
                    normal = glm::vec3(0.0f, normalized.y > 0.0f ? 1.0f : -1.0f, 0.0f);
                } else {
                    normal = glm::vec3(0.0f, 0.0f, normalized.z > 0.0f ? 1.0f : -1.0f);
                }
            }
        }
        if (intersects && hit.t >= 0.0f && hit.t < bestDistance) {
            bestDistance = hit.t;
            best.hit = true;
            best.entity = body.entity;
            best.distance = hit.t;
            best.point = hit.point;
            best.normal = normal;
        }
    }
    (void)scene;
    return best;
}

glm::vec3 PhysicsWorld::moveCharacter(Scene& scene, EntityId entity, CharacterState* state,
                                     const glm::vec3& desiredDelta, double deltaSeconds) {
    (void)deltaSeconds;
    if (state == nullptr) {
        return glm::vec3(0.0f);
    }
    Body* body = findBody(entity);
    if (body == nullptr) {
        return glm::vec3(0.0f);
    }
    body->position = state->position;
    const AABB start = body->bounds();
    state->grounded = false;

    // Sweep the move in small sub-steps so a fast character cannot tunnel through
    // thin geometry, sliding along each axis when the full step is blocked.
    glm::vec3 running = body->position;
    auto tryMove = [&](const glm::vec3& candidate) {
        Body probe = *body;
        probe.position = running + candidate;
        const AABB probeBounds = probe.bounds();
        for (const auto& entry : bodies_) {
            if (entry.first == entity) {
                continue;
            }
            const Body& other = entry.second;
            if ((body->layer & other.layerMask) == 0) {
                continue;
            }
            glm::vec3 normal(0.0f);
            float penetration = 0.0f;
            if (boxOverlap(probeBounds, other.bounds(), &normal, &penetration)) {
                if (penetration > 0.0f && normal.y > 0.5f && candidate.y <= 0.0f) {
                    state->grounded = true;
                }
                return false;
            }
        }
        return true;
    };

    const float maxStep = 0.2f;
    const int substeps = std::max(1, static_cast<int>(std::ceil(glm::length(desiredDelta) / maxStep)));
    const glm::vec3 stepDelta = desiredDelta / static_cast<float>(substeps);
    for (int i = 0; i < substeps; ++i) {
        if (tryMove(stepDelta)) {
            running += stepDelta;
            continue;
        }
        bool moved = false;
        const glm::vec3 slideX(stepDelta.x, 0.0f, 0.0f);
        const glm::vec3 slideZ(0.0f, 0.0f, stepDelta.z);
        const glm::vec3 slideY(0.0f, stepDelta.y, 0.0f);
        if (std::fabs(slideX.x) > 1e-5f && tryMove(slideX)) {
            running += slideX;
            moved = true;
        }
        if (std::fabs(slideZ.z) > 1e-5f && tryMove(slideZ)) {
            running += slideZ;
            moved = true;
        }
        if (tryMove(slideY)) {
            if (std::fabs(slideY.y) > 1e-5f) {
                running += slideY;
                moved = true;
            }
        } else if (stepDelta.y < 0.0f) {
            state->grounded = true;
        }
        if (!moved) {
            break;
        }
    }

    body->position = running;
    const glm::vec3 delta = running - state->position;
    state->position = body->position;
    state->velocity = delta;
    const AABB end = body->bounds();
    if (end.min.y <= groundHeight_ + 0.02f) {
        state->grounded = true;
    }
    if (state->grounded) {
        body->position.y = std::max(body->position.y, groundHeight_ + (start.extents().y));
        state->position = body->position;
    }
    Entity* entityPtr = scene.find(entity);
    if (entityPtr != nullptr) {
        entityPtr->transform.position = body->position;
        scene.bumpRevision();
    }
    return delta;
}

Json PhysicsWorld::statsJson() const {
    int dynamicBodies = 0;
    int staticBodies = 0;
    for (const auto& entry : bodies_) {
        if (entry.second.type == BodyType::DynamicBody) {
            ++dynamicBodies;
        } else {
            ++staticBodies;
        }
    }
    return Json{{"bodies", bodies_.size()},
                {"dynamic", dynamicBodies},
                {"static", staticBodies},
                {"steps", steps_},
                {"gravity", {gravity_.x, gravity_.y, gravity_.z}}};
}

}  // namespace burhan
