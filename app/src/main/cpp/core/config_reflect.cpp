#include "core/config_reflect.hpp"

#include <mutex>

namespace burhan::config {
namespace {

reflect::TypeId configTypeToReflectTypeId(ConfigValueType type) {
    switch (type) {
        case ConfigValueType::Bool: return reflect::typeIdOf<bool>();
        case ConfigValueType::Int: return reflect::typeIdOf<int64_t>();
        case ConfigValueType::Float: return reflect::typeIdOf<double>();
        case ConfigValueType::String:
        case ConfigValueType::Enum: return reflect::typeIdOf<std::string>();
        case ConfigValueType::Vec3: return reflect::typeIdOf<glm::vec3>();
    }
    return reflect::kInvalidTypeId;
}

reflect::PropertyFlags toReflectFlags(const ConfigEntryDesc& desc) {
    reflect::PropertyFlags flags = reflect::PropertyFlags::None;
    if (hasFlag(desc.flags, ConfigFlags::Persistent)) {
        flags = flags | reflect::PropertyFlags::Serializable;
    }
    if (hasFlag(desc.flags, ConfigFlags::Hidden)) {
        flags = flags | reflect::PropertyFlags::Hidden;
    }
    if (hasFlag(desc.flags, ConfigFlags::Deprecated)) {
        flags = flags | reflect::PropertyFlags::Deprecated;
    }
    if (hasFlag(desc.flags, ConfigFlags::EditorVisible)) {
        flags = flags | reflect::PropertyFlags::EditorVisible;
    }
    if (hasFlag(desc.flags, ConfigFlags::AiInspectable)) {
        flags = flags | reflect::PropertyFlags::AiInspectable;
    }
    if (desc.mutability == ConfigMutability::ReadOnly) {
        flags = flags | reflect::PropertyFlags::ReadOnly;
    }
    if (desc.mutability == ConfigMutability::StartupOnly) {
        flags = flags | reflect::PropertyFlags::StartupOnly;
    }
    return flags;
}

}  // namespace

Status registerConfigReflectionTypes(reflect::TypeRegistry& typeRegistry) {
    Status s = reflect::registerCoreReflectionTypes(typeRegistry);
    if (!s) return s;

    if (!typeRegistry.hasType(reflect::typeIdOf<ConfigValueType>())) {
        auto r = reflect::TypeBuilder<ConfigValueType>()
                     .displayName("ConfigValueType")
                     .category("Config")
                     .module("config")
                     .description("Supported runtime configuration value types.")
                     .enumValue("Bool", ConfigValueType::Bool)
                     .enumValue("Int", ConfigValueType::Int)
                     .enumValue("Float", ConfigValueType::Float)
                     .enumValue("String", ConfigValueType::String)
                     .enumValue("Vec3", ConfigValueType::Vec3)
                     .enumValue("Enum", ConfigValueType::Enum)
                     .registerInto(typeRegistry);
        if (!r) return r.status();
    }

    if (!typeRegistry.hasType(reflect::typeIdOf<ConfigMutability>())) {
        auto r = reflect::TypeBuilder<ConfigMutability>()
                     .displayName("ConfigMutability")
                     .category("Config")
                     .module("config")
                     .description("When a configuration option may be changed.")
                     .enumValue("StartupOnly", ConfigMutability::StartupOnly)
                     .enumValue("Runtime", ConfigMutability::Runtime)
                     .enumValue("ReadOnly", ConfigMutability::ReadOnly)
                     .registerInto(typeRegistry);
        if (!r) return r.status();
    }

    if (!typeRegistry.hasType(reflect::typeIdOf<ConfigScope>())) {
        auto r = reflect::TypeBuilder<ConfigScope>()
                     .displayName("ConfigScope")
                     .category("Config")
                     .module("config")
                     .description("Ownership and persistence scope for configuration values.")
                     .enumValue("EngineCore", ConfigScope::EngineCore)
                     .enumValue("Project", ConfigScope::Project)
                     .enumValue("User", ConfigScope::User)
                     .enumValue("Platform", ConfigScope::Platform)
                     .enumValue("Developer", ConfigScope::Developer)
                     .registerInto(typeRegistry);
        if (!r) return r.status();
    }

    return Status::success();
}

ConfigReflectionBinding::~ConfigReflectionBinding() { unbind(); }

void ConfigReflectionBinding::unbind() {
    if (state_) {
        state_->alive = false;
        state_->config = nullptr;
        state_.reset();
    }
    if (types_ != nullptr && !moduleName_.empty()) {
        types_->unregisterModule(moduleName_);
    }
    types_ = nullptr;
    moduleName_.clear();
}

Status ConfigReflectionBinding::bind(ConfigRegistry& configRegistry,
                                     reflect::TypeRegistry& typeRegistry,
                                     std::string moduleName) {
    unbind();
    if (moduleName.empty()) {
        return Status::failure("config reflection module name must not be empty");
    }

    Status s = registerConfigReflectionTypes(typeRegistry);
    if (!s) return s;

    state_ = std::make_shared<State>();
    state_->config = &configRegistry;
    state_->alive = true;
    types_ = &typeRegistry;
    moduleName_ = std::move(moduleName);

    std::weak_ptr<State> weakState = state_;
    const auto categories = configRegistry.categories();

    const Status modStatus = typeRegistry.registerModule(
        moduleName_, [&](reflect::TypeRegistry& reg) -> Status {
            for (const std::string& category : categories) {
                const std::string typeName = "burhan::config::" + category;
                if (reg.hasType(typeName)) {
                    continue;
                }
                reflect::TypeInfo info;
                info.name = typeName;
                info.id = reflect::hashTypeName(typeName);
                info.displayName = "Config: " + category;
                info.category = "Config";
                info.moduleName = moduleName_;
                info.description = "Runtime configuration category '" + category + "'";
                info.kind = reflect::TypeKind::Config;
                info.constructible = false;

                for (const auto& snap : configRegistry.entriesInCategory(category)) {
                    reflect::PropertyInfo prop;
                    prop.name = snap.desc.key;
                    prop.displayName = snap.desc.displayName;
                    prop.category = snap.desc.category;
                    prop.description = snap.desc.description;
                    prop.typeId = configTypeToReflectTypeId(snap.desc.type);
                    prop.flags = toReflectFlags(snap.desc);
                    prop.constraints.hasMin = snap.desc.validator.hasMin;
                    prop.constraints.minValue = snap.desc.validator.minValue;
                    prop.constraints.hasMax = snap.desc.validator.hasMax;
                    prop.constraints.maxValue = snap.desc.validator.maxValue;
                    prop.constraints.nonEmpty = snap.desc.validator.nonEmpty;
                    prop.constraints.maxLength = snap.desc.validator.maxLength;
                    prop.constraints.requireFinite = snap.desc.validator.requireFinite;

                    prop.attributes.push_back({"configKey", snap.desc.key});
                    prop.attributes.push_back(
                        {"mutability", configMutabilityName(snap.desc.mutability)});
                    prop.attributes.push_back({"scope", configScopeName(snap.desc.scope)});
                    prop.attributes.push_back(
                        {"valueType", configValueTypeName(snap.desc.type)});
                    if (!snap.desc.validator.allowedStrings.empty()) {
                        std::string joined;
                        for (size_t i = 0; i < snap.desc.validator.allowedStrings.size(); ++i) {
                            if (i > 0) joined += ",";
                            joined += snap.desc.validator.allowedStrings[i];
                        }
                        prop.attributes.push_back({"allowedValues", std::move(joined)});
                    }

                    const std::string keyCopy = snap.desc.key;
                    const ConfigValueType valueTypeCopy = snap.desc.type;
                    const ConfigScope scopeCopy = snap.desc.scope;

                    prop.getter = [weakState, keyCopy](reflect::ConstReflectedRef)
                        -> Expected<reflect::PropertyValue> {
                        const auto locked = weakState.lock();
                        if (!locked || !locked->alive || locked->config == nullptr) {
                            return Expected<reflect::PropertyValue>::failure(
                                "ConfigRegistry binding is no longer active");
                        }
                        auto val = locked->config->getValue(keyCopy);
                        if (!val) return val.status();
                        return configValueToPropertyValue(*val);
                    };

                    prop.setter = [weakState, keyCopy, valueTypeCopy, scopeCopy](
                                      reflect::ReflectedRef,
                                      const reflect::PropertyValue& pv) -> Status {
                        const auto locked = weakState.lock();
                        if (!locked || !locked->alive || locked->config == nullptr) {
                            return Status::failure("ConfigRegistry binding is no longer active");
                        }
                        auto cfgVal = propertyValueToConfigValue(valueTypeCopy, pv);
                        if (!cfgVal) return cfgVal.status();
                        return locked->config->setValue(keyCopy, *cfgVal, scopeCopy);
                    };

                    prop.toJson = [weakState, keyCopy](reflect::ConstReflectedRef) -> Expected<Json> {
                        const auto locked = weakState.lock();
                        if (!locked || !locked->alive || locked->config == nullptr) {
                            return Expected<Json>::failure("ConfigRegistry binding is no longer active");
                        }
                        auto val = locked->config->getValue(keyCopy);
                        if (!val) return val.status();
                        return val->toJson();
                    };

                    prop.fromJson = [weakState, keyCopy, valueTypeCopy, scopeCopy](
                                        reflect::ReflectedRef, const Json& j) -> Status {
                        const auto locked = weakState.lock();
                        if (!locked || !locked->alive || locked->config == nullptr) {
                            return Status::failure("ConfigRegistry binding is no longer active");
                        }
                        auto cfgVal = ConfigValue::fromJson(valueTypeCopy, j);
                        if (!cfgVal) return cfgVal.status();
                        return locked->config->setValue(keyCopy, *cfgVal, scopeCopy);
                    };

                    info.properties.push_back(std::move(prop));
                }

                auto regRes = reg.registerType(std::move(info));
                if (!regRes) return regRes.status();
            }
            return Status::success();
        });

    if (!modStatus) {
        unbind();
        return modStatus;
    }
    return Status::success();
}

Json buildConfigInspectorJson(const ConfigRegistry& configRegistry,
                              const reflect::TypeRegistry* typeRegistry) {
    const bool startupLocked = configRegistry.isStartupLocked();
    Json categoriesJson = Json::object();
    for (const std::string& category : configRegistry.categories()) {
        Json entriesJson = Json::array();
        for (const auto& snap : configRegistry.entriesInCategory(category)) {
            const bool readOnlyNow =
                snap.desc.mutability == ConfigMutability::ReadOnly ||
                (startupLocked && snap.desc.mutability == ConfigMutability::StartupOnly);

            Json item{
                {"key", snap.desc.key},
                {"displayName", snap.desc.displayName},
                {"description", snap.desc.description},
                {"type", configValueTypeName(snap.desc.type)},
                {"mutability", configMutabilityName(snap.desc.mutability)},
                {"scope", configScopeName(snap.desc.scope)},
                {"readOnly", readOnlyNow},
                {"editorVisible", hasFlag(snap.desc.flags, ConfigFlags::EditorVisible)},
                {"aiInspectable", hasFlag(snap.desc.flags, ConfigFlags::AiInspectable)},
                {"persistent", hasFlag(snap.desc.flags, ConfigFlags::Persistent)},
                {"value", snap.currentValue.toJson()},
                {"defaultValue", snap.desc.defaultValue.toJson()},
                {"isDefault", snap.isDefault},
                {"revision", snap.revision},
            };
            if (snap.desc.validator.hasMin) item["minimum"] = snap.desc.validator.minValue;
            if (snap.desc.validator.hasMax) item["maximum"] = snap.desc.validator.maxValue;
            if (snap.desc.validator.requirePowerOfTwo) item["powerOfTwo"] = true;
            if (!snap.desc.validator.allowedStrings.empty()) {
                item["allowedStrings"] = snap.desc.validator.allowedStrings;
            }
            if (!snap.desc.validator.allowedInts.empty()) {
                item["allowedInts"] = snap.desc.validator.allowedInts;
            }
            entriesJson.push_back(std::move(item));
        }

        Json catObj{{"entries", std::move(entriesJson)}};
        if (typeRegistry != nullptr) {
            const std::string typeName = "burhan::config::" + category;
            if (const auto t = typeRegistry->findType(typeName)) {
                catObj["reflectedTypeId"] = t->id;
                catObj["reflectedTypeName"] = t->name;
            }
        }
        categoriesJson[category] = std::move(catObj);
    }

    return Json{
        {"startupLocked", startupLocked},
        {"entryCount", configRegistry.entryCount()},
        {"categories", std::move(categoriesJson)},
    };
}

Expected<reflect::PropertyValue> configValueToPropertyValue(const ConfigValue& value) {
    switch (value.type()) {
        case ConfigValueType::Bool: return reflect::PropertyValue(*value.asBool());
        case ConfigValueType::Int: return reflect::PropertyValue(*value.asInt());
        case ConfigValueType::Float: return reflect::PropertyValue(*value.asFloat());
        case ConfigValueType::String:
        case ConfigValueType::Enum: return reflect::PropertyValue(*value.asString());
        case ConfigValueType::Vec3: return reflect::PropertyValue(*value.asVec3());
    }
    return Expected<reflect::PropertyValue>::failure("unsupported ConfigValueType");
}

Expected<ConfigValue> propertyValueToConfigValue(ConfigValueType targetType,
                                                 const reflect::PropertyValue& value) {
    switch (targetType) {
        case ConfigValueType::Bool: {
            auto v = value.asBool();
            if (!v) return v.status();
            return ConfigValue::makeBool(*v);
        }
        case ConfigValueType::Int: {
            auto v = value.asInt();
            if (!v) return v.status();
            return ConfigValue::makeInt(*v);
        }
        case ConfigValueType::Float: {
            auto v = value.asDouble();
            if (!v) return v.status();
            return ConfigValue::makeFloat(*v);
        }
        case ConfigValueType::String: {
            auto v = value.asString();
            if (!v) return v.status();
            return ConfigValue::makeString(*v);
        }
        case ConfigValueType::Enum: {
            auto v = value.asString();
            if (!v) return v.status();
            return ConfigValue::makeEnum(*v);
        }
        case ConfigValueType::Vec3: {
            auto v = value.asVec3();
            if (!v) return v.status();
            return ConfigValue::makeVec3(*v);
        }
    }
    return Expected<ConfigValue>::failure("unsupported ConfigValueType");
}

Status validateConfigWithProperty(const reflect::PropertyInfo& prop, const ConfigValue& value) {
    auto pv = configValueToPropertyValue(value);
    if (!pv) {
        return pv.status();
    }
    const reflect::TypeId expectedType = prop.typeId;
    const bool typeCompatible =
        (value.type() == ConfigValueType::Bool && expectedType == reflect::typeIdOf<bool>()) ||
        (value.type() == ConfigValueType::Int &&
         (expectedType == reflect::typeIdOf<int32_t>() ||
          expectedType == reflect::typeIdOf<int64_t>())) ||
        (value.type() == ConfigValueType::Float &&
         (expectedType == reflect::typeIdOf<float>() ||
          expectedType == reflect::typeIdOf<double>())) ||
        ((value.type() == ConfigValueType::String || value.type() == ConfigValueType::Enum) &&
         expectedType == reflect::typeIdOf<std::string>()) ||
        (value.type() == ConfigValueType::Vec3 && expectedType == reflect::typeIdOf<glm::vec3>());

    if (!typeCompatible) {
        return Status::failure("config value type is incompatible with reflected property '" +
                               prop.name + "'");
    }
    return prop.constraints.validateValue(*pv);
}

Status syncReflectedStructFromConfig(const ConfigRegistry& configRegistry,
                                     const reflect::TypeRegistry& typeRegistry,
                                     reflect::ReflectedRef target,
                                     std::string_view keyPrefix) {
    if (!target.valid()) {
        return Status::failure("invalid target object reference");
    }
    const auto props = typeRegistry.allProperties(target.typeId, true);
    if (props.empty() && !typeRegistry.hasType(target.typeId)) {
        return Status::failure("target type is not registered");
    }
    for (const auto& prop : props) {
        if (reflect::hasFlag(prop.flags, reflect::PropertyFlags::ReadOnly)) {
            continue;
        }
        std::string key(keyPrefix);
        if (!key.empty() && key.back() != '.') {
            key.push_back('.');
        }
        key += prop.name;
        auto cfg = configRegistry.getValue(key);
        if (!cfg) {
            continue;  // Optional: only sync matching keys present in ConfigRegistry.
        }
        const Status valid = validateConfigWithProperty(prop, *cfg);
        if (!valid) {
            return Status::failure("sync failed for '" + key + "': " + valid.error);
        }
        auto pv = configValueToPropertyValue(*cfg);
        if (!pv) {
            return pv.status();
        }
        const Status setStatus = typeRegistry.setProperty(target, prop.name, *pv);
        if (!setStatus) {
            return setStatus;
        }
    }
    return Status::success();
}

}  // namespace burhan::config
