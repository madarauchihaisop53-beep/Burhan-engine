// Entity + component model.
//
// BURHAN uses an entity/component design with a stable 64-bit id per entity and an
// explicit parent/child hierarchy. Components are plain data structs (SOA is not
// needed yet: scenes are editor-sized). Every component knows how to serialize
// itself, which is what makes scenes, undo/redo, prefabs and AI edits share one
// validated representation.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "core/uuid.hpp"
#include "math/math.hpp"
#include "rendering/material.hpp"

namespace burhan {

enum class LightType : int { Directional = 0, Point = 1, Spot = 2 };

struct MeshRendererComponent {
    AssetId meshAsset = 0;
    AssetId materialAsset = 0;
    bool castShadow = true;
    bool visible = true;

    Json toJson() const;
    static MeshRendererComponent fromJson(const Json& j);
};

struct CameraComponent {
    float fovYDegrees = 60.0f;
    float nearZ = 0.05f;
    float farZ = 500.0f;
    bool primary = true;

    Json toJson() const;
    static CameraComponent fromJson(const Json& j);
};

struct LightComponent {
    LightType type = LightType::Point;
    glm::vec3 color{1.0f};
    float intensity = 5.0f;
    float range = 10.0f;
    float spotAngleDegrees = 45.0f;
    bool castShadow = false;

    Json toJson() const;
    static LightComponent fromJson(const Json& j);
};

enum class BodyType : int { StaticBody = 0, DynamicBody = 1, KinematicBody = 2 };
enum class ColliderShape : int { Box = 0, Sphere = 1 };

struct RigidBodyComponent {
    BodyType bodyType = BodyType::StaticBody;
    ColliderShape shape = ColliderShape::Box;
    float mass = 1.0f;
    float friction = 0.6f;
    float restitution = 0.1f;
    glm::vec3 halfExtents{0.5f};
    float radius = 0.5f;
    bool useGravity = true;
    // Collision layers: two bodies collide only when (layerA & layerMaskB) != 0.
    uint32_t layer = 1u;
    uint32_t layerMask = 0xFFFFFFFFu;

    Json toJson() const;
    static RigidBodyComponent fromJson(const Json& j);
};

struct ScriptComponent {
    std::string scriptPath;  // relative to the project scripts/ folder
    bool enabled = true;
    bool started = false;

    Json toJson() const;
    static ScriptComponent fromJson(const Json& j);
};

struct AudioSourceComponent {
    AssetId clipAsset = 0;
    float volume = 1.0f;
    float pitch = 1.0f;
    bool loop = false;
    bool playOnAwake = false;
    bool spatial = true;
    float minDistance = 1.0f;
    float maxDistance = 30.0f;

    Json toJson() const;
    static AudioSourceComponent fromJson(const Json& j);
};

struct Entity {
    EntityId id = kInvalidEntity;
    std::string name = "Entity";
    bool enabled = true;
    Transform transform;
    EntityId parent = kInvalidEntity;
    std::vector<EntityId> children;

    std::optional<MeshRendererComponent> mesh;
    std::optional<CameraComponent> camera;
    std::optional<LightComponent> light;
    std::optional<RigidBodyComponent> rigidBody;
    std::optional<ScriptComponent> script;
    std::optional<AudioSourceComponent> audio;

    // Unique-per-entity runtime bookkeeping (physics handle, script instance id).
    uint32_t runtimeHandle = 0;

    bool hasMesh() const { return mesh.has_value(); }
    bool hasCamera() const { return camera.has_value(); }
    bool hasLight() const { return light.has_value(); }
    bool hasRigidBody() const { return rigidBody.has_value(); }
    bool hasScript() const { return script.has_value(); }
    bool hasAudio() const { return audio.has_value(); }

    Json toJson() const;
    static Entity fromJson(const Json& j);
};

}  // namespace burhan
