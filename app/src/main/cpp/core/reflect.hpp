// Runtime reflection / type registry for BURHAN ENGINE.
//
// Why this exists: the editor inspector, serialization, AI tool schemas and
// future scripting bindings all need the same answer to "what fields does
// this type have, what are they called, what types are they, what are
// their defaults and constraints?" Today each of those is hand-written
// per component, so a new component means touching Kotlin, tools and
// serializers. The TypeRegistry is the single source of truth: components
// register once (compile-time member pointers, no macros, no codegen),
// and every consumer reads the same metadata. See
// docs/CORE_ARCHITECTURE.md §10-§11.
//
// Design rules:
//   * No third-party reflection dependency. Registration is explicit
//     builder calls with member pointers; the registry stores type-erased
//     getters/setters. Nothing is discovered by scanning.
//   * Registration is init-time; lookup is hot-path safe. findById /
//     findByName are hash-map lookups returning pointers, no allocation,
//     no exceptions. Never call registration from a render loop.
//   * Ownership is explicit: the registry owns TypeInfo values; returned
//     pointers stay valid until unregisterType()/clear(). Callers must
//     not store pointers across those calls.
//   * No competing module registry: modules register their types through
//     registerModule(); the future module manager owns *when* modules
//     load, the registry owns *what* types exist.
//   * Thread-safe: all operations take the registry mutex. Registration
//     is intended to happen single-threaded at startup, but concurrent
//     registration is still safe (it serialises).
#pragma once

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "core/error.hpp"
#include "core/result.hpp"

namespace burhan {

using TypeId = uint64_t;
constexpr TypeId kInvalidTypeId = 0;

// Reflection value: the type-erased payload for properties and methods.
// Covers the engine's scalar/vector/string types without pulling in JSON
// or std::any (which would hide the type from the inspector).
using Vec3Value = std::array<double, 3>;
using ColorValue = std::array<double, 4>;

struct Value {
    std::variant<std::monostate, bool, int64_t, double, std::string, Vec3Value, ColorValue> data;

    bool isEmpty() const { return std::holds_alternative<std::monostate>(data); }
    bool isBool() const { return std::holds_alternative<bool>(data); }
    bool isInt() const { return std::holds_alternative<int64_t>(data); }
    bool isFloat() const { return std::holds_alternative<double>(data); }
    bool isString() const { return std::holds_alternative<std::string>(data); }
    bool isVec3() const { return std::holds_alternative<Vec3Value>(data); }
    bool isColor() const { return std::holds_alternative<ColorValue>(data); }

    bool asBool() const { return std::get<bool>(data); }
    int64_t asInt() const { return std::get<int64_t>(data); }
    double asFloat() const { return std::get<double>(data); }
    const std::string& asString() const { return std::get<std::string>(data); }
    const Vec3Value& asVec3() const { return std::get<Vec3Value>(data); }
    const ColorValue& asColor() const { return std::get<ColorValue>(data); }

    std::string typeName() const;
    std::string toString() const;
};

enum class PropertyType : int32_t {
    Unknown = 0,
    Bool = 1,
    Int = 2,
    Float = 3,
    Double = 4,
    String = 5,
    Vec3 = 6,
    Color = 7,
    Enum = 8,
    Object = 9,
    Custom = 10,
};

const char* propertyTypeName(PropertyType type);

// Bitmask flags (stored as int so metadata stays trivially copyable).
enum PropertyFlags : int {
    PropertyNone = 0,
    PropertyReadOnly = 1,
    PropertyTransient = 2,   // not serialized
    PropertyHidden = 4,      // not shown in inspector
    PropertySerialized = 8,  // included in serialization (default for most fields)
};

struct PropertyInfo {
    std::string name;
    TypeId typeId = kInvalidTypeId;  // registered type id, when the field type is registered
    PropertyType type = PropertyType::Unknown;
    std::string typeName;
    size_t offset = 0;  // byte offset within the owning type (standard-layout types)
    size_t size = 0;    // sizeof(field)
    int flags = PropertyNone;
    std::string category;
    std::string description;
    std::unordered_map<std::string, std::string> metadata;
    // Type-erased accessors. getter takes a const owning-object pointer;
    // setter takes a mutable one. Both return failure (never throw) on a
    // null object or a Value of the wrong kind.
    std::function<Value(const void*)> getter;
    std::function<Status(void*, const Value&)> setter;

    bool hasFlag(int flag) const { return (flags & flag) != 0; }
    bool hasMetadata(const std::string& key) const { return metadata.find(key) != metadata.end(); }
    std::string metadataValue(const std::string& key, const std::string& fallback = "") const {
        auto it = metadata.find(key);
        return it == metadata.end() ? fallback : it->second;
    }
};

struct MethodInfo {
    std::string name;
    std::string signature;  // human-readable, e.g. "setSpeed(float)"
    std::string description;
    std::function<Value(void*, const std::vector<Value>&)> invoker;
};

struct TypeInfo {
    TypeId id = kInvalidTypeId;
    std::string name;
    std::string category;
    std::string module;  // owning module, e.g. "scene", "physics" (see registerModule)
    std::string description;
    size_t size = 0;
    size_t alignment = 0;
    std::vector<TypeId> bases;  // direct base type ids
    std::vector<PropertyInfo> properties;
    std::vector<MethodInfo> methods;
    std::unordered_map<std::string, std::string> metadata;

    const PropertyInfo* findProperty(const std::string& name) const;
    const MethodInfo* findMethod(const std::string& name) const;
    bool hasMetadata(const std::string& key) const { return metadata.find(key) != metadata.end(); }
    std::string metadataValue(const std::string& key, const std::string& fallback = "") const {
        auto it = metadata.find(key);
        return it == metadata.end() ? fallback : it->second;
    }
};

class TypeRegistry {
public:
    TypeRegistry();
    ~TypeRegistry();

    TypeRegistry(const TypeRegistry&) = delete;
    TypeRegistry& operator=(const TypeRegistry&) = delete;

    // Non-owning: the reporter must outlive the registry.
    void setErrorReporter(ErrorReporter* reporter);
    // Reports through the same sink the registry uses. Lets module
    // registration code surface a ValidationError it detected itself
    // without reaching for the global Logger.
    void report(const Error& error) { reportError(error); }

    // Manual registration (no C++ type binding). Validates the info and
    // assigns an id when info.id == kInvalidTypeId.
    Result<TypeId> registerType(const TypeInfo& info);

    // C++-bound registration: records the type_index -> id mapping so
    // findByCppType<T>() works. Used by TypeBuilder.
    template <class T>
    Result<TypeId> registerCppType(const TypeInfo& info) {
        return registerTypeImpl(info, std::type_index(typeid(T)));
    }

    // Convenience: register a bare type with size/alignment filled in.
    template <class T>
    Result<TypeId> registerType(const std::string& name, const std::string& category = "",
                                const std::string& module = "") {
        TypeInfo info;
        info.name = name;
        info.category = category;
        info.module = module;
        info.size = sizeof(T);
        info.alignment = alignof(T);
        return registerCppType<T>(info);
    }

    // Module registration: runs fn(registry) and returns its result.
    // Types registered inside should be tagged with builder.module(name).
    // This is the seam the future module manager uses; the registry does
    // not track module load order or dependencies.
    Result<void> registerModule(const std::string& moduleName,
                                std::function<Result<void>(TypeRegistry&)> fn);

    const TypeInfo* findById(TypeId id) const;
    const TypeInfo* findByName(const std::string& name) const;

    template <class T>
    const TypeInfo* findByCppType() const {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        auto it = cppToId_.find(std::type_index(typeid(T)));
        if (it == cppToId_.end()) {
            return nullptr;
        }
        auto found = types_.find(it->second);
        return found == types_.end() ? nullptr : found->second.get();
    }

    // Transitive inheritance query. isDerivedFrom(x, x) is true.
    bool isDerivedFrom(TypeId derived, TypeId base) const;
    bool isDerivedFrom(const std::string& derived, const std::string& base) const;

    std::vector<TypeInfo> allTypes() const;
    std::vector<TypeInfo> typesInModule(const std::string& module) const;
    size_t typeCount() const;

    // Controlled lifetime: fails when another registered type lists this
    // id as a base (dependents must be unregistered first).
    bool unregisterType(TypeId id);
    // Shutdown: drops every type. Pointers returned earlier are invalid
    // after this call.
    void clear();

    std::string diagnostics() const;

    // Process-wide registry for engine-wide types. Instance registries
    // are preferred in tests; the global is for production registration.
    static TypeRegistry& global();

private:
    Result<TypeId> registerTypeImpl(const TypeInfo& info, const std::type_index& cppType);
    void reportError(const Error& error);

    // Recursive: error reporting happens while the lock is held.
    mutable std::recursive_mutex mutex_;
    // unique_ptr so TypeInfo has a stable address: lookup pointers stay
    // valid while the type is registered, even as other types register.
    std::unordered_map<TypeId, std::unique_ptr<TypeInfo>> types_;
    std::unordered_map<std::string, TypeId> nameToId_;
    std::unordered_map<std::type_index, TypeId> cppToId_;
    uint64_t nextId_ = 1;
    ErrorReporter* reporter_ = nullptr;
};

// ---------------------------------------------------------------------------
// Field <-> Value conversion (used by TypeBuilder; exposed for tests)
// ---------------------------------------------------------------------------

template <class F>
PropertyType propertyTypeOf() {
    using Decay = std::decay_t<F>;
    if constexpr (std::is_same_v<Decay, bool>) {
        return PropertyType::Bool;
    } else if constexpr (std::is_integral_v<Decay>) {
        return PropertyType::Int;
    } else if constexpr (std::is_floating_point_v<Decay>) {
        return PropertyType::Float;
    } else if constexpr (std::is_same_v<Decay, std::string>) {
        return PropertyType::String;
    } else if constexpr (std::is_same_v<Decay, glm::vec3>) {
        return PropertyType::Vec3;
    } else if constexpr (std::is_same_v<Decay, glm::vec4>) {
        return PropertyType::Color;
    } else if constexpr (std::is_enum_v<Decay>) {
        return PropertyType::Enum;
    } else {
        return PropertyType::Custom;
    }
}

template <class F>
std::string typeNameOf() {
    switch (propertyTypeOf<F>()) {
        case PropertyType::Bool: return "bool";
        case PropertyType::Int: return "int";
        case PropertyType::Float: return "float";
        case PropertyType::Double: return "double";
        case PropertyType::String: return "string";
        case PropertyType::Vec3: return "vec3";
        case PropertyType::Color: return "color";
        case PropertyType::Enum: return "enum";
        case PropertyType::Object: return "object";
        case PropertyType::Custom: return "custom";
        case PropertyType::Unknown: return "unknown";
    }
    return "unknown";
}

template <class F>
Value toValue(const F& field) {
    using Decay = std::decay_t<F>;
    Value value;
    if constexpr (std::is_same_v<Decay, bool>) {
        value.data = field;
    } else if constexpr (std::is_integral_v<Decay>) {
        value.data = static_cast<int64_t>(field);
    } else if constexpr (std::is_floating_point_v<Decay>) {
        value.data = static_cast<double>(field);
    } else if constexpr (std::is_same_v<Decay, std::string>) {
        value.data = field;
    } else if constexpr (std::is_same_v<Decay, glm::vec3>) {
        value.data = Vec3Value{static_cast<double>(field.x), static_cast<double>(field.y),
                               static_cast<double>(field.z)};
    } else if constexpr (std::is_same_v<Decay, glm::vec4>) {
        value.data = ColorValue{static_cast<double>(field.x), static_cast<double>(field.y),
                                static_cast<double>(field.z), static_cast<double>(field.w)};
    } else if constexpr (std::is_enum_v<Decay>) {
        value.data = static_cast<int64_t>(field);
    } else {
        value.data = std::monostate{};
    }
    return value;
}

template <class F>
Status fromValue(const Value& value, F& field) {
    using Decay = std::decay_t<F>;
    if constexpr (std::is_same_v<Decay, bool>) {
        if (!value.isBool()) return Status::failure("expected bool value");
        field = value.asBool();
    } else if constexpr (std::is_integral_v<Decay>) {
        if (!value.isInt()) return Status::failure("expected int value");
        field = static_cast<Decay>(value.asInt());
    } else if constexpr (std::is_floating_point_v<Decay>) {
        if (!value.isFloat()) return Status::failure("expected float value");
        field = static_cast<Decay>(value.asFloat());
    } else if constexpr (std::is_same_v<Decay, std::string>) {
        if (!value.isString()) return Status::failure("expected string value");
        field = value.asString();
    } else if constexpr (std::is_same_v<Decay, glm::vec3>) {
        if (!value.isVec3()) return Status::failure("expected vec3 value");
        const Vec3Value& v = value.asVec3();
        field = glm::vec3(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]));
    } else if constexpr (std::is_same_v<Decay, glm::vec4>) {
        if (!value.isColor()) return Status::failure("expected color value");
        const ColorValue& v = value.asColor();
        field = glm::vec4(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]),
                          static_cast<float>(v[3]));
    } else if constexpr (std::is_enum_v<Decay>) {
        if (!value.isInt()) return Status::failure("expected enum (int) value");
        field = static_cast<Decay>(value.asInt());
    } else {
        return Status::failure("unsupported field type for reflection assignment");
    }
    return Status::success();
}

// ---------------------------------------------------------------------------
// TypeBuilder<T> — fluent registration
//
//   registry.registerType<Transform>("Transform", "scene", "scene");
//   // or:
//   TypeBuilder<Transform> builder(registry, "Transform");
//   builder.category("scene").module("scene")
//          .property("position", &Transform::position)
//          .property("scale", &Transform::scale)
//          .metadata("editor", "transform")
//          .build();
//
// T must be standard-layout and default-constructible (all engine
// components are). build() validates and reports via Result.
// ---------------------------------------------------------------------------

template <class T>
class TypeBuilder {
public:
    TypeBuilder(TypeRegistry& registry, std::string name) : registry_(registry), info_() {
        info_.name = std::move(name);
        info_.size = sizeof(T);
        info_.alignment = alignof(T);
    }

    TypeBuilder& category(std::string category) {
        info_.category = std::move(category);
        return *this;
    }
    TypeBuilder& module(std::string module) {
        info_.module = std::move(module);
        return *this;
    }
    TypeBuilder& description(std::string description) {
        info_.description = std::move(description);
        return *this;
    }
    TypeBuilder& metadata(std::string key, std::string value) {
        info_.metadata[std::move(key)] = std::move(value);
        return *this;
    }

    // Base by id (for manually-registered bases).
    TypeBuilder& base(TypeId baseId) {
        info_.bases.push_back(baseId);
        return *this;
    }
    // Base by C++ type: looked up in the registry at build() time, so the
    // base must already be registered.
    template <class B>
    TypeBuilder& base() {
        const TypeInfo* baseInfo = registry_.findByCppType<B>();
        if (baseInfo != nullptr) {
            info_.bases.push_back(baseInfo->id);
        } else {
            // Record a sentinel; build() turns it into a DependencyError
            // with the type name instead of silently dropping the base.
            missingBase_ = typeid(B).name();
        }
        return *this;
    }

    template <class F>
    TypeBuilder& property(const std::string& name, F T::* field, int flags = PropertyNone,
                          std::string category = "", std::string description = "") {
        PropertyInfo property;
        property.name = name;
        property.type = propertyTypeOf<F>();
        property.typeName = typeNameOf<F>();
        property.size = sizeof(F);
        property.flags = flags;
        property.category = std::move(category);
        property.description = std::move(description);
        // Offset within a default-constructed instance. T is required to
        // be standard-layout and default-constructible (see class docs).
        T probe{};
        property.offset = static_cast<size_t>(reinterpret_cast<const char*>(&(probe.*field)) -
                                              reinterpret_cast<const char*>(&probe));
        property.getter = [field](const void* object) -> Value {
            if (object == nullptr) {
                return Value{};
            }
            return toValue(static_cast<const T*>(object)->*field);
        };
        property.setter = [field, name](void* object, const Value& value) -> Status {
            if (object == nullptr) {
                return Status::failure("null object for property '" + name + "'");
            }
            return fromValue(value, static_cast<T*>(object)->*field);
        };
        info_.properties.push_back(std::move(property));
        return *this;
    }

    TypeBuilder& propertyMetadata(const std::string& propertyName, std::string key, std::string value) {
        for (auto& property : info_.properties) {
            if (property.name == propertyName) {
                property.metadata[std::move(key)] = std::move(value);
                break;
            }
        }
        return *this;
    }

    TypeBuilder& method(MethodInfo method) {
        info_.methods.push_back(std::move(method));
        return *this;
    }

    Result<TypeId> build() {
        if (!missingBase_.empty()) {
            Error error = BURHAN_MAKE_ERROR(ErrorCode::DependencyError, ErrorCategory::Reflection,
                                            Severity::Error,
                                            "base type '" + missingBase_ + "' is not registered", "reflect");
            return Result<TypeId>::failure(error);
        }
        return registry_.registerCppType<T>(info_);
    }

private:
    TypeRegistry& registry_;
    TypeInfo info_;
    std::string missingBase_;
};

}  // namespace burhan
