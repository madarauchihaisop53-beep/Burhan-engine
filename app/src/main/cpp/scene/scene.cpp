#include "scene/scene.hpp"

#include <algorithm>
#include <array>
#include <set>

#include "core/log.hpp"

namespace burhan {

Json SceneEnvironment::toJson() const {
    return Json{{"skyTop", {skyTop.x, skyTop.y, skyTop.z}},
                {"skyHorizon", {skyHorizon.x, skyHorizon.y, skyHorizon.z}},
                {"groundColor", {groundColor.x, groundColor.y, groundColor.z}},
                {"ambientIntensity", ambientIntensity},
                {"exposure", exposure},
                {"shadowsEnabled", shadowsEnabled},
                {"shadowMapSize", shadowMapSize},
                {"sunDirection", {sun.direction.x, sun.direction.y, sun.direction.z}},
                {"sunColor", {sun.color.x, sun.color.y, sun.color.z}},
                {"sunIntensity", sun.intensity},
                {"sunCastShadow", sun.castShadow}};
}

namespace {
glm::vec3 readVec3(const Json& j, const char* key, glm::vec3 fallback) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array() || it->size() < 3) {
        return fallback;
    }
    return glm::vec3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
}
}  // namespace

SceneEnvironment SceneEnvironment::fromJson(const Json& j) {
    SceneEnvironment env;
    env.skyTop = readVec3(j, "skyTop", env.skyTop);
    env.skyHorizon = readVec3(j, "skyHorizon", env.skyHorizon);
    env.groundColor = readVec3(j, "groundColor", env.groundColor);
    env.ambientIntensity = clampf(jsonValue<float>(j, "ambientIntensity", env.ambientIntensity), 0.0f, 4.0f);
    env.exposure = clampf(jsonValue<float>(j, "exposure", env.exposure), 0.05f, 8.0f);
    env.shadowsEnabled = jsonValue<bool>(j, "shadowsEnabled", env.shadowsEnabled);
    env.shadowMapSize = jsonValue<int>(j, "shadowMapSize", env.shadowMapSize);
    env.sun.direction = readVec3(j, "sunDirection", env.sun.direction);
    env.sun.color = readVec3(j, "sunColor", env.sun.color);
    env.sun.intensity = clampf(jsonValue<float>(j, "sunIntensity", env.sun.intensity), 0.0f, 100.0f);
    env.sun.castShadow = jsonValue<bool>(j, "sunCastShadow", env.sun.castShadow);
    return env;
}

Scene::Scene(std::string name) : name_(std::move(name)) {}

EntityId Scene::createEntity(const std::string& name, EntityId parent) {
    Entity entity;
    entity.id = Ids::nextEntity();
    entity.name = name.empty() ? "Entity" : name;
    if (parent != kInvalidEntity) {
        const auto parentIt = entities_.find(parent);
        if (parentIt != entities_.end()) {
            entity.parent = parent;
        }
    }
    const EntityId id = entity.id;
    entities_.emplace(id, std::move(entity));
    if (parent != kInvalidEntity && entities_.count(parent) > 0) {
        entities_[parent].children.push_back(id);
    } else {
        roots_.push_back(id);
    }
    bumpRevision();
    return id;
}

bool Scene::insertEntity(Entity entity) {
    if (entity.id == kInvalidEntity) {
        entity.id = Ids::nextEntity();
    }
    if (entities_.count(entity.id) > 0) {
        return false;
    }
    const EntityId id = entity.id;
    EntityId parent = entity.parent;
    if (parent != kInvalidEntity && entities_.count(parent) == 0) {
        parent = kInvalidEntity;
        entity.parent = kInvalidEntity;
    }
    entity.children.clear();
    entities_.emplace(id, std::move(entity));
    if (parent != kInvalidEntity) {
        entities_[parent].children.push_back(id);
    } else {
        roots_.push_back(id);
    }
    bumpRevision();
    return true;
}

void Scene::detachFromParent(Entity& entity) {
    if (entity.parent != kInvalidEntity) {
        const auto parentIt = entities_.find(entity.parent);
        if (parentIt != entities_.end()) {
            auto& siblings = parentIt->second.children;
            siblings.erase(std::remove(siblings.begin(), siblings.end(), entity.id), siblings.end());
        }
        entity.parent = kInvalidEntity;
    } else {
        roots_.erase(std::remove(roots_.begin(), roots_.end(), entity.id), roots_.end());
    }
}

bool Scene::destroyEntity(EntityId id) {
    const auto it = entities_.find(id);
    if (it == entities_.end()) {
        return false;
    }
    // Depth-first destruction of the whole subtree.
    const std::vector<EntityId> children = it->second.children;
    for (EntityId child : children) {
        destroyEntity(child);
    }
    Entity& entity = it->second;
    detachFromParent(entity);
    if (selected_ == id) {
        selected_ = kInvalidEntity;
    }
    entities_.erase(it);
    bumpRevision();
    return true;
}

Entity* Scene::find(EntityId id) {
    const auto it = entities_.find(id);
    return it == entities_.end() ? nullptr : &it->second;
}

const Entity* Scene::find(EntityId id) const {
    const auto it = entities_.find(id);
    return it == entities_.end() ? nullptr : &it->second;
}

bool Scene::contains(EntityId id) const { return entities_.count(id) > 0; }

Entity* Scene::findByRuntimeHandle(uint32_t handle) {
    if (handle == 0) {
        return nullptr;
    }
    for (auto& entry : entities_) {
        if (entry.second.runtimeHandle == handle) {
            return &entry.second;
        }
    }
    return nullptr;
}

void Scene::collectOrdered(EntityId id, std::vector<EntityId>* out) const {
    const auto it = entities_.find(id);
    if (it == entities_.end()) {
        return;
    }
    out->push_back(id);
    for (EntityId child : it->second.children) {
        collectOrdered(child, out);
    }
}

std::vector<EntityId> Scene::subtree(EntityId rootId) const {
    std::vector<EntityId> out;
    collectOrdered(rootId, &out);
    return out;
}

std::vector<EntityId> Scene::rootEntities() const { return roots_; }

std::vector<EntityId> Scene::allEntities() const {
    std::vector<EntityId> out;
    out.reserve(entities_.size());
    for (EntityId root : roots_) {
        collectOrdered(root, &out);
    }
    // Defensive: entities whose root link was lost still show up in the editor.
    if (out.size() != entities_.size()) {
        std::set<EntityId> seen(out.begin(), out.end());
        for (const auto& entry : entities_) {
            if (seen.insert(entry.first).second) {
                out.push_back(entry.first);
            }
        }
    }
    return out;
}

bool Scene::renameEntity(EntityId id, const std::string& name) {
    Entity* entity = find(id);
    if (entity == nullptr || name.empty()) {
        return false;
    }
    entity->name = name;
    bumpRevision();
    return true;
}

bool Scene::setParent(EntityId child, EntityId parent) {
    if (child == parent) {
        return false;
    }
    Entity* childEntity = find(child);
    if (childEntity == nullptr) {
        return false;
    }
    if (parent != kInvalidEntity) {
        if (find(parent) == nullptr) {
            return false;
        }
        // Reject cycles: walking up from the new parent must not reach the child.
        EntityId cursor = parent;
        int depth = 0;
        while (cursor != kInvalidEntity && depth < 4096) {
            if (cursor == child) {
                return false;
            }
            const Entity* node = find(cursor);
            cursor = node != nullptr ? node->parent : kInvalidEntity;
            ++depth;
        }
    }
    detachFromParent(*childEntity);
    childEntity->parent = parent;
    if (parent == kInvalidEntity) {
        roots_.push_back(child);
    } else {
        entities_[parent].children.push_back(child);
    }
    bumpRevision();
    return true;
}

glm::mat4 Scene::worldMatrix(EntityId id) const {
    // Transform chains are shallow in practice: an inline array keeps this allocation-free on the
    // per-frame path (it used to allocate one std::vector per call, per entity, per frame).
    constexpr size_t kInlineDepth = 64;
    std::array<const Entity*, kInlineDepth> inlineChain{};
    std::vector<const Entity*> overflow;
    const Entity** chain = inlineChain.data();
    size_t depth = 0;
    const Entity* cursor = find(id);
    while (cursor != nullptr && depth < 4096) {
        if (depth < kInlineDepth) {
            inlineChain[depth] = cursor;
        } else {
            if (overflow.empty()) {
                overflow.assign(inlineChain.begin(), inlineChain.end());
            }
            overflow.push_back(cursor);
            chain = overflow.data();
        }
        cursor = cursor->parent != kInvalidEntity ? find(cursor->parent) : nullptr;
        ++depth;
    }
    glm::mat4 result(1.0f);
    for (size_t i = depth; i > 0; --i) {
        result = result * chain[i - 1]->transform.matrix();
    }
    return result;
}

glm::vec3 Scene::worldPosition(EntityId id) const {
    const glm::mat4 world = worldMatrix(id);
    return glm::vec3(world[3]);
}

AABB Scene::worldBounds(EntityId id) const {
    const Entity* entity = find(id);
    AABB bounds;
    if (entity == nullptr) {
        return bounds;
    }
    const glm::mat4 world = worldMatrix(id);
    if (entity->hasMesh()) {
        // Precise bounds come from the mesh asset; the scene only knows the transform,
        // so use a unit cube around the origin which the renderer/renderer-side asset
        // lookup can tighten. This is also what the selection outline uses.
        bounds.grow(glm::vec3(world * glm::vec4(-0.5f, -0.5f, -0.5f, 1.0f)));
        bounds.grow(glm::vec3(world * glm::vec4(0.5f, 0.5f, 0.5f, 1.0f)));
    } else {
        bounds.grow(glm::vec3(world[3]));
    }
    for (EntityId child : entity->children) {
        const AABB childBounds = worldBounds(child);
        if (childBounds.valid) {
            bounds.grow(childBounds.min);
            bounds.grow(childBounds.max);
        }
    }
    return bounds;
}

AABB Scene::sceneBounds() const {
    AABB bounds;
    for (EntityId id : roots_) {
        const AABB subtreeBounds = worldBounds(id);
        if (subtreeBounds.valid) {
            bounds.grow(subtreeBounds.min);
            bounds.grow(subtreeBounds.max);
        }
    }
    return bounds;
}

EntityId Scene::primaryCamera() const {
    EntityId fallback = kInvalidEntity;
    for (const auto& entry : entities_) {
        if (entry.second.camera.has_value()) {
            if (entry.second.camera->primary) {
                return entry.first;
            }
            if (fallback == kInvalidEntity) {
                fallback = entry.first;
            }
        }
    }
    return fallback;
}

EntityId Scene::sunLight() const {
    for (const auto& entry : entities_) {
        if (entry.second.light.has_value() && entry.second.light->type == LightType::Directional) {
            return entry.first;
        }
    }
    return kInvalidEntity;
}

std::vector<EntityId> Scene::lightEntities() const {
    std::vector<EntityId> out;
    for (const auto& entry : entities_) {
        if (entry.second.light.has_value()) {
            out.push_back(entry.first);
        }
    }
    return out;
}

AssetId Scene::createMaterial(const std::string& name, const PbrMaterial& material) {
    const AssetId id = Ids::nextAsset();
    PbrMaterial copy = material;
    copy.name = name;
    copy.normalize();
    materials_.emplace(id, std::move(copy));
    bumpRevision();
    return id;
}

PbrMaterial* Scene::material(AssetId id) {
    const auto it = materials_.find(id);
    return it == materials_.end() ? nullptr : &it->second;
}

const PbrMaterial* Scene::material(AssetId id) const {
    const auto it = materials_.find(id);
    return it == materials_.end() ? nullptr : &it->second;
}

bool Scene::removeMaterial(AssetId id) {
    if (materials_.erase(id) == 0) {
        return false;
    }
    for (auto& entry : entities_) {
        if (entry.second.mesh.has_value() && entry.second.mesh->materialAsset == id) {
            entry.second.mesh->materialAsset = 0;
        }
    }
    bumpRevision();
    return true;
}

bool Scene::putMaterial(AssetId id, const PbrMaterial& material) {
    PbrMaterial copy = material;
    copy.normalize();
    materials_[id] = std::move(copy);
    bumpRevision();
    return true;
}

void Scene::clear() {
    entities_.clear();
    materials_.clear();
    roots_.clear();
    selected_ = kInvalidEntity;
    bumpRevision();
}

}  // namespace burhan
