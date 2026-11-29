#include "scripting/script_system.hpp"

#include <cmath>
#include <cstring>

#include "core/log.hpp"
#include "physics/physics_world.hpp"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

namespace burhan {
namespace {

constexpr const char* kTag = "Lua";

ScriptSystem* systemFromUpvalue(lua_State* L) {
    return static_cast<ScriptSystem*>(lua_touserdata(L, lua_upvalueindex(1)));
}

Entity* entityFromHandle(lua_State* L, ScriptSystem* system, int index) {
    if (!lua_isnumber(L, index) || system->activeScene() == nullptr) {
        return nullptr;
    }
    const uint32_t handle = static_cast<uint32_t>(lua_tointeger(L, index));
    const EntityId id = system->entityForHandle(handle);
    if (id == kInvalidEntity) {
        return nullptr;
    }
    return system->activeScene()->find(id);
}

int pushVec3(lua_State* L, const glm::vec3& value) {
    lua_pushnumber(L, value.x);
    lua_pushnumber(L, value.y);
    lua_pushnumber(L, value.z);
    return 3;
}

glm::vec3 readVec3(lua_State* L, int firstIndex) {
    return glm::vec3(static_cast<float>(luaL_checknumber(L, firstIndex)),
                     static_cast<float>(luaL_checknumber(L, firstIndex + 1)),
                     static_cast<float>(luaL_checknumber(L, firstIndex + 2)));
}

// --- burhan.* ----------------------------------------------------------------
int l_log(lua_State* L) {
    const char* message = luaL_tolstring(L, 1, nullptr);
    const std::string text = message != nullptr ? std::string(message) : std::string();
    BURHAN_INFO(kTag, text);
    lua_pop(L, 1);
    return 0;
}

int l_time(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    lua_pushnumber(L, system->elapsedSeconds());
    return 1;
}

int l_delta_time(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    lua_pushnumber(L, system->deltaSeconds());
    return 1;
}

int l_get_position(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr) {
        return 0;
    }
    return pushVec3(L, system->activeScene()->worldPosition(entity->id));
}

int l_set_position(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr) {
        return 0;
    }
    const glm::vec3 value = readVec3(L, 2);
    if (entity->parent != kInvalidEntity) {
        const glm::vec3 parentPosition(system->activeScene()->worldMatrix(entity->parent)[3]);
        entity->transform.position = value - parentPosition;
    } else {
        entity->transform.position = value;
    }
    system->activeScene()->bumpRevision();
    return 0;
}

int l_translate(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr) {
        return 0;
    }
    entity->transform.position += readVec3(L, 2);
    system->activeScene()->bumpRevision();
    return 0;
}

int l_get_rotation(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr) {
        return 0;
    }
    return pushVec3(L, entity->transform.eulerDegrees());
}

int l_set_rotation(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr) {
        return 0;
    }
    entity->transform.setEulerDegrees(readVec3(L, 2));
    system->activeScene()->bumpRevision();
    return 0;
}

int l_get_scale(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr) {
        return 0;
    }
    return pushVec3(L, entity->transform.scale);
}

int l_set_scale(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr) {
        return 0;
    }
    entity->transform.scale = readVec3(L, 2);
    system->activeScene()->bumpRevision();
    return 0;
}

int l_find(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    if (system->activeScene() == nullptr || name == nullptr) {
        lua_pushinteger(L, 0);
        return 1;
    }
    for (EntityId id : system->activeScene()->allEntities()) {
        const Entity* entity = system->activeScene()->find(id);
        if (entity != nullptr && entity->name == name) {
            lua_pushinteger(L, static_cast<lua_Integer>(system->handleForEntity(id)));
            return 1;
        }
    }
    lua_pushinteger(L, 0);
    return 1;
}

int l_spawn(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    if (system->activeScene() == nullptr) {
        lua_pushinteger(L, 0);
        return 1;
    }
    const char* name = luaL_checkstring(L, 1);
    const glm::vec3 position = readVec3(L, 2);
    const EntityId id = system->activeScene()->createEntity(name != nullptr ? name : "Spawned");
    Entity* entity = system->activeScene()->find(id);
    if (entity != nullptr) {
        entity->transform.position = position;
        MeshRendererComponent renderer;
        entity->mesh = renderer;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(system->handleForEntity(id)));
    return 1;
}

int l_destroy(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity != nullptr && system->activeScene() != nullptr) {
        system->activeScene()->destroyEntity(entity->id);
    }
    return 0;
}

int l_key_down(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    const int code = static_cast<int>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, system->input().keyDown(code) ? 1 : 0);
    return 1;
}

int l_axis_x(lua_State* L) {
    lua_pushnumber(L, systemFromUpvalue(L)->input().axisX);
    return 1;
}

int l_axis_y(lua_State* L) {
    lua_pushnumber(L, systemFromUpvalue(L)->input().axisY);
    return 1;
}

int l_set_velocity(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity != nullptr && system->physics() != nullptr) {
        system->physics()->setVelocity(entity->id, readVec3(L, 2));
    }
    return 0;
}

int l_get_velocity(lua_State* L) {
    ScriptSystem* system = systemFromUpvalue(L);
    Entity* entity = entityFromHandle(L, system, 1);
    if (entity == nullptr || system->physics() == nullptr) {
        return 0;
    }
    return pushVec3(L, system->physics()->velocityOf(entity->id));
}

struct ApiEntry {
    const char* name;
    lua_CFunction fn;
};

const ApiEntry kApi[] = {
    {"log", l_log},
    {"time", l_time},
    {"delta_time", l_delta_time},
    {"get_position", l_get_position},
    {"set_position", l_set_position},
    {"translate", l_translate},
    {"get_rotation", l_get_rotation},
    {"set_rotation", l_set_rotation},
    {"get_scale", l_get_scale},
    {"set_scale", l_set_scale},
    {"find", l_find},
    {"spawn", l_spawn},
    {"destroy", l_destroy},
    {"key_down", l_key_down},
    {"axis_x", l_axis_x},
    {"axis_y", l_axis_y},
    {"set_velocity", l_set_velocity},
    {"get_velocity", l_get_velocity},
};

}  // namespace

void InputState::setKey(int keyCode, bool down) {
    if (keyCode >= 0 && keyCode < 256) {
        keys[keyCode] = down;
    }
}

bool InputState::keyDown(int keyCode) const {
    return keyCode >= 0 && keyCode < 256 && keys[keyCode];
}

void InputState::reset() {
    std::memset(keys, 0, sizeof(keys));
    axisX = 0.0f;
    axisY = 0.0f;
    jumpPressed = false;
}

ScriptSystem::ScriptSystem() = default;

ScriptSystem::~ScriptSystem() { shutdown(); }

bool ScriptSystem::initialize(std::string* error) {
    if (state_ != nullptr) {
        return true;
    }
    state_ = luaL_newstate();
    if (state_ == nullptr) {
        if (error != nullptr) {
            *error = "luaL_newstate failed (out of memory)";
        }
        return false;
    }
    luaL_openlibs(state_);
    registerApi();
    BURHAN_INFO(kTag, "Lua " << LUA_VERSION << " runtime ready");
    return true;
}

void ScriptSystem::registerApi() {
    lua_newtable(state_);  // burhan table
    for (const auto& entry : kApi) {
        lua_pushlightuserdata(state_, this);
        lua_pushcclosure(state_, entry.fn, 1);
        lua_setfield(state_, -2, entry.name);
    }
    lua_setglobal(state_, "burhan");
}

void ScriptSystem::shutdown() {
    if (state_ != nullptr) {
        instances_.clear();
        handleToEntity_.clear();
        entityToHandle_.clear();
        lua_close(state_);
        state_ = nullptr;
    }
}

void ScriptSystem::reportLuaError(const std::string& context) {
    std::string message = context;
    if (state_ != nullptr) {
        const char* detail = lua_tostring(state_, -1);
        if (detail != nullptr) {
            message += ": ";
            message += detail;
        }
        lua_pop(state_, 1);
    }
    errors_.push_back(message);
    BURHAN_ERROR(kTag, message);
}

uint32_t ScriptSystem::handleForEntity(EntityId id) {
    const auto it = entityToHandle_.find(id);
    if (it != entityToHandle_.end()) {
        return it->second;
    }
    const uint32_t handle = nextHandle_++;
    entityToHandle_[id] = handle;
    handleToEntity_[handle] = id;
    return handle;
}

EntityId ScriptSystem::entityForHandle(uint32_t handle) const {
    const auto it = handleToEntity_.find(handle);
    return it == handleToEntity_.end() ? kInvalidEntity : it->second;
}

void ScriptSystem::resetInstances(Scene& scene) {
    if (state_ != nullptr) {
        for (auto& entry : instances_) {
            if (entry.second.tableRef != LUA_NOREF && entry.second.tableRef != LUA_REFNIL) {
                luaL_unref(state_, LUA_REGISTRYINDEX, entry.second.tableRef);
            }
        }
    }
    instances_.clear();
    handleToEntity_.clear();
    entityToHandle_.clear();
    nextHandle_ = 1;
    input_.reset();
    elapsed_ = 0.0;
    delta_ = 0.0;
    for (EntityId id : scene.allEntities()) {
        if (Entity* entity = scene.find(id)) {
            if (entity->script.has_value()) {
                entity->script->started = false;
            }
        }
    }
}

bool ScriptSystem::loadScript(Scene& scene, EntityId entityId, const std::string& path, Instance* instance,
                              uint32_t handle) {
    (void)scene;
    if (state_ == nullptr) {
        return false;
    }
    if (fs_ == nullptr) {
        errors_.push_back("script '" + path + "': no filesystem bound");
        return false;
    }
    std::string code;
    if (!fs_->readText(path, &code)) {
        errors_.push_back("script '" + path + "': file not found");
        BURHAN_ERROR(kTag, "script not found: " << path);
        return false;
    }
    lua_settop(state_, 0);
    lua_pushinteger(state_, static_cast<lua_Integer>(handle));
    lua_setglobal(state_, "self");

    const std::string chunkName = "@" + path;
    if (luaL_loadbuffer(state_, code.c_str(), code.size(), chunkName.c_str()) != LUA_OK) {
        reportLuaError("compile " + path);
        return false;
    }
    if (lua_pcall(state_, 0, 1, 0) != LUA_OK) {
        reportLuaError("run " + path);
        return false;
    }
    if (lua_istable(state_, -1)) {
        instance->tableRef = luaL_ref(state_, LUA_REGISTRYINDEX);
    } else {
        // Accept scripts that only define global on_start/on_update hooks.
        lua_pop(state_, 1);
        lua_newtable(state_);
        bool hasHook = false;
        for (const char* hook : {"on_start", "on_update", "on_destroy"}) {
            lua_getglobal(state_, hook);
            if (lua_isfunction(state_, -1)) {
                lua_setfield(state_, -2, hook);
                hasHook = true;
            } else {
                lua_pop(state_, 1);
            }
        }
        if (!hasHook) {
            lua_pop(state_, 1);
            errors_.push_back("script '" + path + "': must return a table with on_start/on_update");
            BURHAN_ERROR(kTag, "script '" << path << "' has no entry points");
            return false;
        }
        instance->tableRef = luaL_ref(state_, LUA_REGISTRYINDEX);
    }
    instance->path = path;
    instance->started = false;
    instance->failed = false;
    // Mark entity as started in the scene so editors can reflect script state.
    if (Entity* entity = activeScene_ != nullptr ? activeScene_->find(entityId) : nullptr) {
        if (entity->script.has_value()) {
            entity->script->started = true;
        }
    }
    return true;
}

bool ScriptSystem::callFunction(Scene& scene, Instance& instance, const char* name, uint32_t handle,
                                double deltaSeconds, bool withDelta) {
    (void)scene;
    if (state_ == nullptr || instance.tableRef == LUA_NOREF) {
        return false;
    }
    lua_rawgeti(state_, LUA_REGISTRYINDEX, instance.tableRef);
    if (!lua_istable(state_, -1)) {
        lua_pop(state_, 1);
        return false;
    }
    lua_getfield(state_, -1, name);
    if (!lua_isfunction(state_, -1)) {
        lua_pop(state_, 2);
        return true;  // hook not implemented: not an error
    }
    lua_remove(state_, -2);  // drop the table, keep the function
    // Scripts receive the entity through the global `self`; hooks declare only the
    // arguments they use: on_start(), on_update(dt), on_destroy().
    lua_pushinteger(state_, static_cast<lua_Integer>(handle));
    lua_setglobal(state_, "self");
    int arguments = 0;
    if (withDelta) {
        lua_pushnumber(state_, deltaSeconds);
        ++arguments;
    }
    if (lua_pcall(state_, arguments, 0, 0) != LUA_OK) {
        reportLuaError(std::string(name) + " in " + instance.path);
        instance.failed = true;
        return false;
    }
    return true;
}

void ScriptSystem::update(Scene& scene, double deltaSeconds) {
    if (state_ == nullptr) {
        return;
    }
    activeScene_ = &scene;
    delta_ = deltaSeconds;
    elapsed_ += deltaSeconds;

    // Forget instances whose script component or entity disappeared.
    for (auto it = instances_.begin(); it != instances_.end();) {
        const Entity* entity = scene.find(it->first);
        if (entity == nullptr || !entity->script.has_value() || !entity->script->enabled) {
            if (it->second.tableRef != LUA_NOREF && it->second.tableRef != LUA_REFNIL) {
                luaL_unref(state_, LUA_REGISTRYINDEX, it->second.tableRef);
            }
            it = instances_.erase(it);
        } else {
            ++it;
        }
    }

    for (EntityId id : scene.allEntities()) {
        Entity* entity = scene.find(id);
        if (entity == nullptr || !entity->script.has_value() || !entity->script->enabled) {
            continue;
        }
        if (entity->script->scriptPath.empty()) {
            continue;
        }
        const uint32_t handle = handleForEntity(id);
        auto it = instances_.find(id);
        if (it == instances_.end()) {
            if (entity->runtimeHandle == 0xFFFFFFFFu) {
                continue;  // already failed once, do not retry every frame
            }
            Instance instance;
            if (!loadScript(scene, id, entity->script->scriptPath, &instance, handle)) {
                entity->runtimeHandle = 0xFFFFFFFFu;
                continue;
            }
            it = instances_.emplace(id, std::move(instance)).first;
        }
        Instance& instance = it->second;
        if (instance.failed) {
            continue;
        }
        if (!instance.started) {
            callFunction(scene, instance, "on_start", handle, 0.0, false);
            instance.started = true;
        }
        callFunction(scene, instance, "on_update", handle, deltaSeconds, true);
    }
}

}  // namespace burhan
