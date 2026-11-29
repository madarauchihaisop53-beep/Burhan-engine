// The scene is the single source of truth shared by the runtime, the editor panels
// and the AI tool layer. Anything that mutates it goes through a command (undo/redo)
// or through the AI tool layer which itself emits commands.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "core/json.hpp"
#include "core/uuid.hpp"
#include "rendering/material.hpp"
#include "rendering/shadow_map.hpp"
#include "scene/entity.hpp"

namespace burhan {

struct SceneEnvironment {
    glm::vec3 skyTop{0.055f, 0.09f, 0.16f};
    glm::vec3 skyHorizon{0.36f, 0.45f, 0.56f};
    glm::vec3 groundColor{0.19f, 0.18f, 0.17f};
    float ambientIntensity = 0.35f;
    float exposure = 1.0f;
    bool shadowsEnabled = true;
    int shadowMapSize = 1024;
    DirectionalLight sun;

    Json toJson() const;
    static SceneEnvironment fromJson(const Json& j);
};

class Scene {
public:
    explicit Scene(std::string name = "Untitled Scene");

    const std::string& name() const { return name_; }
    void setName(std::string name) { name_ = std::move(name); bumpRevision(); }

    // --- entities -------------------------------------------------------------
    EntityId createEntity(const std::string& name, EntityId parent = kInvalidEntity);
    // Inserts an externally constructed entity (deserialization, undo, prefabs).
    bool insertEntity(Entity entity);
    bool destroyEntity(EntityId id);
    Entity* find(EntityId id);
    const Entity* find(EntityId id) const;
    bool contains(EntityId id) const;
    Entity* findByRuntimeHandle(uint32_t handle);
    std::vector<EntityId> subtree(EntityId rootId) const;
    std::vector<EntityId> rootEntities() const;
    std::vector<EntityId> allEntities() const;
    size_t entityCount() const { return entities_.size(); }
    const std::unordered_map<EntityId, Entity>& entities() const { return entities_; }

    bool renameEntity(EntityId id, const std::string& name);
    // Rejects cycles and missing parents; kInvalidEntity makes the entity a root.
    bool setParent(EntityId child, EntityId parent);
    glm::mat4 worldMatrix(EntityId id) const;
    glm::vec3 worldPosition(EntityId id) const;
    AABB worldBounds(EntityId id) const;
    AABB sceneBounds() const;

    EntityId primaryCamera() const;
    EntityId sunLight() const;
    std::vector<EntityId> lightEntities() const;

    // --- materials ------------------------------------------------------------
    AssetId createMaterial(const std::string& name, const PbrMaterial& material = PbrMaterial{});
    PbrMaterial* material(AssetId id);
    const PbrMaterial* material(AssetId id) const;
    bool removeMaterial(AssetId id);
    // Inserts a material with an explicit id (scene loading, prefab instantiation).
    bool putMaterial(AssetId id, const PbrMaterial& material);
    const std::unordered_map<AssetId, PbrMaterial>& materials() const { return materials_; }

    // --- selection ------------------------------------------------------------
    void select(EntityId id) { selected_ = id; bumpRevision(); }
    EntityId selected() const { return selected_; }

    // --- environment ----------------------------------------------------------
    SceneEnvironment& environment() { return environment_; }
    const SceneEnvironment& environment() const { return environment_; }
    void setEnvironment(const SceneEnvironment& env) { environment_ = env; bumpRevision(); }

    // --- change tracking ------------------------------------------------------
    uint64_t revision() const { return revision_; }
    void bumpRevision() { ++revision_; }

    void clear();

private:
    void detachFromParent(Entity& entity);
    void collectOrdered(EntityId id, std::vector<EntityId>* out) const;

    std::string name_;
    std::unordered_map<EntityId, Entity> entities_;
    std::unordered_map<AssetId, PbrMaterial> materials_;
    std::vector<EntityId> roots_;
    SceneEnvironment environment_;
    EntityId selected_ = kInvalidEntity;
    uint64_t revision_ = 1;
};

}  // namespace burhan
