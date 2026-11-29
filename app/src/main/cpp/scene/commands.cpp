#include "scene/commands.hpp"

#include <algorithm>

#include "core/log.hpp"

namespace burhan {
namespace {

constexpr const char* kTag = "Undo";

// Replaces the serializable payload of an entity while preserving its hierarchy links
// (children are not part of the JSON snapshot).
bool applyEntitySnapshot(Scene& scene, EntityId id, const Json& snapshot) {
    Entity* existing = scene.find(id);
    if (existing == nullptr) {
        return false;
    }
    Entity replacement = Entity::fromJson(snapshot);
    replacement.id = id;
    replacement.parent = existing->parent;
    replacement.children = existing->children;
    replacement.runtimeHandle = existing->runtimeHandle;
    *existing = std::move(replacement);
    scene.bumpRevision();
    return true;
}

class CreateEntityCommandImpl : public Command {
public:
    CreateEntityCommandImpl(Json entity, std::string label)
        : entity_(std::move(entity)), label_(std::move(label)) {
        Entity parsed = Entity::fromJson(entity_);
        id_ = parsed.id;
        parent_ = parsed.parent;
    }
    void apply(Scene& scene) override {
        Entity entity = Entity::fromJson(entity_);
        entity.id = id_;
        entity.parent = parent_;
        scene.insertEntity(std::move(entity));
        scene.bumpRevision();
    }
    void revert(Scene& scene) override {
        scene.destroyEntity(id_);
        scene.bumpRevision();
    }
    const char* label() const override { return label_.c_str(); }

private:
    Json entity_;
    std::string label_;
    EntityId id_ = kInvalidEntity;
    EntityId parent_ = kInvalidEntity;
};

class DeleteEntityCommandImpl : public Command {
public:
    DeleteEntityCommandImpl(std::vector<Json> subtree, std::string label)
        : subtree_(std::move(subtree)), label_(std::move(label)) {
        if (!subtree_.empty()) {
            root_ = Entity::fromJson(subtree_.front()).id;
        }
    }
    void apply(Scene& scene) override {
        scene.destroyEntity(root_);
        scene.bumpRevision();
    }
    void revert(Scene& scene) override {
        // Parents come first in the captured list so links are always valid.
        for (const auto& snapshot : subtree_) {
            scene.insertEntity(Entity::fromJson(snapshot));
        }
        scene.bumpRevision();
    }
    const char* label() const override { return label_.c_str(); }

private:
    std::vector<Json> subtree_;
    std::string label_;
    EntityId root_ = kInvalidEntity;
};

class EditEntityCommandImpl : public Command {
public:
    EditEntityCommandImpl(EntityId id, Json before, Json after, std::string label)
        : id_(id), before_(std::move(before)), after_(std::move(after)), label_(std::move(label)) {}
    void apply(Scene& scene) override { applyEntitySnapshot(scene, id_, after_); }
    void revert(Scene& scene) override { applyEntitySnapshot(scene, id_, before_); }
    const char* label() const override { return label_.c_str(); }

private:
    EntityId id_;
    Json before_;
    Json after_;
    std::string label_;
};

class ReparentCommandImpl : public Command {
public:
    ReparentCommandImpl(EntityId id, EntityId from, EntityId to)
        : id_(id), from_(from), to_(to) {}
    void apply(Scene& scene) override {
        scene.setParent(id_, to_);
        scene.bumpRevision();
    }
    void revert(Scene& scene) override {
        scene.setParent(id_, from_);
        scene.bumpRevision();
    }
    const char* label() const override { return "Reparent"; }

private:
    EntityId id_;
    EntityId from_;
    EntityId to_;
};

class MaterialEditCommandImpl : public Command {
public:
    MaterialEditCommandImpl(AssetId id, Json before, Json after, std::string label)
        : id_(id), before_(std::move(before)), after_(std::move(after)), label_(std::move(label)) {}
    void apply(Scene& scene) override {
        if (auto* material = scene.material(id_)) {
            *material = PbrMaterial::fromJson(after_);
            scene.bumpRevision();
        }
    }
    void revert(Scene& scene) override {
        if (auto* material = scene.material(id_)) {
            *material = PbrMaterial::fromJson(before_);
            scene.bumpRevision();
        }
    }
    const char* label() const override { return label_.c_str(); }

private:
    AssetId id_;
    Json before_;
    Json after_;
    std::string label_;
};

class EnvironmentCommandImpl : public Command {
public:
    EnvironmentCommandImpl(Json before, Json after, std::string label)
        : before_(std::move(before)), after_(std::move(after)), label_(std::move(label)) {}
    void apply(Scene& scene) override {
        scene.setEnvironment(SceneEnvironment::fromJson(after_));
    }
    void revert(Scene& scene) override {
        scene.setEnvironment(SceneEnvironment::fromJson(before_));
    }
    const char* label() const override { return label_.c_str(); }

private:
    Json before_;
    Json after_;
    std::string label_;
};

}  // namespace

void CompositeCommand::apply(Scene& scene) {
    for (auto& command : commands_) {
        if (command) {
            command->apply(scene);
        }
    }
}

void CompositeCommand::revert(Scene& scene) {
    for (auto it = commands_.rbegin(); it != commands_.rend(); ++it) {
        if (*it) {
            (*it)->revert(scene);
        }
    }
}

void UndoStack::push(Scene& scene, std::unique_ptr<Command> command) {
    if (!command) {
        return;
    }
    command->apply(scene);
    undo_.push_back(std::move(command));
    redo_.clear();
    while (undo_.size() > capacity_) {
        undo_.pop_front();
    }
}

void UndoStack::record(std::unique_ptr<Command> command) {
    if (!command) {
        return;
    }
    undo_.push_back(std::move(command));
    redo_.clear();
    while (undo_.size() > capacity_) {
        undo_.pop_front();
    }
}

void UndoStack::pushComposite(Scene& scene, const std::string& label,
                              std::vector<std::unique_ptr<Command>> commands) {
    if (commands.empty()) {
        return;
    }
    push(scene, std::make_unique<CompositeCommand>(label, std::move(commands)));
}

bool UndoStack::undo(Scene& scene) {
    if (undo_.empty()) {
        return false;
    }
    std::unique_ptr<Command> command = std::move(undo_.back());
    undo_.pop_back();
    command->revert(scene);
    redo_.push_back(std::move(command));
    return true;
}

bool UndoStack::redo(Scene& scene) {
    if (redo_.empty()) {
        return false;
    }
    std::unique_ptr<Command> command = std::move(redo_.back());
    redo_.pop_back();
    command->apply(scene);
    undo_.push_back(std::move(command));
    return true;
}

std::string UndoStack::undoLabel() const { return undo_.empty() ? std::string() : undo_.back()->label(); }

std::string UndoStack::redoLabel() const { return redo_.empty() ? std::string() : redo_.back()->label(); }

void UndoStack::clear() {
    undo_.clear();
    redo_.clear();
}

std::unique_ptr<Command> createEntityCommand(const Scene& scene, EntityId id) {
    const Entity* entity = scene.find(id);
    if (entity == nullptr) {
        return nullptr;
    }
    return std::make_unique<CreateEntityCommandImpl>(entity->toJson(), "Create " + entity->name);
}

std::unique_ptr<Command> deleteEntityCommand(const Scene& scene, EntityId id) {
    const Entity* entity = scene.find(id);
    if (entity == nullptr) {
        return nullptr;
    }
    std::vector<Json> snapshots;
    for (EntityId child : scene.subtree(id)) {
        const Entity* node = scene.find(child);
        if (node != nullptr) {
            snapshots.push_back(node->toJson());
        }
    }
    return std::make_unique<DeleteEntityCommandImpl>(std::move(snapshots), "Delete " + entity->name);
}

std::unique_ptr<Command> editEntityCommand(const Scene& scene, EntityId id, const Json& before,
                                           std::string label) {
    const Entity* entity = scene.find(id);
    if (entity == nullptr) {
        return nullptr;
    }
    return std::make_unique<EditEntityCommandImpl>(id, before, entity->toJson(), std::move(label));
}

std::unique_ptr<Command> reparentEntityCommand(const Scene& scene, EntityId id, EntityId newParent) {
    const Entity* entity = scene.find(id);
    if (entity == nullptr || entity->parent == newParent) {
        return nullptr;
    }
    return std::make_unique<ReparentCommandImpl>(id, entity->parent, newParent);
}

std::unique_ptr<Command> editSceneMaterialCommand(const Scene& scene, AssetId id, const Json& before,
                                                  std::string label) {
    const PbrMaterial* material = scene.material(id);
    if (material == nullptr) {
        return nullptr;
    }
    return std::make_unique<MaterialEditCommandImpl>(id, before, material->toJson(), std::move(label));
}

std::unique_ptr<Command> editEnvironmentCommand(const Scene& scene, const Json& before, std::string label) {
    return std::make_unique<EnvironmentCommandImpl>(before, scene.environment().toJson(), std::move(label));
}

}  // namespace burhan
