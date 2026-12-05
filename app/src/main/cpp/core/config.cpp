#include "core/config.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <mutex>
#include <set>

#include "core/log.hpp"
#include "platform/file_system.hpp"

namespace burhan::config {
namespace {

constexpr const char* kTag = "Config";
constexpr const char* kConfigFormat = "burhan.config";

bool isValidKey(std::string_view key) {
    if (key.empty() || key.front() == '.' || key.back() == '.') {
        return false;
    }
    bool prevDot = false;
    for (const unsigned char ch : key) {
        if (ch == '.') {
            if (prevDot) return false;
            prevDot = true;
            continue;
        }
        prevDot = false;
        if (!(std::isalnum(ch) || ch == '_' || ch == '-')) {
            return false;
        }
    }
    return true;
}

std::string inferCategory(std::string_view key) {
    const size_t dot = key.find('.');
    if (dot == std::string_view::npos) {
        return "general";
    }
    return std::string(key.substr(0, dot));
}

bool isPowerOfTwoInt(int64_t value) {
    return value > 0 && (value & (value - 1)) == 0;
}

bool vec3Finite(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

}  // namespace

const char* configValueTypeName(ConfigValueType type) noexcept {
    switch (type) {
        case ConfigValueType::Bool: return "bool";
        case ConfigValueType::Int: return "int";
        case ConfigValueType::Float: return "float";
        case ConfigValueType::String: return "string";
        case ConfigValueType::Vec3: return "vec3";
        case ConfigValueType::Enum: return "enum";
    }
    return "unknown";
}

const char* configMutabilityName(ConfigMutability mutability) noexcept {
    switch (mutability) {
        case ConfigMutability::StartupOnly: return "startupOnly";
        case ConfigMutability::Runtime: return "runtime";
        case ConfigMutability::ReadOnly: return "readOnly";
    }
    return "unknown";
}

const char* configScopeName(ConfigScope scope) noexcept {
    switch (scope) {
        case ConfigScope::EngineCore: return "engineCore";
        case ConfigScope::Project: return "project";
        case ConfigScope::User: return "user";
        case ConfigScope::Platform: return "platform";
        case ConfigScope::Developer: return "developer";
    }
    return "project";
}

bool parseConfigScope(std::string_view name, ConfigScope* out) noexcept {
    if (out == nullptr) return false;
    if (name == "engineCore") {
        *out = ConfigScope::EngineCore;
        return true;
    }
    if (name == "project") {
        *out = ConfigScope::Project;
        return true;
    }
    if (name == "user") {
        *out = ConfigScope::User;
        return true;
    }
    if (name == "platform") {
        *out = ConfigScope::Platform;
        return true;
    }
    if (name == "developer") {
        *out = ConfigScope::Developer;
        return true;
    }
    return false;
}

// -----------------------------------------------------------------------------
// ConfigValue
// -----------------------------------------------------------------------------

Expected<bool> ConfigValue::asBool() const {
    if (type_ != ConfigValueType::Bool) {
        return Expected<bool>::failure("expected bool config value");
    }
    return std::get<bool>(storage_);
}

Expected<int64_t> ConfigValue::asInt() const {
    if (type_ != ConfigValueType::Int) {
        return Expected<int64_t>::failure("expected int config value");
    }
    return std::get<int64_t>(storage_);
}

Expected<double> ConfigValue::asFloat() const {
    if (type_ != ConfigValueType::Float) {
        return Expected<double>::failure("expected float config value");
    }
    return std::get<double>(storage_);
}

Expected<std::string> ConfigValue::asString() const {
    if (type_ != ConfigValueType::String && type_ != ConfigValueType::Enum) {
        return Expected<std::string>::failure("expected string/enum config value");
    }
    return std::get<std::string>(storage_);
}

Expected<glm::vec3> ConfigValue::asVec3() const {
    if (type_ != ConfigValueType::Vec3) {
        return Expected<glm::vec3>::failure("expected vec3 config value");
    }
    return std::get<glm::vec3>(storage_);
}

Json ConfigValue::toJson() const {
    switch (type_) {
        case ConfigValueType::Bool: return Json(std::get<bool>(storage_));
        case ConfigValueType::Int: return Json(std::get<int64_t>(storage_));
        case ConfigValueType::Float: return Json(std::get<double>(storage_));
        case ConfigValueType::String:
        case ConfigValueType::Enum: return Json(std::get<std::string>(storage_));
        case ConfigValueType::Vec3: {
            const glm::vec3& v = std::get<glm::vec3>(storage_);
            return Json::array({v.x, v.y, v.z});
        }
    }
    return Json();
}

Expected<ConfigValue> ConfigValue::fromJson(ConfigValueType expectedType, const Json& json) {
    switch (expectedType) {
        case ConfigValueType::Bool:
            if (!json.is_boolean()) {
                return Expected<ConfigValue>::failure("expected JSON boolean");
            }
            return ConfigValue::makeBool(json.get<bool>());
        case ConfigValueType::Int:
            if (!json.is_number_integer()) {
                return Expected<ConfigValue>::failure("expected JSON integer");
            }
            return ConfigValue::makeInt(json.get<int64_t>());
        case ConfigValueType::Float:
            if (!json.is_number()) {
                return Expected<ConfigValue>::failure("expected JSON number");
            }
            return ConfigValue::makeFloat(json.get<double>());
        case ConfigValueType::String:
            if (!json.is_string()) {
                return Expected<ConfigValue>::failure("expected JSON string");
            }
            return ConfigValue::makeString(json.get<std::string>());
        case ConfigValueType::Enum:
            if (!json.is_string()) {
                return Expected<ConfigValue>::failure("expected JSON string for enum config");
            }
            return ConfigValue::makeEnum(json.get<std::string>());
        case ConfigValueType::Vec3:
            if (!json.is_array() || json.size() != 3 || !json[0].is_number() ||
                !json[1].is_number() || !json[2].is_number()) {
                return Expected<ConfigValue>::failure("expected 3-element number array for vec3");
            }
            return ConfigValue::makeVec3(
                glm::vec3(json[0].get<float>(), json[1].get<float>(), json[2].get<float>()));
    }
    return Expected<ConfigValue>::failure("unknown ConfigValueType");
}

bool ConfigValue::operator==(const ConfigValue& other) const noexcept {
    return type_ == other.type_ && storage_ == other.storage_;
}

// -----------------------------------------------------------------------------
// ConfigValidator
// -----------------------------------------------------------------------------

Status ConfigValidator::validateDefinition(ConfigValueType type) const {
    if (hasMin && !std::isfinite(minValue)) {
        return Status::failure("validator minValue must be finite");
    }
    if (hasMax && !std::isfinite(maxValue)) {
        return Status::failure("validator maxValue must be finite");
    }
    if (hasMin && hasMax && minValue > maxValue) {
        return Status::failure("validator minValue exceeds maxValue");
    }
    if (type == ConfigValueType::Enum && allowedStrings.empty()) {
        return Status::failure("enum config option must specify non-empty allowedStrings");
    }
    return Status::success();
}

Status ConfigValidator::validate(const ConfigValue& value) const {
    switch (value.type()) {
        case ConfigValueType::Bool:
            break;
        case ConfigValueType::Int: {
            const int64_t v = *value.asInt();
            if (hasMin && static_cast<double>(v) < minValue) {
                return Status::failure("integer value " + std::to_string(v) + " below minimum " +
                                       std::to_string(minValue));
            }
            if (hasMax && static_cast<double>(v) > maxValue) {
                return Status::failure("integer value " + std::to_string(v) + " exceeds maximum " +
                                       std::to_string(maxValue));
            }
            if (requirePowerOfTwo && !isPowerOfTwoInt(v)) {
                return Status::failure("integer value " + std::to_string(v) + " must be a power of two");
            }
            if (!allowedInts.empty()) {
                if (std::find(allowedInts.begin(), allowedInts.end(), v) == allowedInts.end()) {
                    return Status::failure("integer value " + std::to_string(v) + " is not in allowed set");
                }
            }
            break;
        }
        case ConfigValueType::Float: {
            const double d = *value.asFloat();
            if (requireFinite && !std::isfinite(d)) {
                return Status::failure("floating-point value must be finite");
            }
            if (hasMin && d < minValue) {
                return Status::failure("float value " + std::to_string(d) + " below minimum " +
                                       std::to_string(minValue));
            }
            if (hasMax && d > maxValue) {
                return Status::failure("float value " + std::to_string(d) + " exceeds maximum " +
                                       std::to_string(maxValue));
            }
            break;
        }
        case ConfigValueType::String:
        case ConfigValueType::Enum: {
            const std::string s = *value.asString();
            if (nonEmpty && s.empty()) {
                return Status::failure("string value must not be empty");
            }
            if (maxLength > 0 && s.size() > maxLength) {
                return Status::failure("string length exceeds maxLength (" + std::to_string(maxLength) + ")");
            }
            if (!allowedStrings.empty()) {
                if (std::find(allowedStrings.begin(), allowedStrings.end(), s) == allowedStrings.end()) {
                    return Status::failure("value '" + s + "' is not one of the allowed choices");
                }
            }
            break;
        }
        case ConfigValueType::Vec3: {
            const glm::vec3 v = *value.asVec3();
            if (requireFinite && !vec3Finite(v)) {
                return Status::failure("vec3 components must be finite");
            }
            if (hasMin && (v.x < minValue || v.y < minValue || v.z < minValue)) {
                return Status::failure("vec3 component below minimum");
            }
            if (hasMax && (v.x > maxValue || v.y > maxValue || v.z > maxValue)) {
                return Status::failure("vec3 component exceeds maximum");
            }
            break;
        }
    }
    if (custom) {
        return custom(value);
    }
    return Status::success();
}

// -----------------------------------------------------------------------------
// ConfigRegistry
// -----------------------------------------------------------------------------

ConfigRegistry::ConfigRegistry() { installBuiltInMigrations(); }

void ConfigRegistry::installBuiltInMigrations() {
    // v1 -> v2 migration: wrap flat legacy objects into {"values": {...}} and translate
    // legacy v1 namespace prefixes ("render.*" -> "renderer.*").
    migrations_.push_back(ConfigMigration{
        1, 2, [](Json& root) -> Status {
            if (!root.is_object()) {
                return Status::failure("config v1 root is not a JSON object");
            }
            if (!root.contains("values") || !root["values"].is_object()) {
                Json values = Json::object();
                for (auto it = root.begin(); it != root.end(); ++it) {
                    if (it.key() == "format" || it.key() == "version" || it.key() == "scope") {
                        continue;
                    }
                    values[it.key()] = it.value();
                }
                root["values"] = std::move(values);
            }
            Json& vals = root["values"];
            std::vector<std::pair<std::string, Json>> renames;
            for (auto it = vals.begin(); it != vals.end(); ++it) {
                if (it.key().rfind("render.", 0) == 0) {
                    renames.emplace_back(it.key(), it.value());
                }
            }
            for (const auto& [oldKey, value] : renames) {
                const std::string newKey = "renderer." + oldKey.substr(7);
                if (!vals.contains(newKey)) {
                    vals[newKey] = value;
                }
                vals.erase(oldKey);
            }
            root["version"] = 2;
            return Status::success();
        }});
}

void ConfigRegistry::lockStartup() {
    std::unique_lock lock(mutex_);
    startupLocked_ = true;
}

void ConfigRegistry::unlockStartup() {
    std::unique_lock lock(mutex_);
    startupLocked_ = false;
}

bool ConfigRegistry::isStartupLocked() const {
    std::shared_lock lock(mutex_);
    return startupLocked_;
}

void ConfigRegistry::setErrorReporter(ErrorReporter* reporter) {
    std::unique_lock lock(mutex_);
    reporter_ = reporter;
}

bool ConfigRegistry::hasDirtyUserScope() const {
    std::shared_lock lock(mutex_);
    return dirtyUserScope_;
}

void ConfigRegistry::clearDirtyUserScope() {
    std::unique_lock lock(mutex_);
    dirtyUserScope_ = false;
}

void ConfigRegistry::reportFailure(ErrorCode code, Severity severity, std::string message) const {
    ErrorReporter* reporter = nullptr;
    {
        std::shared_lock lock(mutex_);
        reporter = reporter_;
    }
    if (reporter != nullptr) {
        reporter->report(
            Error::make(code, ErrorCategory::Configuration, severity, std::move(message), kTag));
    }
}

Status ConfigRegistry::registerOption(ConfigEntryDesc desc) {
    if (!isValidKey(desc.key)) {
        return Status::failure("invalid config key '" + desc.key + "'");
    }
    if (desc.category.empty()) {
        desc.category = inferCategory(desc.key);
    }
    if (desc.displayName.empty()) {
        desc.displayName = desc.key;
    }
    if (desc.defaultValue.type() != desc.type) {
        return Status::failure("config '" + desc.key + "' defaultValue type does not match declared type");
    }
    const Status defCheck = desc.validator.validateDefinition(desc.type);
    if (!defCheck) {
        return Status::failure("config '" + desc.key + "' validator invalid: " + defCheck.error);
    }
    const Status defaultCheck = desc.validator.validate(desc.defaultValue);
    if (!defaultCheck) {
        return Status::failure("config '" + desc.key + "' defaultValue fails its own validation: " +
                               defaultCheck.error);
    }
    for (const auto& alias : desc.deprecatedAliases) {
        if (!isValidKey(alias) || alias == desc.key) {
            return Status::failure("config '" + desc.key + "' has invalid alias '" + alias + "'");
        }
    }

    std::unique_lock lock(mutex_);
    if (entries_.find(desc.key) != entries_.end() || aliases_.find(desc.key) != aliases_.end()) {
        return Status::failure("duplicate config key '" + desc.key + "'");
    }
    for (const auto& alias : desc.deprecatedAliases) {
        if (entries_.find(alias) != entries_.end() || aliases_.find(alias) != aliases_.end()) {
            return Status::failure("config alias '" + alias + "' conflicts with existing key");
        }
    }
    for (const auto& alias : desc.deprecatedAliases) {
        aliases_.emplace(alias, desc.key);
    }

    EntryRecord record;
    record.currentValue = desc.defaultValue;
    record.lastModifiedScope = ConfigScope::EngineCore;
    record.revision = 0;
    record.registrationOrder = nextOrder_++;
    record.desc = std::move(desc);
    const std::string keyCopy = record.desc.key;
    entries_.emplace(keyCopy, std::move(record));
    return Status::success();
}

const ConfigRegistry::EntryRecord* ConfigRegistry::findLocked(std::string_view key) const {
    const std::string keyStr(key);
    if (const auto it = entries_.find(keyStr); it != entries_.end()) {
        return &it->second;
    }
    if (const auto aliasIt = aliases_.find(keyStr); aliasIt != aliases_.end()) {
        const auto targetIt = entries_.find(aliasIt->second);
        if (targetIt != entries_.end()) {
            return &targetIt->second;
        }
    }
    return nullptr;
}

ConfigRegistry::EntryRecord* ConfigRegistry::findLocked(std::string_view key) {
    const std::string keyStr(key);
    if (const auto it = entries_.find(keyStr); it != entries_.end()) {
        return &it->second;
    }
    if (const auto aliasIt = aliases_.find(keyStr); aliasIt != aliases_.end()) {
        const auto targetIt = entries_.find(aliasIt->second);
        if (targetIt != entries_.end()) {
            return &targetIt->second;
        }
    }
    return nullptr;
}

bool ConfigRegistry::has(std::string_view key) const {
    std::shared_lock lock(mutex_);
    return findLocked(key) != nullptr;
}

size_t ConfigRegistry::entryCount() const {
    std::shared_lock lock(mutex_);
    return entries_.size();
}

Expected<ConfigValue> ConfigRegistry::getValue(std::string_view key) const {
    std::shared_lock lock(mutex_);
    const EntryRecord* record = findLocked(key);
    if (record == nullptr) {
        return Expected<ConfigValue>::failure("unknown config key '" + std::string(key) + "'");
    }
    return record->currentValue;
}

Expected<bool> ConfigRegistry::getBool(std::string_view key) const {
    auto v = getValue(key);
    if (!v) return v.status();
    return v->asBool();
}

Expected<int64_t> ConfigRegistry::getInt(std::string_view key) const {
    auto v = getValue(key);
    if (!v) return v.status();
    return v->asInt();
}

Expected<double> ConfigRegistry::getFloat(std::string_view key) const {
    auto v = getValue(key);
    if (!v) return v.status();
    return v->asFloat();
}

Expected<std::string> ConfigRegistry::getString(std::string_view key) const {
    auto v = getValue(key);
    if (!v) return v.status();
    return v->asString();
}

Expected<glm::vec3> ConfigRegistry::getVec3(std::string_view key) const {
    auto v = getValue(key);
    if (!v) return v.status();
    return v->asVec3();
}

std::vector<ConfigRegistry::ListenerCallback> ConfigRegistry::collectListenersLocked(
    const std::string& key) const {
    std::vector<ListenerCallback> out;
    for (const auto& l : listeners_) {
        if (l.keyFilter.empty() || l.keyFilter == key) {
            out.push_back(l.callback);
        }
    }
    return out;
}

void ConfigRegistry::dispatchNotifications(std::vector<PendingNotification> notifications) const {
    for (const auto& pending : notifications) {
        for (const auto& cb : pending.callbacks) {
            if (cb) {
                cb(pending.event);
            }
        }
    }
}

Status ConfigRegistry::setValue(std::string_view key, const ConfigValue& value,
                                ConfigScope sourceScope) {
    std::vector<PendingNotification> pending;
    std::string failMessage;
    ErrorCode failCode = ErrorCode::Ok;
    {
        std::unique_lock lock(mutex_);
        EntryRecord* record = findLocked(key);
        if (record == nullptr) {
            failCode = ErrorCode::NotFound;
            failMessage = "unknown config key '" + std::string(key) + "'";
        } else if (record->desc.mutability == ConfigMutability::ReadOnly) {
            failCode = ErrorCode::InvalidState;
            failMessage = "config key '" + record->desc.key + "' is read-only";
        } else if (startupLocked_ && record->desc.mutability == ConfigMutability::StartupOnly) {
            failCode = ErrorCode::InvalidState;
            failMessage = "cannot modify startup-only config '" + record->desc.key +
                          "' while engine is running";
        } else if (value.type() != record->desc.type) {
            failCode = ErrorCode::InvalidArgument;
            failMessage = "type mismatch for config '" + record->desc.key + "': expected " +
                          configValueTypeName(record->desc.type) + ", got " +
                          configValueTypeName(value.type());
        } else {
            const Status validation = record->desc.validator.validate(value);
            if (!validation) {
                failCode = ErrorCode::ValidationError;
                failMessage = "invalid value for '" + record->desc.key + "': " + validation.error;
            } else if (record->currentValue == value) {
                record->lastModifiedScope = sourceScope;
                return Status::success();
            } else {
                ConfigChangeEvent event;
                event.key = record->desc.key;
                event.category = record->desc.category;
                event.oldValue = record->currentValue;
                event.newValue = value;
                event.sourceScope = sourceScope;

                record->currentValue = value;
                record->lastModifiedScope = sourceScope;
                ++record->revision;
                if (record->desc.scope == ConfigScope::User || sourceScope == ConfigScope::User) {
                    dirtyUserScope_ = true;
                }

                auto callbacks = collectListenersLocked(record->desc.key);
                if (!callbacks.empty()) {
                    pending.push_back(PendingNotification{std::move(event), std::move(callbacks)});
                }
            }
        }
    }
    if (failCode != ErrorCode::Ok) {
        reportFailure(failCode, Severity::Warning, failMessage);
        return Status::failure(std::move(failMessage));
    }
    dispatchNotifications(std::move(pending));
    return Status::success();
}

Status ConfigRegistry::setBool(std::string_view key, bool value, ConfigScope sourceScope) {
    return setValue(key, ConfigValue::makeBool(value), sourceScope);
}

Status ConfigRegistry::setInt(std::string_view key, int64_t value, ConfigScope sourceScope) {
    return setValue(key, ConfigValue::makeInt(value), sourceScope);
}

Status ConfigRegistry::setFloat(std::string_view key, double value, ConfigScope sourceScope) {
    return setValue(key, ConfigValue::makeFloat(value), sourceScope);
}

Status ConfigRegistry::setString(std::string_view key, std::string value, ConfigScope sourceScope) {
    return setValue(key, ConfigValue::makeString(std::move(value)), sourceScope);
}

Status ConfigRegistry::setEnum(std::string_view key, std::string value, ConfigScope sourceScope) {
    return setValue(key, ConfigValue::makeEnum(std::move(value)), sourceScope);
}

Status ConfigRegistry::setVec3(std::string_view key, const glm::vec3& value,
                               ConfigScope sourceScope) {
    return setValue(key, ConfigValue::makeVec3(value), sourceScope);
}

Status ConfigRegistry::resetToDefault(std::string_view key) {
    std::vector<PendingNotification> pending;
    {
        std::unique_lock lock(mutex_);
        EntryRecord* record = findLocked(key);
        if (record == nullptr) {
            return Status::failure("unknown config key '" + std::string(key) + "'");
        }
        if (record->desc.mutability == ConfigMutability::ReadOnly) {
            return Status::failure("config key '" + record->desc.key + "' is read-only");
        }
        if (startupLocked_ && record->desc.mutability == ConfigMutability::StartupOnly) {
            return Status::failure("cannot reset startup-only config '" + record->desc.key +
                                   "' while engine is running");
        }
        if (record->currentValue != record->desc.defaultValue) {
            ConfigChangeEvent event;
            event.key = record->desc.key;
            event.category = record->desc.category;
            event.oldValue = record->currentValue;
            event.newValue = record->desc.defaultValue;
            event.sourceScope = ConfigScope::EngineCore;

            record->currentValue = record->desc.defaultValue;
            record->lastModifiedScope = ConfigScope::EngineCore;
            ++record->revision;
            if (record->desc.scope == ConfigScope::User) {
                dirtyUserScope_ = true;
            }
            auto callbacks = collectListenersLocked(record->desc.key);
            if (!callbacks.empty()) {
                pending.push_back(PendingNotification{std::move(event), std::move(callbacks)});
            }
        }
    }
    dispatchNotifications(std::move(pending));
    return Status::success();
}

size_t ConfigRegistry::resetCategoryToDefaults(std::string_view category) {
    size_t resetCount = 0;
    std::vector<PendingNotification> pending;
    {
        std::unique_lock lock(mutex_);
        for (auto& [key, record] : entries_) {
            if (record.desc.category != category) continue;
            if (record.desc.mutability == ConfigMutability::ReadOnly) continue;
            if (startupLocked_ && record.desc.mutability == ConfigMutability::StartupOnly) continue;
            if (record.currentValue != record.desc.defaultValue) {
                ConfigChangeEvent event;
                event.key = record.desc.key;
                event.category = record.desc.category;
                event.oldValue = record.currentValue;
                event.newValue = record.desc.defaultValue;
                event.sourceScope = ConfigScope::EngineCore;
                record.currentValue = record.desc.defaultValue;
                record.lastModifiedScope = ConfigScope::EngineCore;
                ++record.revision;
                if (record.desc.scope == ConfigScope::User) {
                    dirtyUserScope_ = true;
                }
                ++resetCount;
                auto callbacks = collectListenersLocked(record.desc.key);
                if (!callbacks.empty()) {
                    pending.push_back(PendingNotification{std::move(event), std::move(callbacks)});
                }
            }
        }
    }
    dispatchNotifications(std::move(pending));
    return resetCount;
}

void ConfigRegistry::resetAllToDefaults(bool includeStartupOnly) {
    std::vector<PendingNotification> pending;
    {
        std::unique_lock lock(mutex_);
        for (auto& [key, record] : entries_) {
            if (record.desc.mutability == ConfigMutability::ReadOnly) continue;
            if (record.desc.mutability == ConfigMutability::StartupOnly &&
                (startupLocked_ || !includeStartupOnly)) {
                continue;
            }
            if (record.currentValue != record.desc.defaultValue) {
                ConfigChangeEvent event;
                event.key = record.desc.key;
                event.category = record.desc.category;
                event.oldValue = record.currentValue;
                event.newValue = record.desc.defaultValue;
                event.sourceScope = ConfigScope::EngineCore;
                record.currentValue = record.desc.defaultValue;
                record.lastModifiedScope = ConfigScope::EngineCore;
                ++record.revision;
                if (record.desc.scope == ConfigScope::User) {
                    dirtyUserScope_ = true;
                }
                auto callbacks = collectListenersLocked(record.desc.key);
                if (!callbacks.empty()) {
                    pending.push_back(PendingNotification{std::move(event), std::move(callbacks)});
                }
            }
        }
    }
    dispatchNotifications(std::move(pending));
}

std::optional<ConfigEntrySnapshot> ConfigRegistry::inspect(std::string_view key) const {
    std::shared_lock lock(mutex_);
    const EntryRecord* record = findLocked(key);
    if (record == nullptr) {
        return std::nullopt;
    }
    ConfigEntrySnapshot snap;
    snap.desc = record->desc;
    snap.currentValue = record->currentValue;
    snap.lastModifiedScope = record->lastModifiedScope;
    snap.isDefault = (record->currentValue == record->desc.defaultValue);
    snap.revision = record->revision;
    return snap;
}

std::vector<ConfigEntrySnapshot> ConfigRegistry::entriesInCategory(std::string_view category) const {
    std::shared_lock lock(mutex_);
    std::vector<const EntryRecord*> matched;
    for (const auto& [key, record] : entries_) {
        if (record.desc.category == category) {
            matched.push_back(&record);
        }
    }
    std::sort(matched.begin(), matched.end(), [](const EntryRecord* a, const EntryRecord* b) {
        return a->registrationOrder < b->registrationOrder;
    });
    std::vector<ConfigEntrySnapshot> out;
    out.reserve(matched.size());
    for (const EntryRecord* r : matched) {
        ConfigEntrySnapshot snap;
        snap.desc = r->desc;
        snap.currentValue = r->currentValue;
        snap.lastModifiedScope = r->lastModifiedScope;
        snap.isDefault = (r->currentValue == r->desc.defaultValue);
        snap.revision = r->revision;
        out.push_back(std::move(snap));
    }
    return out;
}

std::vector<ConfigEntrySnapshot> ConfigRegistry::allEntries() const {
    std::shared_lock lock(mutex_);
    std::vector<const EntryRecord*> ordered;
    ordered.reserve(entries_.size());
    for (const auto& [key, record] : entries_) {
        ordered.push_back(&record);
    }
    std::sort(ordered.begin(), ordered.end(), [](const EntryRecord* a, const EntryRecord* b) {
        return a->registrationOrder < b->registrationOrder;
    });
    std::vector<ConfigEntrySnapshot> out;
    out.reserve(ordered.size());
    for (const EntryRecord* r : ordered) {
        ConfigEntrySnapshot snap;
        snap.desc = r->desc;
        snap.currentValue = r->currentValue;
        snap.lastModifiedScope = r->lastModifiedScope;
        snap.isDefault = (r->currentValue == r->desc.defaultValue);
        snap.revision = r->revision;
        out.push_back(std::move(snap));
    }
    return out;
}

std::vector<std::string> ConfigRegistry::categories() const {
    std::shared_lock lock(mutex_);
    std::set<std::string> unique;
    for (const auto& [key, record] : entries_) {
        unique.insert(record.desc.category);
    }
    return std::vector<std::string>(unique.begin(), unique.end());
}

ConfigRegistry::ListenerId ConfigRegistry::addListener(ListenerCallback cb) {
    if (!cb) return 0;
    std::unique_lock lock(mutex_);
    const ListenerId id = nextListenerId_++;
    listeners_.push_back(ListenerRecord{id, {}, std::move(cb)});
    return id;
}

ConfigRegistry::ListenerId ConfigRegistry::addKeyListener(std::string_view key, ListenerCallback cb) {
    if (!cb || key.empty()) return 0;
    std::unique_lock lock(mutex_);
    std::string canonical(key);
    if (const EntryRecord* record = findLocked(key)) {
        canonical = record->desc.key;
    }
    const ListenerId id = nextListenerId_++;
    listeners_.push_back(ListenerRecord{id, std::move(canonical), std::move(cb)});
    return id;
}

bool ConfigRegistry::removeListener(ListenerId id) {
    if (id == 0) return false;
    std::unique_lock lock(mutex_);
    const size_t before = listeners_.size();
    listeners_.erase(std::remove_if(listeners_.begin(), listeners_.end(),
                                    [id](const ListenerRecord& r) { return r.id == id; }),
                     listeners_.end());
    return listeners_.size() != before;
}

Status ConfigRegistry::addMigration(int fromVersion, int toVersion,
                                    std::function<Status(Json&)> migrateFn) {
    if (fromVersion < kMinSupportedVersion || toVersion <= fromVersion || toVersion > kFormatVersion) {
        return Status::failure("invalid migration version range");
    }
    if (!migrateFn) {
        return Status::failure("migration callback must not be null");
    }
    std::unique_lock lock(mutex_);
    migrations_.push_back(ConfigMigration{fromVersion, toVersion, std::move(migrateFn)});
    return Status::success();
}

Json ConfigRegistry::exportToJson(std::optional<ConfigScope> scopeFilter, bool includeDefaults) const {
    std::shared_lock lock(mutex_);
    std::vector<const EntryRecord*> ordered;
    for (const auto& [key, record] : entries_) {
        if (!hasFlag(record.desc.flags, ConfigFlags::Persistent)) continue;
        if (scopeFilter.has_value() && record.desc.scope != *scopeFilter) continue;
        if (!includeDefaults && record.currentValue == record.desc.defaultValue) continue;
        ordered.push_back(&record);
    }
    std::sort(ordered.begin(), ordered.end(), [](const EntryRecord* a, const EntryRecord* b) {
        return a->registrationOrder < b->registrationOrder;
    });

    Json values = Json::object();
    for (const EntryRecord* r : ordered) {
        values[r->desc.key] = r->currentValue.toJson();
    }
    Json root;
    root["format"] = kConfigFormat;
    root["version"] = kFormatVersion;
    if (scopeFilter.has_value()) {
        root["scope"] = configScopeName(*scopeFilter);
    }
    root["values"] = std::move(values);
    return root;
}

Expected<ConfigLoadReport> ConfigRegistry::importFromJson(
    const Json& root, std::optional<ConfigScope> overrideScope) {
    if (!root.is_object()) {
        return Expected<ConfigLoadReport>::failure("config JSON root is not an object");
    }
    if (const auto fmtIt = root.find("format"); fmtIt != root.end()) {
        if (!fmtIt->is_string() || fmtIt->get<std::string>() != kConfigFormat) {
            return Expected<ConfigLoadReport>::failure("not a Burhan config file");
        }
    }
    const int version = jsonValue<int>(root, "version", kFormatVersion);
    if (version < kMinSupportedVersion) {
        return Expected<ConfigLoadReport>::failure("invalid config version " + std::to_string(version));
    }
    if (version > kFormatVersion) {
        return Expected<ConfigLoadReport>::failure(
            "config written by newer engine (version " + std::to_string(version) + ")");
    }

    ConfigScope fileScope = ConfigScope::Project;
    if (const auto scopeIt = root.find("scope"); scopeIt != root.end() && scopeIt->is_string()) {
        parseConfigScope(scopeIt->get<std::string>(), &fileScope);
    }
    const ConfigScope effectiveScope = overrideScope.value_or(fileScope);

    Json working = root;
    ConfigLoadReport report;
    report.formatVersion = version;

    std::vector<PendingNotification> pending;
    {
        std::unique_lock lock(mutex_);
        int curVersion = version;
        while (curVersion < kFormatVersion) {
            bool applied = false;
            for (const auto& mig : migrations_) {
                if (mig.fromVersion == curVersion) {
                    const Status migStatus = mig.migrate(working);
                    if (!migStatus) {
                        return Expected<ConfigLoadReport>::failure(
                            "config migration v" + std::to_string(mig.fromVersion) + "->v" +
                            std::to_string(mig.toVersion) + " failed: " + migStatus.error);
                    }
                    curVersion = mig.toVersion;
                    ++report.migratedCount;
                    applied = true;
                    break;
                }
            }
            if (!applied) {
                return Expected<ConfigLoadReport>::failure(
                    "no config migration path from version " + std::to_string(curVersion));
            }
        }

        const auto valuesIt = working.find("values");
        if (valuesIt == working.end() || !valuesIt->is_object()) {
            return Expected<ConfigLoadReport>::failure("config payload missing 'values' object");
        }

        for (auto it = valuesIt->begin(); it != valuesIt->end(); ++it) {
            const std::string& rawKey = it.key();
            EntryRecord* record = findLocked(rawKey);
            if (record == nullptr) {
                ++report.unknownCount;
                report.warnings.push_back("unknown config key '" + rawKey + "' ignored");
                continue;
            }
            if (rawKey != record->desc.key) {
                ++report.migratedCount;
                report.warnings.push_back("deprecated config key '" + rawKey + "' migrated to '" +
                                          record->desc.key + "'");
            }
            if (record->desc.mutability == ConfigMutability::ReadOnly) {
                ++report.rejectedCount;
                report.errors.push_back("config key '" + record->desc.key + "' is read-only");
                continue;
            }

            auto parsed = ConfigValue::fromJson(record->desc.type, it.value());
            if (!parsed) {
                ++report.rejectedCount;
                report.errors.push_back("config '" + record->desc.key + "': " + parsed.error());
                continue;
            }
            const Status validation = record->desc.validator.validate(*parsed);
            if (!validation) {
                ++report.rejectedCount;
                report.errors.push_back("config '" + record->desc.key + "': " + validation.error);
                continue;
            }

            if (startupLocked_ && record->desc.mutability == ConfigMutability::StartupOnly) {
                if (*parsed != record->currentValue) {
                    ++report.rejectedCount;
                    report.errors.push_back("startup-only config '" + record->desc.key +
                                            "' cannot change while running");
                }
                continue;
            }

            if (record->currentValue != *parsed) {
                ConfigChangeEvent event;
                event.key = record->desc.key;
                event.category = record->desc.category;
                event.oldValue = record->currentValue;
                event.newValue = *parsed;
                event.sourceScope = effectiveScope;

                record->currentValue = *parsed;
                record->lastModifiedScope = effectiveScope;
                ++record->revision;

                auto callbacks = collectListenersLocked(record->desc.key);
                if (!callbacks.empty()) {
                    pending.push_back(PendingNotification{std::move(event), std::move(callbacks)});
                }
            }
            ++report.loadedCount;
        }
    }
    dispatchNotifications(std::move(pending));
    return report;
}

Status ConfigRegistry::save(FileSystem& fs, const std::string& path,
                            std::optional<ConfigScope> scopeFilter, bool includeDefaults) const {
    const Json payload = exportToJson(scopeFilter, includeDefaults);
    return fs.writeJson(path, payload.dump(2));
}

Expected<ConfigLoadReport> ConfigRegistry::load(FileSystem& fs, const std::string& path,
                                                std::optional<ConfigScope> overrideScope) {
    if (!fs.exists(path)) {
        return Expected<ConfigLoadReport>::failure("config file not found: " + path);
    }
    std::string text;
    if (!fs.readText(path, &text)) {
        return Expected<ConfigLoadReport>::failure("cannot read config file: " + path);
    }
    const Json parsed = parseJsonOr(text, Json());
    if (parsed.is_null() || parsed.is_discarded()) {
        return Expected<ConfigLoadReport>::failure("malformed JSON in config file: " + path);
    }
    return importFromJson(parsed, overrideScope);
}

ConfigLoadReport ConfigRegistry::loadOrKeepDefaults(FileSystem& fs, const std::string& path,
                                                    std::optional<ConfigScope> overrideScope) {
    ConfigLoadReport report;
    if (!fs.exists(path)) {
        report.usedDefaultsOnly = true;
        report.warnings.push_back("config file missing (" + path + "); using defaults");
        return report;
    }
    auto loaded = load(fs, path, overrideScope);
    if (!loaded) {
        BURHAN_WARN(kTag, "config load failed (" << path << "): " << loaded.error()
                                                 << "; preserving safe defaults");
        reportFailure(ErrorCode::IoError, Severity::Warning,
                      "config load failed (" + path + "): " + loaded.error());
        report.usedDefaultsOnly = true;
        report.errors.push_back(loaded.error());
        return report;
    }
    for (const auto& warn : loaded->warnings) {
        BURHAN_WARN(kTag, path << ": " << warn);
    }
    for (const auto& err : loaded->errors) {
        BURHAN_WARN(kTag, path << ": rejected value: " << err);
        reportFailure(ErrorCode::ValidationError, Severity::Warning, path + ": " + err);
    }
    return *loaded;
}

void ConfigRegistry::clear() {
    std::unique_lock lock(mutex_);
    entries_.clear();
    aliases_.clear();
    listeners_.clear();
    migrations_.clear();
    startupLocked_ = false;
    dirtyUserScope_ = false;
    nextOrder_ = 1;
    nextListenerId_ = 1;
    installBuiltInMigrations();
}

// -----------------------------------------------------------------------------
// Default engine options across all core subsystems
// -----------------------------------------------------------------------------

namespace {

ConfigEntryDesc makeDesc(std::string key, std::string category, std::string displayName,
                         std::string description, ConfigValueType type, ConfigValue defaultValue,
                         ConfigMutability mutability, ConfigScope scope,
                         ConfigValidator validator = {},
                         std::vector<std::string> deprecatedAliases = {}) {
    ConfigEntryDesc d;
    d.key = std::move(key);
    d.category = std::move(category);
    d.displayName = std::move(displayName);
    d.description = std::move(description);
    d.type = type;
    d.defaultValue = std::move(defaultValue);
    d.mutability = mutability;
    d.scope = scope;
    d.validator = std::move(validator);
    d.deprecatedAliases = std::move(deprecatedAliases);
    return d;
}

Status reg(ConfigRegistry& registry, ConfigEntryDesc desc) {
    if (registry.has(desc.key)) {
        return Status::success();
    }
    return registry.registerOption(std::move(desc));
}

}  // namespace

Status registerEngineDefaultConfig(ConfigRegistry& registry) {
    Status s = Status::success();

    // 1. Engine Core
    s = reg(registry, makeDesc(
        "core.appName", "core", "Application Name",
        "Human-readable engine or project application title.",
        ConfigValueType::String, ConfigValue::makeString("BURHAN Engine"),
        ConfigMutability::StartupOnly, ConfigScope::Project,
        ConfigValidator::nonEmptyString(128)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "core.logLevel", "core", "Log Level",
        "Minimum runtime log verbosity.",
        ConfigValueType::Enum, ConfigValue::makeEnum("debug"),
        ConfigMutability::Runtime, ConfigScope::Developer,
        ConfigValidator::oneOfStrings({"trace", "debug", "info", "warn", "error"})));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "core.headless", "core", "Headless Mode",
        "Run without creating a window or graphics surface.",
        ConfigValueType::Bool, ConfigValue::makeBool(false),
        ConfigMutability::StartupOnly, ConfigScope::Developer));
    if (!s) return s;

    // 2. Memory
    s = reg(registry, makeDesc(
        "memory.frameArenaBytes", "memory", "Frame Arena Size (Bytes)",
        "Capacity of the per-frame transient arena allocator.",
        ConfigValueType::Int, ConfigValue::makeInt(65536),
        ConfigMutability::StartupOnly, ConfigScope::EngineCore,
        ConfigValidator::powerOfTwo(4096, 64 * 1024 * 1024)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "memory.trackAllocations", "memory", "Track Allocation Stats",
        "Enable runtime arena and asset memory telemetry counters.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::Developer));
    if (!s) return s;

    // 3. Job System
    s = reg(registry, makeDesc(
        "jobs.workerCount", "jobs", "Worker Thread Count",
        "Worker threads for JobSystem (0 = automatic hardware_concurrency - 1).",
        ConfigValueType::Int, ConfigValue::makeInt(0),
        ConfigMutability::StartupOnly, ConfigScope::Platform,
        ConfigValidator::range(0, 64)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "jobs.defaultGrain", "jobs", "Default Parallel Grain",
        "Default chunk size for parallelFor dispatches.",
        ConfigValueType::Int, ConfigValue::makeInt(64),
        ConfigMutability::Runtime, ConfigScope::EngineCore,
        ConfigValidator::range(1, 4096)));
    if (!s) return s;

    // 4. Renderer
    s = reg(registry, makeDesc(
        "renderer.shadows.enabled", "renderer", "Enable Shadows",
        "Enable directional shadow mapping pass.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::Project));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.shadowMapSize", "renderer", "Shadow Map Resolution",
        "Shadow cascade texture dimension in pixels.",
        ConfigValueType::Int, ConfigValue::makeInt(1024),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::powerOfTwo(256, 4096), {"render.shadowMapSize"}));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.shadowCascades", "renderer", "Shadow Cascades",
        "Number of directional shadow cascades (clamped by device capabilities).",
        ConfigValueType::Int, ConfigValue::makeInt(2),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(1, 4)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.exposure", "renderer", "Exposure",
        "HDR scene exposure multiplier before ACES tone mapping.",
        ConfigValueType::Float, ConfigValue::makeFloat(1.0),
        ConfigMutability::Runtime, ConfigScope::Project,
        ConfigValidator::range(0.05, 16.0)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.bloom.enabled", "renderer", "Bloom Enabled",
        "Enable half-resolution HDR bloom post pass.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::User));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.fxaa.enabled", "renderer", "FXAA Enabled",
        "Enable post-tonemap LDR edge anti-aliasing.",
        ConfigValueType::Bool, ConfigValue::makeBool(false),
        ConfigMutability::Runtime, ConfigScope::User));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.ssao.enabled", "renderer", "SSAO Enabled",
        "Enable screen-space ambient occlusion passes.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::User));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.ssao.quality", "renderer", "SSAO Quality",
        "SSAO tap tier: auto, low (8), medium (16), or high (32).",
        ConfigValueType::Enum, ConfigValue::makeEnum("auto"),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::oneOfStrings({"auto", "low", "medium", "high"})));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.msaaSamples", "renderer", "MSAA Samples",
        "Multisample count on HDR scene target (1, 2, or 4).",
        ConfigValueType::Int, ConfigValue::makeInt(1),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::oneOfInts({1, 2, 4})));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "renderer.frustumCulling", "renderer", "Frustum Culling",
        "Enable CPU frustum culling before opaque/shadow submission.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::Developer));
    if (!s) return s;

    // 5. RHI
    s = reg(registry, makeDesc(
        "rhi.backend", "rhi", "RHI Backend",
        "Preferred graphics hardware interface backend.",
        ConfigValueType::Enum, ConfigValue::makeEnum("gles3"),
        ConfigMutability::StartupOnly, ConfigScope::Platform,
        ConfigValidator::oneOfStrings({"auto", "gles3", "null"})));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "rhi.gpuTiming.enabled", "rhi", "GPU Timer Queries",
        "Enable EXT_disjoint_timer_query GPU frame timing when supported.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::Developer));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "rhi.validation", "rhi", "RHI Validation",
        "Enable extra RHI descriptor and resource state diagnostics.",
        ConfigValueType::Bool, ConfigValue::makeBool(false),
        ConfigMutability::StartupOnly, ConfigScope::Developer));
    if (!s) return s;

    // 6. Asset Management
    s = reg(registry, makeDesc(
        "assets.indexPath", "assets", "Asset Index Path",
        "Relative path to the project asset database index.",
        ConfigValueType::String, ConfigValue::makeString("assets.index.json"),
        ConfigMutability::StartupOnly, ConfigScope::Project,
        ConfigValidator::nonEmptyString(260)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "assets.maxTextureSize", "assets", "Max Imported Texture Size",
        "Maximum texture dimension permitted during asset upload.",
        ConfigValueType::Int, ConfigValue::makeInt(2048),
        ConfigMutability::Runtime, ConfigScope::Platform,
        ConfigValidator::powerOfTwo(128, 8192)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "assets.generateMipmaps", "assets", "Generate Mipmaps",
        "Generate GPU mipmap chains on uploaded material textures.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::Project));
    if (!s) return s;

    // 7. Scene Systems
    s = reg(registry, makeDesc(
        "scene.defaultPath", "scene", "Default Scene Path",
        "Project-relative path of the startup scene.",
        ConfigValueType::String, ConfigValue::makeString("scene/main.bsn"),
        ConfigMutability::StartupOnly, ConfigScope::Project,
        ConfigValidator::nonEmptyString(260)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "scene.maxUndoDepth", "scene", "Undo Stack Capacity",
        "Maximum number of undoable editor commands retained.",
        ConfigValueType::Int, ConfigValue::makeInt(128),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(8, 2048)));
    if (!s) return s;

    // 8. Physics
    s = reg(registry, makeDesc(
        "physics.gravity", "physics", "Gravity Vector",
        "World-space gravitational acceleration (m/s^2).",
        ConfigValueType::Vec3, ConfigValue::makeVec3(glm::vec3(0.0f, -9.81f, 0.0f)),
        ConfigMutability::Runtime, ConfigScope::Project,
        ConfigValidator::range(-100.0, 100.0)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "physics.fixedTimestep", "physics", "Fixed Simulation Step (s)",
        "Maximum single physics integration step in seconds.",
        ConfigValueType::Float, ConfigValue::makeFloat(0.05),
        ConfigMutability::Runtime, ConfigScope::Project,
        ConfigValidator::range(0.001, 0.1)));
    if (!s) return s;

    // 9. Audio
    s = reg(registry, makeDesc(
        "audio.masterVolume", "audio", "Master Volume",
        "Linear master output gain [0..1].",
        ConfigValueType::Float, ConfigValue::makeFloat(1.0),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(0.0, 1.0)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "audio.maxVoices", "audio", "Maximum Audio Voices",
        "Maximum concurrent mixer voices reserved at startup.",
        ConfigValueType::Int, ConfigValue::makeInt(32),
        ConfigMutability::StartupOnly, ConfigScope::Platform,
        ConfigValidator::range(4, 256)));
    if (!s) return s;

    // 10. Input
    s = reg(registry, makeDesc(
        "input.orbitSensitivity", "input", "Orbit Sensitivity",
        "Viewport camera orbit sensitivity multiplier.",
        ConfigValueType::Float, ConfigValue::makeFloat(1.0),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(0.1, 10.0)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "input.deadzone", "input", "Analog Deadzone",
        "Minimum normalized axis deflection before input registers.",
        ConfigValueType::Float, ConfigValue::makeFloat(0.15),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(0.0, 0.5)));
    if (!s) return s;

    // 11. Editor
    s = reg(registry, makeDesc(
        "editor.drawGrid", "editor", "Show World Grid",
        "Render ground reference grid in editor viewport.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::User));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "editor.drawAxes", "editor", "Show World Axes",
        "Render XYZ origin axes in editor viewport.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::User));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "editor.drawSelectionBounds", "editor", "Show Selection Bounds",
        "Render bounding box around selected entity.",
        ConfigValueType::Bool, ConfigValue::makeBool(true),
        ConfigMutability::Runtime, ConfigScope::User));
    if (!s) return s;

    // 12. BART
    s = reg(registry, makeDesc(
        "bart.enabled", "bart", "BART Adaptive Reality",
        "Enable BURHAN Adaptive Reality Technology dynamic resolution & LOD.",
        ConfigValueType::Bool, ConfigValue::makeBool(false),
        ConfigMutability::Runtime, ConfigScope::User));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "bart.targetFrameMs", "bart", "BART Target Frame Time (ms)",
        "Frame time budget used by the BART adaptive controller.",
        ConfigValueType::Float, ConfigValue::makeFloat(16.67),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(4.0, 100.0)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "bart.minScale", "bart", "BART Minimum Render Scale",
        "Lower bound on adaptive scene resolution scale.",
        ConfigValueType::Float, ConfigValue::makeFloat(0.5),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(0.25, 1.0)));
    if (!s) return s;

    s = reg(registry, makeDesc(
        "bart.maxScale", "bart", "BART Maximum Render Scale",
        "Upper bound on adaptive scene resolution scale.",
        ConfigValueType::Float, ConfigValue::makeFloat(1.0),
        ConfigMutability::Runtime, ConfigScope::User,
        ConfigValidator::range(0.5, 1.0)));
    if (!s) return s;

    BURHAN_DEBUG(kTag, "registered " << registry.entryCount() << " default engine config options");
    return Status::success();
}

}  // namespace burhan::config
