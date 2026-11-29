// Lua 5.4 gameplay scripting.
//
// Each entity with a ScriptComponent gets its own script instance. Scripts are plain
// Lua chunks that return a table with optional on_start/on_update/on_destroy
// functions (global fallbacks are accepted too). The `burhan` table exposes the
// engine API: entity transforms, spawning, input, timing and physics velocity.
//
// Errors never crash the engine: they are captured with lua_pcall, reported through
// the Logger (and therefore the editor Console) and the failing script is disabled.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "core/uuid.hpp"
#include "platform/file_system.hpp"
#include "scene/scene.hpp"

struct lua_State;

namespace burhan {

class PhysicsWorld;

struct InputState {
    bool keys[256] = {false};
    float axisX = 0.0f;
    float axisY = 0.0f;
    bool jumpPressed = false;

    void setKey(int keyCode, bool down);
    bool keyDown(int keyCode) const;
    void reset();
};

class ScriptSystem {
public:
    ScriptSystem();
    ~ScriptSystem();
    ScriptSystem(const ScriptSystem&) = delete;
    ScriptSystem& operator=(const ScriptSystem&) = delete;

    bool initialize(std::string* error);
    void shutdown();
    bool ready() const { return state_ != nullptr; }

    void setFileSystem(FileSystem* fs) { fs_ = fs; }
    void setPhysics(PhysicsWorld* physics) { physics_ = physics; }
    InputState& input() { return input_; }
    const InputState& input() const { return input_; }

    // Drops all script instances (play mode start/stop).
    void resetInstances(Scene& scene);
    // Runs on_start once per script and on_update every frame.
    void update(Scene& scene, double deltaSeconds);

    size_t activeInstanceCount() const { return instances_.size(); }
    const std::vector<std::string>& errors() const { return errors_; }
    void clearErrors() { errors_.clear(); }

    // Scene currently being updated (scripts resolve entity handles through it).
    Scene* activeScene() const { return activeScene_; }

    double elapsedSeconds() const { return elapsed_; }
    double deltaSeconds() const { return delta_; }

    uint32_t handleForEntity(EntityId id);
    EntityId entityForHandle(uint32_t handle) const;
    PhysicsWorld* physics() const { return physics_; }

private:
    struct Instance {
        int tableRef = -1;  // registry reference to the script table
        bool started = false;
        bool failed = false;
        std::string path;
    };

    bool loadScript(Scene& scene, EntityId entity, const std::string& path, Instance* instance, uint32_t handle);
    bool callFunction(Scene& scene, Instance& instance, const char* name, uint32_t handle, double deltaSeconds,
                      bool withDelta);
    void registerApi();
    void reportLuaError(const std::string& context);

    lua_State* state_ = nullptr;
    FileSystem* fs_ = nullptr;
    PhysicsWorld* physics_ = nullptr;
    InputState input_;
    std::unordered_map<EntityId, Instance> instances_;
    std::unordered_map<uint32_t, EntityId> handleToEntity_;
    std::unordered_map<EntityId, uint32_t> entityToHandle_;
    std::vector<std::string> errors_;
    uint32_t nextHandle_ = 1;
    Scene* activeScene_ = nullptr;
    double elapsed_ = 0.0;
    double delta_ = 0.0;
};

}  // namespace burhan
