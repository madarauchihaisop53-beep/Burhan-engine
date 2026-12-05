// Reflection <-> Runtime Configuration integration boundary.
//
// Keeps core/reflect and core/config completely independent while enabling:
//   * Reflecting configuration enums and category schemas into TypeRegistry.
//   * Inspecting configuration options and constraints for Editor UI and AI tooling.
//   * Validating configuration values against reflected PropertyConstraints.
//   * Syncing reflected C++ settings structs from/to ConfigRegistry.
//   * Explicit lifetime-safe binding via ConfigReflectionBinding (RAII).
#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "core/config.hpp"
#include "core/json.hpp"
#include "core/reflect.hpp"
#include "core/result.hpp"

namespace burhan::config {

// Registers ConfigValueType, ConfigMutability, and ConfigScope enums under module "config".
Status registerConfigReflectionTypes(reflect::TypeRegistry& typeRegistry);

// RAII binding that projects ConfigRegistry categories into TypeRegistry as
// "burhan::config::<category>" reflected types with live getters/setters and full
// metadata/constraints. Automatically unregisters its live bindings on destruction
// and invalidates any copied callbacks via a weak lifetime token so no pointer can dangle.
class ConfigReflectionBinding {
public:
    ConfigReflectionBinding() = default;
    ~ConfigReflectionBinding();

    ConfigReflectionBinding(const ConfigReflectionBinding&) = delete;
    ConfigReflectionBinding& operator=(const ConfigReflectionBinding&) = delete;
    ConfigReflectionBinding(ConfigReflectionBinding&&) noexcept = default;
    ConfigReflectionBinding& operator=(ConfigReflectionBinding&&) noexcept = default;

    Status bind(ConfigRegistry& configRegistry, reflect::TypeRegistry& typeRegistry,
                std::string moduleName = "config.live");
    void unbind();
    bool isBound() const noexcept { return state_ != nullptr && state_->alive; }

private:
    struct State {
        ConfigRegistry* config = nullptr;
        bool alive = false;
    };
    std::shared_ptr<State> state_;
    reflect::TypeRegistry* types_ = nullptr;
    std::string moduleName_;
};

// Generates inspector/AI-ready JSON describing all registered config categories and options,
// combining ConfigRegistry state with optional TypeRegistry schema metadata.
Json buildConfigInspectorJson(const ConfigRegistry& configRegistry,
                              const reflect::TypeRegistry* typeRegistry = nullptr);

// Validates a ConfigValue against a reflected PropertyInfo's type and PropertyConstraints.
Status validateConfigWithProperty(const reflect::PropertyInfo& prop, const ConfigValue& value);

// Converts between ConfigValue and reflect::PropertyValue.
Expected<reflect::PropertyValue> configValueToPropertyValue(const ConfigValue& value);
Expected<ConfigValue> propertyValueToConfigValue(ConfigValueType targetType,
                                                 const reflect::PropertyValue& value);

// Synchronizes matching properties of a reflected struct from ConfigRegistry keys "<prefix>.<propName>".
Status syncReflectedStructFromConfig(const ConfigRegistry& configRegistry,
                                     const reflect::TypeRegistry& typeRegistry,
                                     reflect::ReflectedRef target,
                                     std::string_view keyPrefix);

}  // namespace burhan::config

BURHAN_REFLECT_TYPE(burhan::config::ConfigValueType, "burhan::config::ConfigValueType");
BURHAN_REFLECT_TYPE(burhan::config::ConfigMutability, "burhan::config::ConfigMutability");
BURHAN_REFLECT_TYPE(burhan::config::ConfigScope, "burhan::config::ConfigScope");
