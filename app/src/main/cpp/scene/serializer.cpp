#include "scene/serializer.hpp"

#include <set>

#include "core/log.hpp"

namespace burhan {

Json SceneSerializer::toJson(const Scene& scene) {
    Json json;
    json["format"] = "burhan.scene";
    json["version"] = kFormatVersion;
    json["name"] = scene.name();
    json["environment"] = scene.environment().toJson();
    json["selected"] = scene.selected() == kInvalidEntity ? Json() : Json(idToHex(scene.selected()));

    Json entities = Json::array();
    if (scene.entityCount() > 0) {
        for (EntityId id : scene.allEntities()) {
            const Entity* entity = scene.find(id);
            if (entity != nullptr) {
                entities.push_back(entity->toJson());
            }
        }
    }
    json["entities"] = std::move(entities);

    Json materials = Json::array();
    for (const auto& entry : scene.materials()) {
        Json m = entry.second.toJson();
        m["id"] = idToHex(entry.first);
        materials.push_back(std::move(m));
    }
    json["materials"] = std::move(materials);
    return json;
}

Status SceneSerializer::fromJson(Scene* scene, const Json& json) {
    if (scene == nullptr) {
        return Status::failure("null scene");
    }
    if (!json.is_object()) {
        return Status::failure("scene json is not an object");
    }
    const auto formatIt = json.find("format");
    if (formatIt != json.end() && formatIt->is_string() && formatIt->get<std::string>() != "burhan.scene") {
        return Status::failure("not a Burhan scene file");
    }
    const int version = jsonValue<int>(json, "version", kFormatVersion);
    if (version > kFormatVersion) {
        return Status::failure("scene was written by a newer engine (format " + std::to_string(version) + ")");
    }

    scene->clear();
    scene->setName(jsonValue<std::string>(json, "name", "Untitled Scene"));
    const auto envIt = json.find("environment");
    if (envIt != json.end() && envIt->is_object()) {
        scene->setEnvironment(SceneEnvironment::fromJson(*envIt));
    }

    const auto materialsIt = json.find("materials");
    if (materialsIt != json.end() && materialsIt->is_array()) {
        for (const auto& m : *materialsIt) {
            AssetId id = 0;
            const auto idIt = m.find("id");
            if (idIt == m.end() || !idIt->is_string() || !idFromHex(idIt->get<std::string>(), &id)) {
                continue;
            }
            PbrMaterial material = PbrMaterial::fromJson(m);
            material.normalize();
            scene->putMaterial(id, material);
        }
    }

    const auto entitiesIt = json.find("entities");
    if (entitiesIt != json.end() && entitiesIt->is_array()) {
        std::vector<Entity> pending;
        pending.reserve(entitiesIt->size());
        for (const auto& e : *entitiesIt) {
            if (e.is_object()) {
                pending.push_back(Entity::fromJson(e));
            }
        }
        // Insert parents before children so every hierarchy link resolves.
        std::set<EntityId> inserted;
        bool progress = true;
        while (!pending.empty() && progress) {
            progress = false;
            for (auto it = pending.begin(); it != pending.end();) {
                if (it->parent != kInvalidEntity && inserted.count(it->parent) == 0) {
                    ++it;
                    continue;
                }
                const EntityId id = it->id;
                const bool ok = scene->insertEntity(*it);
                if (ok) {
                    inserted.insert(id);
                    progress = true;
                }
                it = pending.erase(it);
            }
        }
        // Entities whose parent link is dangling are recovered as roots rather than dropped.
        for (auto& entity : pending) {
            BURHAN_WARN("SceneSerializer",
                        "entity '" << entity.name << "' had a dangling parent link; re-parented to root");
            entity.parent = kInvalidEntity;
            entity.children.clear();
            scene->insertEntity(entity);
        }
    }

    const auto selectedIt = json.find("selected");
    if (selectedIt != json.end() && selectedIt->is_string()) {
        EntityId id = kInvalidEntity;
        if (idFromHex(selectedIt->get<std::string>(), &id) && scene->contains(id)) {
            scene->select(id);
        }
    }
    scene->bumpRevision();
    return Status::success();
}

Status SceneSerializer::save(const Scene& scene, FileSystem& fs, const std::string& path) {
    const Json json = toJson(scene);
    const std::string text = json.dump(2);
    if (!fs.writeText(path, text)) {
        return Status::failure("failed to write " + path);
    }
    return Status::success();
}

Status SceneSerializer::load(Scene* scene, FileSystem& fs, const std::string& path) {
    std::string text;
    if (!fs.readText(path, &text)) {
        return Status::failure("cannot read " + path);
    }
    const Json json = parseJsonOr(text, Json());
    if (json.is_null() || json.is_discarded()) {
        return Status::failure("malformed JSON in " + path);
    }
    Status status = fromJson(scene, json);
    if (status) {
        scene->setName(jsonValue<std::string>(json, "name", scene->name()));
    }
    return status;
}

}  // namespace burhan
