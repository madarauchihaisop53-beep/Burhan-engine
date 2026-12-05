// Runtime Configuration Management for BURHAN Engine.
//
// Centralized, thread-safe, typed, validated, versioned configuration registry.
//
// Design rules:
//   * Mutability is explicit: StartupOnly settings cannot be changed once the engine
//     locks startup configuration; ReadOnly settings cannot be mutated via set().
//   * Scope distinguishes EngineCore, Project, User, Platform, and Developer settings.
//   * Every registered option carries a validated default value; missing or corrupt
//     config files never leave subsystems with invalid or uninitialized values.
//   * Thread-safe reads via std::shared_mutex; change listeners are invoked outside
//     the lock to prevent deadlocks.
//   * Persistence uses burhan::FileSystem (never direct stdio/POSIX calls).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/glm.hpp>

#include "core/error.hpp"
#include "core/json.hpp"
#include "core/result.hpp"

namespace burhan {
class FileSystem;
}

namespace burhan::config {

enum class ConfigValueType : uint8_t {
    Bool = 0,
    Int = 1,
    Float = 2,
    String = 3,
    Vec3 = 4,
    Enum = 5,  // String-backed named enum validated against allowedStrings.
};

const char* configValueTypeName(ConfigValueType type) noexcept;

enum class ConfigMutability : uint8_t {
    StartupOnly = 0,  // Configurable before lockStartup(); rejected while engine runs.
    Runtime = 1,      // Safe to modify at runtime (triggers change notifications).
    ReadOnly = 2,     // Fixed/detected at boot; cannot be modified via set().
};

const char* configMutabilityName(ConfigMutability mutability) noexcept;

enum class ConfigScope : uint8_t {
    EngineCore = 0,
    Project = 1,
    User = 2,
    Platform = 3,
    Developer = 4,
};

const char* configScopeName(ConfigScope scope) noexcept;
bool parseConfigScope(std::string_view name, ConfigScope* out) noexcept;

enum class ConfigFlags : uint32_t {
    None = 0,
    Persistent = 1u << 0,
    Hidden = 1u << 1,
    RestartRequired = 1u << 2,
    Deprecated = 1u << 3,
    EditorVisible = 1u << 4,
    AiInspectable = 1u << 5,
};

inline constexpr ConfigFlags operator|(ConfigFlags a, ConfigFlags b) noexcept {
    return static_cast<ConfigFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}
inline constexpr ConfigFlags operator&(ConfigFlags a, ConfigFlags b) noexcept {
    return static_cast<ConfigFlags>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}
inline constexpr bool hasFlag(ConfigFlags mask, ConfigFlags flag) noexcept {
    return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(flag)) != 0;
}

class ConfigValue {
public:
    using Storage = std::variant<bool, int64_t, double, std::string, glm::vec3>;

    ConfigValue() : type_(ConfigValueType::Bool), storage_(false) {}
    explicit ConfigValue(bool v) : type_(ConfigValueType::Bool), storage_(v) {}
    explicit ConfigValue(int32_t v) : type_(ConfigValueType::Int), storage_(static_cast<int64_t>(v)) {}
    explicit ConfigValue(int64_t v) : type_(ConfigValueType::Int), storage_(v) {}
    explicit ConfigValue(float v) : type_(ConfigValueType::Float), storage_(static_cast<double>(v)) {}
    explicit ConfigValue(double v) : type_(ConfigValueType::Float), storage_(v) {}
    explicit ConfigValue(const char* v, ConfigValueType t = ConfigValueType::String)
        : type_(t), storage_(std::string(v ? v : "")) {}
    explicit ConfigValue(std::string v, ConfigValueType t = ConfigValueType::String)
        : type_(t), storage_(std::move(v)) {}
    explicit ConfigValue(const glm::vec3& v) : type_(ConfigValueType::Vec3), storage_(v) {}

    static ConfigValue makeBool(bool v) { return ConfigValue(v); }
    static ConfigValue makeInt(int64_t v) { return ConfigValue(v); }
    static ConfigValue makeFloat(double v) { return ConfigValue(v); }
    static ConfigValue makeString(std::string v) { return ConfigValue(std::move(v), ConfigValueType::String); }
    static ConfigValue makeEnum(std::string v) { return ConfigValue(std::move(v), ConfigValueType::Enum); }
    static ConfigValue makeVec3(const glm::vec3& v) { return ConfigValue(v); }

    ConfigValueType type() const noexcept { return type_; }
    Expected<bool> asBool() const;
    Expected<int64_t> asInt() const;
    Expected<double> asFloat() const;
    Expected<std::string> asString() const;
    Expected<glm::vec3> asVec3() const;

    Json toJson() const;
    static Expected<ConfigValue> fromJson(ConfigValueType expectedType, const Json& json);

    bool operator==(const ConfigValue& other) const noexcept;
    bool operator!=(const ConfigValue& other) const noexcept { return !(*this == other); }

private:
    ConfigValueType type_ = ConfigValueType::Bool;
    Storage storage_;
};

struct ConfigValidator {
    bool hasMin = false;
    double minValue = 0.0;
    bool hasMax = false;
    double maxValue = 0.0;
    bool requireFinite = true;
    bool requirePowerOfTwo = false;
    bool nonEmpty = false;
    size_t maxLength = 0;
    std::vector<std::string> allowedStrings;
    std::vector<int64_t> allowedInts;
    std::function<Status(const ConfigValue&)> custom;

    Status validateDefinition(ConfigValueType type) const;
    Status validate(const ConfigValue& value) const;

    static ConfigValidator range(double minVal, double maxVal) {
        ConfigValidator v;
        v.hasMin = true;
        v.minValue = minVal;
        v.hasMax = true;
        v.maxValue = maxVal;
        return v;
    }
    static ConfigValidator powerOfTwo(int64_t minVal, int64_t maxVal) {
        ConfigValidator v;
        v.hasMin = true;
        v.minValue = static_cast<double>(minVal);
        v.hasMax = true;
        v.maxValue = static_cast<double>(maxVal);
        v.requirePowerOfTwo = true;
        return v;
    }
    static ConfigValidator oneOfStrings(std::vector<std::string> choices) {
        ConfigValidator v;
        v.allowedStrings = std::move(choices);
        return v;
    }
    static ConfigValidator oneOfInts(std::vector<int64_t> choices) {
        ConfigValidator v;
        v.allowedInts = std::move(choices);
        return v;
    }
    static ConfigValidator nonEmptyString(size_t maxLen = 0) {
        ConfigValidator v;
        v.nonEmpty = true;
        v.maxLength = maxLen;
        return v;
    }
    static ConfigValidator customRule(std::function<Status(const ConfigValue&)> fn) {
        ConfigValidator v;
        v.custom = std::move(fn);
        return v;
    }
};

struct ConfigEntryDesc {
    std::string key;
    std::string category;  // If empty, inferred from the first segment before '.'.
    std::string displayName;
    std::string description;
    ConfigValueType type = ConfigValueType::Bool;
    ConfigValue defaultValue;
    ConfigMutability mutability = ConfigMutability::Runtime;
    ConfigScope scope = ConfigScope::Project;
    ConfigFlags flags =
        ConfigFlags::Persistent | ConfigFlags::EditorVisible | ConfigFlags::AiInspectable;
    ConfigValidator validator;
    int minVersion = 1;
    std::vector<std::string> deprecatedAliases;
};

struct ConfigEntrySnapshot {
    ConfigEntryDesc desc;
    ConfigValue currentValue;
    ConfigScope lastModifiedScope = ConfigScope::EngineCore;
    bool isDefault = true;
    uint64_t revision = 0;
};

struct ConfigChangeEvent {
    std::string key;
    std::string category;
    ConfigValue oldValue;
    ConfigValue newValue;
    ConfigScope sourceScope = ConfigScope::Project;
};

struct ConfigLoadReport {
    int formatVersion = 0;
    bool usedDefaultsOnly = false;
    size_t loadedCount = 0;
    size_t migratedCount = 0;
    size_t unknownCount = 0;
    size_t rejectedCount = 0;
    std::vector<std::string> warnings;
    std::vector<std::string> errors;
};

struct ConfigMigration {
    int fromVersion = 0;
    int toVersion = 0;
    std::function<Status(Json&)> migrate;
};

class ConfigRegistry {
public:
    static constexpr int kFormatVersion = 2;
    static constexpr int kMinSupportedVersion = 1;

    using ListenerId = uint64_t;
    using ListenerCallback = std::function<void(const ConfigChangeEvent&)>;

    class ScopedListener {
    public:
        ScopedListener() = default;
        ScopedListener(ConfigRegistry* registry, ListenerId id)
            : registry_(registry), id_(id) {}
        ~ScopedListener() { reset(); }

        ScopedListener(const ScopedListener&) = delete;
        ScopedListener& operator=(const ScopedListener&) = delete;
        ScopedListener(ScopedListener&& other) noexcept
            : registry_(other.registry_), id_(other.id_) {
            other.registry_ = nullptr;
            other.id_ = 0;
        }
        ScopedListener& operator=(ScopedListener&& other) noexcept {
            if (this != &other) {
                reset();
                registry_ = other.registry_;
                id_ = other.id_;
                other.registry_ = nullptr;
                other.id_ = 0;
            }
            return *this;
        }

        void reset() {
            if (registry_ != nullptr && id_ != 0) {
                registry_->removeListener(id_);
            }
            registry_ = nullptr;
            id_ = 0;
        }
        ListenerId id() const noexcept { return id_; }

    private:
        ConfigRegistry* registry_ = nullptr;
        ListenerId id_ = 0;
    };

    ConfigRegistry();
    ~ConfigRegistry() = default;
    ConfigRegistry(const ConfigRegistry&) = delete;
    ConfigRegistry& operator=(const ConfigRegistry&) = delete;

    // Lifecycle boundaries (for Engine / ModuleHost / Lifecycle integration).
    void lockStartup();
    void unlockStartup();
    bool isStartupLocked() const;

    // Optional structured error reporting sink (non-owning; must outlive registry).
    void setErrorReporter(ErrorReporter* reporter);
    bool hasDirtyUserScope() const;
    void clearDirtyUserScope();

    // Option registration. Validates key syntax, uniqueness (including aliases), and defaultValue.
    Status registerOption(ConfigEntryDesc desc);
    bool has(std::string_view key) const;
    size_t entryCount() const;

    // Typed reads.
    Expected<ConfigValue> getValue(std::string_view key) const;
    Expected<bool> getBool(std::string_view key) const;
    Expected<int64_t> getInt(std::string_view key) const;
    Expected<double> getFloat(std::string_view key) const;
    Expected<std::string> getString(std::string_view key) const;
    Expected<glm::vec3> getVec3(std::string_view key) const;

    template <typename T>
    Expected<T> get(std::string_view key) const {
        if constexpr (std::is_same_v<T, bool>) {
            return getBool(key);
        } else if constexpr (std::is_same_v<T, int32_t>) {
            auto v = getInt(key);
            if (!v) return v.status();
            return static_cast<int32_t>(*v);
        } else if constexpr (std::is_same_v<T, int64_t>) {
            return getInt(key);
        } else if constexpr (std::is_same_v<T, float>) {
            auto v = getFloat(key);
            if (!v) return v.status();
            return static_cast<float>(*v);
        } else if constexpr (std::is_same_v<T, double>) {
            return getFloat(key);
        } else if constexpr (std::is_same_v<T, std::string>) {
            return getString(key);
        } else if constexpr (std::is_same_v<T, glm::vec3>) {
            return getVec3(key);
        } else {
            return Expected<T>::failure("unsupported config type");
        }
    }

    template <typename T>
    T getOr(std::string_view key, T fallback) const {
        auto v = get<T>(key);
        return v ? *v : std::move(fallback);
    }

    // Typed writes. Rejects unknown keys, ReadOnly entries, StartupOnly entries while locked,
    // type mismatches, and validation failures.
    Status setValue(std::string_view key, const ConfigValue& value,
                    ConfigScope sourceScope = ConfigScope::Project);
    Status setBool(std::string_view key, bool value, ConfigScope sourceScope = ConfigScope::Project);
    Status setInt(std::string_view key, int64_t value, ConfigScope sourceScope = ConfigScope::Project);
    Status setFloat(std::string_view key, double value, ConfigScope sourceScope = ConfigScope::Project);
    Status setString(std::string_view key, std::string value,
                     ConfigScope sourceScope = ConfigScope::Project);
    Status setEnum(std::string_view key, std::string value,
                   ConfigScope sourceScope = ConfigScope::Project);
    Status setVec3(std::string_view key, const glm::vec3& value,
                   ConfigScope sourceScope = ConfigScope::Project);

    template <typename T>
    Status set(std::string_view key, const T& value,
               ConfigScope sourceScope = ConfigScope::Project) {
        if constexpr (std::is_same_v<T, bool>) {
            return setBool(key, value, sourceScope);
        } else if constexpr (std::is_same_v<T, int32_t> || std::is_same_v<T, int64_t>) {
            return setInt(key, static_cast<int64_t>(value), sourceScope);
        } else if constexpr (std::is_same_v<T, float> || std::is_same_v<T, double>) {
            return setFloat(key, static_cast<double>(value), sourceScope);
        } else if constexpr (std::is_same_v<T, std::string>) {
            return setString(key, value, sourceScope);
        } else if constexpr (std::is_same_v<T, const char*>) {
            return setString(key, value ? std::string(value) : std::string(), sourceScope);
        } else if constexpr (std::is_same_v<T, glm::vec3>) {
            return setVec3(key, value, sourceScope);
        } else {
            return Status::failure("unsupported config value type");
        }
    }

    Status resetToDefault(std::string_view key);
    size_t resetCategoryToDefaults(std::string_view category);
    void resetAllToDefaults(bool includeStartupOnly = false);

    // Inspection & enumeration.
    std::optional<ConfigEntrySnapshot> inspect(std::string_view key) const;
    std::vector<ConfigEntrySnapshot> entriesInCategory(std::string_view category) const;
    std::vector<ConfigEntrySnapshot> allEntries() const;
    std::vector<std::string> categories() const;

    // Change notification subscription.
    ListenerId addListener(ListenerCallback cb);
    ListenerId addKeyListener(std::string_view key, ListenerCallback cb);
    bool removeListener(ListenerId id);

    // Versioning, migration, and FileSystem persistence.
    Status addMigration(int fromVersion, int toVersion, std::function<Status(Json&)> migrateFn);

    Json exportToJson(std::optional<ConfigScope> scopeFilter = std::nullopt,
                      bool includeDefaults = false) const;
    Expected<ConfigLoadReport> importFromJson(
        const Json& root, std::optional<ConfigScope> overrideScope = std::nullopt);

    Status save(FileSystem& fs, const std::string& path,
                std::optional<ConfigScope> scopeFilter = std::nullopt,
                bool includeDefaults = false) const;
    Expected<ConfigLoadReport> load(FileSystem& fs, const std::string& path,
                                    std::optional<ConfigScope> overrideScope = std::nullopt);
    // Safe startup/runtime helper: missing file keeps existing defaults cleanly; corrupt JSON
    // logs and preserves existing defaults while reporting warnings in ConfigLoadReport.
    ConfigLoadReport loadOrKeepDefaults(FileSystem& fs, const std::string& path,
                                        std::optional<ConfigScope> overrideScope = std::nullopt);

    void clear();

private:
    struct EntryRecord {
        ConfigEntryDesc desc;
        ConfigValue currentValue;
        ConfigScope lastModifiedScope = ConfigScope::EngineCore;
        uint64_t revision = 0;
        uint64_t registrationOrder = 0;
    };

    struct ListenerRecord {
        ListenerId id = 0;
        std::string keyFilter;  // empty = global listener
        ListenerCallback callback;
    };

    struct PendingNotification {
        ConfigChangeEvent event;
        std::vector<ListenerCallback> callbacks;
    };

    const EntryRecord* findLocked(std::string_view key) const;
    EntryRecord* findLocked(std::string_view key);
    std::vector<ListenerCallback> collectListenersLocked(const std::string& key) const;
    void dispatchNotifications(std::vector<PendingNotification> notifications) const;
    void reportFailure(ErrorCode code, Severity severity, std::string message) const;
    void installBuiltInMigrations();

    mutable std::shared_mutex mutex_;
    bool startupLocked_ = false;
    bool dirtyUserScope_ = false;
    std::unordered_map<std::string, EntryRecord> entries_;
    std::unordered_map<std::string, std::string> aliases_;
    std::vector<ListenerRecord> listeners_;
    std::vector<ConfigMigration> migrations_;
    uint64_t nextOrder_ = 1;
    ListenerId nextListenerId_ = 1;
    ErrorReporter* reporter_ = nullptr;
};

// Registers baseline configuration options for all core engine subsystems:
// core, memory, jobs, renderer, rhi, assets, scene, physics, audio, input, editor, bart.
Status registerEngineDefaultConfig(ConfigRegistry& registry);

}  // namespace burhan::config
