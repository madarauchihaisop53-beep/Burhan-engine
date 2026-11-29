// Undo/redo architecture.
//
// Every mutation the editor or the AI performs is expressed as a Command. Commands
// are built from scene snapshots (JSON) which keeps them correct across future
// component additions, and they are re-applied deterministically.
#pragma once

#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "scene/scene.hpp"

namespace burhan {

class Command {
public:
    virtual ~Command() = default;
    virtual void apply(Scene& scene) = 0;
    virtual void revert(Scene& scene) = 0;
    virtual const char* label() const = 0;
};

// Generic command built from two callbacks. Used for edits that do not map to a
// single component snapshot (material creation, project file writes from the AI layer).
class LambdaCommand : public Command {
public:
    using Action = std::function<void(Scene&)>;
    LambdaCommand(std::string label, Action apply, Action revert)
        : label_(std::move(label)), apply_(std::move(apply)), revert_(std::move(revert)) {}
    void apply(Scene& scene) override {
        if (apply_) {
            apply_(scene);
        }
    }
    void revert(Scene& scene) override {
        if (revert_) {
            revert_(scene);
        }
    }
    const char* label() const override { return label_.c_str(); }

private:
    std::string label_;
    Action apply_;
    Action revert_;
};

class CompositeCommand : public Command {
public:
    CompositeCommand(std::string label, std::vector<std::unique_ptr<Command>> commands)
        : label_(std::move(label)), commands_(std::move(commands)) {}
    void apply(Scene& scene) override;
    void revert(Scene& scene) override;
    const char* label() const override { return label_.c_str(); }

private:
    std::string label_;
    std::vector<std::unique_ptr<Command>> commands_;
};

class UndoStack {
public:
    explicit UndoStack(size_t capacity = 256) : capacity_(capacity == 0 ? 1 : capacity) {}

    // Applies the command and records it for undo. Clears the redo branch.
    void push(Scene& scene, std::unique_ptr<Command> command);
    void pushComposite(Scene& scene, const std::string& label,
                       std::vector<std::unique_ptr<Command>> commands);

    // Records a command whose effect has already been applied by the caller
    // (used by the AI tool layer, where the tool mutates the scene directly).
    void record(std::unique_ptr<Command> command);

    bool undo(Scene& scene);
    bool redo(Scene& scene);

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    size_t undoDepth() const { return undo_.size(); }
    size_t redoDepth() const { return redo_.size(); }
    std::string undoLabel() const;
    std::string redoLabel() const;
    void clear();

private:
    std::deque<std::unique_ptr<Command>> undo_;
    std::deque<std::unique_ptr<Command>> redo_;
    size_t capacity_;
};

// --- factories ----------------------------------------------------------------
std::unique_ptr<Command> createEntityCommand(const Scene& scene, EntityId id);
std::unique_ptr<Command> deleteEntityCommand(const Scene& scene, EntityId id);
// Captures the current state as "after" and the supplied snapshot as "before".
std::unique_ptr<Command> editEntityCommand(const Scene& scene, EntityId id, const Json& before,
                                           std::string label);
std::unique_ptr<Command> reparentEntityCommand(const Scene& scene, EntityId id, EntityId newParent);
std::unique_ptr<Command> editSceneMaterialCommand(const Scene& scene, AssetId id, const Json& before,
                                                  std::string label);
std::unique_ptr<Command> editEnvironmentCommand(const Scene& scene, const Json& before, std::string label);

}  // namespace burhan
