// Runtime Reflection and Type Registry for BURHAN Engine.
//
// Provides portable, RTTI-free C++20 runtime type identification, inheritance
// inspection, property/method metadata, attributes/annotations, validation,
// safe typed object views, and JSON schema/instance serialization.
//
// Design rules:
//   * No dependency on std::type_info mangling: canonical names + 64-bit FNV-1a
//     TypeIds are deterministic across compilers, ABIs, and runs.
//   * Thread-safe reads via std::shared_mutex; lookup returns immutable shared
//     TypeInfo snapshots so pointers never dangle across concurrent mutations.
//   * No raw void* deletion or unsafe offsetof on non-standard-layout types:
//     member access uses typed C++ member-pointer lambdas, and owning instances
//     use RAII ReflectedObject handles.
//   * Explicit module registration order & conflict detection, compatible with
//     dependency-aware engine module initialization.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "core/error.hpp"
#include "core/json.hpp"
#include "core/result.hpp"

namespace burhan::reflect {

using TypeId = uint64_t;
inline constexpr TypeId kInvalidTypeId = 0;

// Deterministic 64-bit FNV-1a hash of a canonical qualified type name.
// Never returns kInvalidTypeId (0).
constexpr TypeId hashTypeName(std::string_view name) noexcept {
    uint64_t hash = 14695981039346656037ull;
    for (const unsigned char ch : name) {
        hash ^= static_cast<uint64_t>(ch);
        hash *= 1099511628211ull;
    }
    return hash == kInvalidTypeId ? 1ull : hash;
}

// Primary template for compile-time type identification.
// Specialize via BURHAN_REFLECT_TYPE(CppType, "namespace::TypeName").
template <typename T>
struct TypeTraits {
    static constexpr bool isSpecialized = false;
    static constexpr std::string_view name() noexcept { return {}; }
    static constexpr TypeId id() noexcept { return kInvalidTypeId; }
};

template <typename T>
constexpr bool hasTypeTraits() noexcept {
    return TypeTraits<std::remove_cvref_t<T>>::isSpecialized;
}

template <typename T>
constexpr std::string_view typeNameOf() noexcept {
    using CleanT = std::remove_cvref_t<T>;
    static_assert(TypeTraits<CleanT>::isSpecialized,
                  "TypeTraits<T> must be specialized with BURHAN_REFLECT_TYPE before use");
    return TypeTraits<CleanT>::name();
}

template <typename T>
constexpr TypeId typeIdOf() noexcept {
    using CleanT = std::remove_cvref_t<T>;
    static_assert(TypeTraits<CleanT>::isSpecialized,
                  "TypeTraits<T> must be specialized with BURHAN_REFLECT_TYPE before use");
    return TypeTraits<CleanT>::id();
}

enum class TypeKind : uint8_t {
    Primitive = 0,
    Struct = 1,
    Class = 2,
    Enum = 3,
    Component = 4,
    Config = 5,
    Event = 6,
};

const char* typeKindName(TypeKind kind) noexcept;

enum class PropertyFlags : uint32_t {
    None = 0,
    ReadOnly = 1u << 0,
    Transient = 1u << 1,
    Hidden = 1u << 2,
    Serializable = 1u << 3,
    EditorVisible = 1u << 4,
    AiInspectable = 1u << 5,
    Advanced = 1u << 6,
    Deprecated = 1u << 7,
    StartupOnly = 1u << 8,
};

inline constexpr PropertyFlags operator|(PropertyFlags a, PropertyFlags b) noexcept {
    return static_cast<PropertyFlags>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}
inline constexpr PropertyFlags operator&(PropertyFlags a, PropertyFlags b) noexcept {
    return static_cast<PropertyFlags>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}
inline constexpr bool hasFlag(PropertyFlags mask, PropertyFlags flag) noexcept {
    return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(flag)) != 0;
}

struct Attribute {
    std::string key;
    std::string value;
};

// Lightweight tagged value used for property reading/writing, defaults, and method invocation.
class PropertyValue {
public:
    using Storage = std::variant<std::monostate, bool, int64_t, uint64_t, double, std::string,
                                 glm::vec2, glm::vec3, glm::vec4, glm::quat>;

    PropertyValue() = default;
    PropertyValue(bool v) : storage_(v) {}
    PropertyValue(int32_t v) : storage_(static_cast<int64_t>(v)) {}
    PropertyValue(uint32_t v) : storage_(static_cast<uint64_t>(v)) {}
    PropertyValue(int64_t v) : storage_(v) {}
    PropertyValue(uint64_t v) : storage_(v) {}
    PropertyValue(float v) : storage_(static_cast<double>(v)) {}
    PropertyValue(double v) : storage_(v) {}
    PropertyValue(const char* v) : storage_(std::string(v ? v : "")) {}
    PropertyValue(std::string v) : storage_(std::move(v)) {}
    PropertyValue(const glm::vec2& v) : storage_(v) {}
    PropertyValue(const glm::vec3& v) : storage_(v) {}
    PropertyValue(const glm::vec4& v) : storage_(v) {}
    PropertyValue(const glm::quat& v) : storage_(v) {}

    bool isNull() const noexcept { return std::holds_alternative<std::monostate>(storage_); }
    bool isBool() const noexcept { return std::holds_alternative<bool>(storage_); }
    bool isInt() const noexcept { return std::holds_alternative<int64_t>(storage_); }
    bool isUInt() const noexcept { return std::holds_alternative<uint64_t>(storage_); }
    bool isFloat() const noexcept { return std::holds_alternative<double>(storage_); }
    bool isNumeric() const noexcept { return isInt() || isUInt() || isFloat(); }
    bool isString() const noexcept { return std::holds_alternative<std::string>(storage_); }
    bool isVec2() const noexcept { return std::holds_alternative<glm::vec2>(storage_); }
    bool isVec3() const noexcept { return std::holds_alternative<glm::vec3>(storage_); }
    bool isVec4() const noexcept { return std::holds_alternative<glm::vec4>(storage_); }
    bool isQuat() const noexcept { return std::holds_alternative<glm::quat>(storage_); }

    Expected<bool> asBool() const;
    Expected<int64_t> asInt() const;
    Expected<uint64_t> asUInt() const;
    Expected<double> asDouble() const;
    Expected<std::string> asString() const;
    Expected<glm::vec2> asVec2() const;
    Expected<glm::vec3> asVec3() const;
    Expected<glm::vec4> asVec4() const;
    Expected<glm::quat> asQuat() const;

    Json toJson() const;
    static Expected<PropertyValue> fromJsonForType(TypeId typeId, const Json& json);

    const Storage& raw() const noexcept { return storage_; }
    bool operator==(const PropertyValue& other) const noexcept;

private:
    Storage storage_{};
};

struct PropertyConstraints {
    bool hasMin = false;
    double minValue = 0.0;
    bool hasMax = false;
    double maxValue = 0.0;
    double step = 0.0;
    bool nonEmpty = false;
    size_t maxLength = 0;
    bool requireFinite = true;

    Status validateDefinition() const;
    Status validateValue(const PropertyValue& value) const;
};

class TypeRegistry;

// Non-owning typed view to an existing object. Must not outlive the referenced object.
struct ReflectedRef {
    void* data = nullptr;
    TypeId typeId = kInvalidTypeId;

    bool valid() const noexcept { return data != nullptr && typeId != kInvalidTypeId; }
    explicit operator bool() const noexcept { return valid(); }

    template <typename T>
    static ReflectedRef from(T& obj) noexcept {
        return ReflectedRef{static_cast<void*>(std::addressof(obj)), typeIdOf<T>()};
    }

    template <typename T>
    T* as(const TypeRegistry& registry) const;
};

struct ConstReflectedRef {
    const void* data = nullptr;
    TypeId typeId = kInvalidTypeId;

    ConstReflectedRef() = default;
    ConstReflectedRef(const void* ptr, TypeId id) : data(ptr), typeId(id) {}
    ConstReflectedRef(ReflectedRef ref) : data(ref.data), typeId(ref.typeId) {}

    bool valid() const noexcept { return data != nullptr && typeId != kInvalidTypeId; }
    explicit operator bool() const noexcept { return valid(); }

    template <typename T>
    static ConstReflectedRef from(const T& obj) noexcept {
        return ConstReflectedRef{static_cast<const void*>(std::addressof(obj)), typeIdOf<T>()};
    }

    template <typename T>
    const T* as(const TypeRegistry& registry) const;
};

// Owning RAII handle for dynamically instantiated reflected objects.
class ReflectedObject {
public:
    ReflectedObject() = default;
    ReflectedObject(TypeId typeId, std::shared_ptr<void> storage)
        : typeId_(typeId), storage_(std::move(storage)) {}

    bool valid() const noexcept { return storage_ != nullptr && typeId_ != kInvalidTypeId; }
    explicit operator bool() const noexcept { return valid(); }
    TypeId typeId() const noexcept { return typeId_; }

    ReflectedRef ref() noexcept { return ReflectedRef{storage_.get(), typeId_}; }
    ConstReflectedRef cref() const noexcept { return ConstReflectedRef{storage_.get(), typeId_}; }

    template <typename T>
    T* as(const TypeRegistry& registry) {
        return ref().as<T>(registry);
    }
    template <typename T>
    const T* as(const TypeRegistry& registry) const {
        return cref().as<T>(registry);
    }

private:
    TypeId typeId_ = kInvalidTypeId;
    std::shared_ptr<void> storage_;
};

struct EnumValueInfo {
    std::string name;
    std::string displayName;
    int64_t value = 0;
    std::string description;
};

struct PropertyInfo {
    std::string name;
    std::string displayName;
    std::string category;
    std::string description;
    TypeId typeId = kInvalidTypeId;
    TypeId ownerTypeId = kInvalidTypeId;
    size_t offset = 0;  // Informational only; never used for pointer arithmetic on non-PODs.
    PropertyFlags flags = PropertyFlags::Serializable | PropertyFlags::EditorVisible;
    PropertyConstraints constraints;
    std::vector<Attribute> attributes;

    std::function<Expected<PropertyValue>(ConstReflectedRef)> getter;
    std::function<Status(ReflectedRef, const PropertyValue&)> setter;
    std::function<Expected<Json>(ConstReflectedRef)> toJson;
    std::function<Status(ReflectedRef, const Json&)> fromJson;

    std::optional<std::string_view> findAttribute(std::string_view key) const;
    bool hasAttribute(std::string_view key) const;
};

struct ParameterInfo {
    std::string name;
    TypeId typeId = kInvalidTypeId;
    std::string description;
    bool optional = false;
    PropertyValue defaultValue;
};

struct MethodInfo {
    std::string name;
    std::string displayName;
    std::string category;
    std::string description;
    TypeId returnType = kInvalidTypeId;
    TypeId ownerTypeId = kInvalidTypeId;
    std::vector<ParameterInfo> parameters;
    bool isConst = false;
    bool isStatic = false;
    std::vector<Attribute> attributes;

    std::function<Expected<PropertyValue>(ReflectedRef, std::span<const PropertyValue>)> invoke;

    std::optional<std::string_view> findAttribute(std::string_view key) const;
};

struct BaseRelation {
    TypeId baseId = kInvalidTypeId;
    // Adjusts a derived pointer to the base subobject pointer (handles multiple inheritance safely).
    std::function<void*(void*)> upcast;
    std::function<const void*(const void*)> constUpcast;
};

struct TypeInfo {
    TypeId id = kInvalidTypeId;
    std::string name;
    std::string displayName;
    std::string category;
    std::string moduleName = "core";
    std::string description;
    TypeKind kind = TypeKind::Struct;
    size_t size = 0;
    size_t alignment = 0;
    bool isAbstract = false;
    bool isPod = false;
    bool constructible = false;
    bool copyable = false;
    uint64_t registrationOrder = 0;

    std::vector<BaseRelation> baseTypes;
    std::vector<EnumValueInfo> enumValues;
    std::vector<PropertyInfo> properties;
    std::vector<MethodInfo> methods;
    std::vector<Attribute> attributes;

    std::function<Expected<ReflectedObject>()> createObject;
    std::function<Expected<Json>(ConstReflectedRef)> serializeJson;
    std::function<Status(ReflectedRef, const Json&)> deserializeJson;

    const PropertyInfo* findOwnProperty(std::string_view propName) const;
    const MethodInfo* findOwnMethod(std::string_view methodName) const;
    const EnumValueInfo* findEnumByName(std::string_view enumName) const;
    const EnumValueInfo* findEnumByValue(int64_t value) const;
    std::optional<std::string_view> findAttribute(std::string_view key) const;
    bool hasAttribute(std::string_view key) const;
};

// Descriptor helper used with TypeBuilder::property().
struct PropertyDesc {
    std::string displayName;
    std::string category;
    std::string description;
    PropertyFlags flags = PropertyFlags::Serializable | PropertyFlags::EditorVisible;
    PropertyConstraints constraints;
    std::vector<Attribute> attributes;
};

namespace detail {

template <typename MemberT>
Expected<PropertyValue> memberToPropertyValue(const MemberT& value) {
    if constexpr (std::is_enum_v<MemberT>) {
        return PropertyValue(static_cast<int64_t>(value));
    } else if constexpr (std::is_same_v<MemberT, bool>) {
        return PropertyValue(value);
    } else if constexpr (std::is_same_v<MemberT, int32_t> || std::is_same_v<MemberT, int64_t>) {
        return PropertyValue(static_cast<int64_t>(value));
    } else if constexpr (std::is_same_v<MemberT, uint32_t> || std::is_same_v<MemberT, uint64_t>) {
        return PropertyValue(static_cast<uint64_t>(value));
    } else if constexpr (std::is_same_v<MemberT, float> || std::is_same_v<MemberT, double>) {
        return PropertyValue(static_cast<double>(value));
    } else if constexpr (std::is_same_v<MemberT, std::string> ||
                         std::is_same_v<MemberT, glm::vec2> ||
                         std::is_same_v<MemberT, glm::vec3> ||
                         std::is_same_v<MemberT, glm::vec4> ||
                         std::is_same_v<MemberT, glm::quat>) {
        return PropertyValue(value);
    } else {
        return Expected<PropertyValue>::failure("property type is not directly convertible to PropertyValue");
    }
}

template <typename MemberT>
Status propertyValueToMember(const PropertyValue& pv, MemberT* out) {
    if (out == nullptr) {
        return Status::failure("null output pointer");
    }
    if constexpr (std::is_enum_v<MemberT>) {
        auto r = pv.asInt();
        if (!r) return r.status();
        *out = static_cast<MemberT>(*r);
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, bool>) {
        auto r = pv.asBool();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, int32_t>) {
        auto r = pv.asInt();
        if (!r) return r.status();
        *out = static_cast<int32_t>(*r);
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, int64_t>) {
        auto r = pv.asInt();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, uint32_t>) {
        auto r = pv.asUInt();
        if (!r) return r.status();
        *out = static_cast<uint32_t>(*r);
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, uint64_t>) {
        auto r = pv.asUInt();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, float>) {
        auto r = pv.asDouble();
        if (!r) return r.status();
        *out = static_cast<float>(*r);
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, double>) {
        auto r = pv.asDouble();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, std::string>) {
        auto r = pv.asString();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, glm::vec2>) {
        auto r = pv.asVec2();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, glm::vec3>) {
        auto r = pv.asVec3();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, glm::vec4>) {
        auto r = pv.asVec4();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else if constexpr (std::is_same_v<MemberT, glm::quat>) {
        auto r = pv.asQuat();
        if (!r) return r.status();
        *out = *r;
        return Status::success();
    } else {
        return Status::failure("property type cannot be assigned from PropertyValue");
    }
}

template <typename MemberT>
Expected<Json> memberToJson(const MemberT& value) {
    if constexpr (std::is_enum_v<MemberT>) {
        return Json(static_cast<int64_t>(value));
    } else if constexpr (std::is_same_v<MemberT, bool> || std::is_same_v<MemberT, int32_t> ||
                         std::is_same_v<MemberT, int64_t> || std::is_same_v<MemberT, uint32_t> ||
                         std::is_same_v<MemberT, uint64_t> || std::is_same_v<MemberT, float> ||
                         std::is_same_v<MemberT, double> || std::is_same_v<MemberT, std::string>) {
        return Json(value);
    } else if constexpr (std::is_same_v<MemberT, glm::vec2>) {
        return Json::array({value.x, value.y});
    } else if constexpr (std::is_same_v<MemberT, glm::vec3>) {
        return Json::array({value.x, value.y, value.z});
    } else if constexpr (std::is_same_v<MemberT, glm::vec4>) {
        return Json::array({value.x, value.y, value.z, value.w});
    } else if constexpr (std::is_same_v<MemberT, glm::quat>) {
        return Json::array({value.w, value.x, value.y, value.z});
    } else {
        return Expected<Json>::failure("no default JSON serializer for property type");
    }
}

template <typename MemberT>
Status jsonToMember(const Json& j, MemberT* out) {
    if (out == nullptr) {
        return Status::failure("null output pointer");
    }
    auto pv = PropertyValue::fromJsonForType(typeIdOf<MemberT>(), j);
    if (!pv) {
        return pv.status();
    }
    return propertyValueToMember(*pv, out);
}

}  // namespace detail

class TypeRegistry {
public:
    TypeRegistry() = default;
    ~TypeRegistry() = default;
    TypeRegistry(const TypeRegistry&) = delete;
    TypeRegistry& operator=(const TypeRegistry&) = delete;

    // Engine-wide default registry. Standalone registries may also be constructed for tests.
    static TypeRegistry& instance();
    static TypeRegistry& global() { return instance(); }

    // Optional structured error reporting sink (non-owning; must outlive registry).
    void setErrorReporter(ErrorReporter* reporter);
    void report(const Error& error) const;

    // Registers a validated type definition. Fails on empty names, duplicate names/ids,
    // hash collisions, invalid constraints, self/cyclic inheritance, or duplicate members.
    Expected<TypeId> registerType(TypeInfo info);

    // Removes a type. Fails if any currently registered type still lists it as a base.
    Status unregisterType(TypeId id);

    // Explicit module registration hook with order tracking and duplicate-module rejection.
    Status registerModule(std::string_view moduleName,
                          const std::function<Status(TypeRegistry&)>& registrar);
    // Removes all types associated with `moduleName` (derived types removed cleanly in reverse order).
    size_t unregisterModule(std::string_view moduleName);
    bool isModuleRegistered(std::string_view moduleName) const;
    std::vector<std::string> registeredModules() const;

    bool hasType(TypeId id) const;
    bool hasType(std::string_view name) const;
    std::shared_ptr<const TypeInfo> findType(TypeId id) const;
    std::shared_ptr<const TypeInfo> findType(std::string_view name) const;
    TypeId resolveId(std::string_view name) const;

    std::vector<std::shared_ptr<const TypeInfo>> allTypes() const;
    std::vector<std::shared_ptr<const TypeInfo>> typesInCategory(std::string_view category) const;
    std::vector<std::shared_ptr<const TypeInfo>> typesInModule(std::string_view moduleName) const;
    size_t typeCount() const;

    // Inheritance inspection and safe pointer casting.
    bool isDerivedFrom(TypeId derived, TypeId base) const;
    bool isDerivedFrom(std::string_view derivedName, std::string_view baseName) const;
    template <typename Derived, typename Base>
    bool isDerivedFrom() const {
        return isDerivedFrom(typeIdOf<Derived>(), typeIdOf<Base>());
    }
    std::vector<TypeId> derivedTypes(TypeId base, bool recursive = true) const;

    void* castUp(void* ptr, TypeId fromType, TypeId toBaseType) const;
    const void* castUp(const void* ptr, TypeId fromType, TypeId toBaseType) const;

    // Inherited + own property/method queries (base properties appear before derived).
    std::vector<PropertyInfo> allProperties(TypeId id, bool includeInherited = true) const;
    std::optional<PropertyInfo> findProperty(TypeId id, std::string_view name,
                                             bool includeInherited = true) const;
    std::vector<MethodInfo> allMethods(TypeId id, bool includeInherited = true) const;
    std::optional<MethodInfo> findMethod(TypeId id, std::string_view name,
                                         bool includeInherited = true) const;

    // Safe instance creation, property access, method invocation, and JSON conversion.
    Expected<ReflectedObject> createInstance(TypeId id) const;
    Expected<ReflectedObject> createInstance(std::string_view name) const;

    Expected<PropertyValue> getProperty(ConstReflectedRef instance, std::string_view name) const;
    Status setProperty(ReflectedRef instance, std::string_view name, const PropertyValue& value) const;
    Expected<PropertyValue> invokeMethod(ReflectedRef instance, std::string_view name,
                                         std::span<const PropertyValue> args = {}) const;

    Expected<Json> serializeToJson(ConstReflectedRef instance) const;
    Status deserializeFromJson(ReflectedRef instance, const Json& json) const;
    Expected<Json> toSchemaJson(TypeId id) const;

    // Verifies that all registered base types and property/method parameter types exist and no cycles exist.
    Status validateRegistry() const;
    std::string diagnostics() const;

    void clear();

private:
    void reportFailure(ErrorCode code, std::string message) const;
    bool isDerivedFromLocked(TypeId derived, TypeId base) const;
    const void* castUpLocked(const void* ptr, TypeId fromType, TypeId toBaseType) const;

    mutable std::shared_mutex mutex_;
    std::unordered_map<TypeId, std::shared_ptr<const TypeInfo>> types_;
    std::unordered_map<std::string, TypeId> nameIndex_;
    std::vector<std::string> moduleOrder_;
    uint64_t nextOrder_ = 1;
    ErrorReporter* reporter_ = nullptr;
};

template <typename T>
T* ReflectedRef::as(const TypeRegistry& registry) const {
    if (!valid()) {
        return nullptr;
    }
    void* adjusted = registry.castUp(data, typeId, typeIdOf<T>());
    return static_cast<T*>(adjusted);
}

template <typename T>
const T* ConstReflectedRef::as(const TypeRegistry& registry) const {
    if (!valid()) {
        return nullptr;
    }
    const void* adjusted = registry.castUp(data, typeId, typeIdOf<T>());
    return static_cast<const T*>(adjusted);
}

// Fluent C++20 type builder.
template <typename T>
class TypeBuilder {
public:
    explicit TypeBuilder(std::string canonicalName = std::string(typeNameOf<T>())) {
        info_.name = std::move(canonicalName);
        info_.id = hashTypeName(info_.name);
        info_.displayName = info_.name;
        info_.size = sizeof(T);
        info_.alignment = alignof(T);
        info_.isAbstract = std::is_abstract_v<T>;
        info_.isPod = std::is_trivially_copyable_v<T> && std::is_standard_layout_v<T>;
        info_.constructible = std::is_default_constructible_v<T> && !std::is_abstract_v<T>;
        info_.copyable = std::is_copy_constructible_v<T>;
        if constexpr (std::is_enum_v<T>) {
            info_.kind = TypeKind::Enum;
        }
        if constexpr (std::is_default_constructible_v<T> && !std::is_abstract_v<T>) {
            const TypeId tid = info_.id;
            info_.createObject = [tid]() -> Expected<ReflectedObject> {
                return ReflectedObject(tid, std::make_shared<T>());
            };
        }
    }

    TypeBuilder& displayName(std::string name) {
        info_.displayName = std::move(name);
        return *this;
    }
    TypeBuilder& category(std::string cat) {
        info_.category = std::move(cat);
        return *this;
    }
    TypeBuilder& module(std::string mod) {
        info_.moduleName = std::move(mod);
        return *this;
    }
    TypeBuilder& description(std::string desc) {
        info_.description = std::move(desc);
        return *this;
    }
    TypeBuilder& kind(TypeKind k) {
        info_.kind = k;
        return *this;
    }
    TypeBuilder& attribute(std::string key, std::string value) {
        info_.attributes.push_back(Attribute{std::move(key), std::move(value)});
        return *this;
    }

    template <typename Base>
    TypeBuilder& base() {
        static_assert(std::is_base_of_v<Base, T>, "Base must be a C++ base class of T");
        BaseRelation rel;
        rel.baseId = typeIdOf<Base>();
        rel.upcast = [](void* ptr) -> void* {
            return static_cast<void*>(static_cast<Base*>(static_cast<T*>(ptr)));
        };
        rel.constUpcast = [](const void* ptr) -> const void* {
            return static_cast<const void*>(static_cast<const Base*>(static_cast<const T*>(ptr)));
        };
        info_.baseTypes.push_back(std::move(rel));
        return *this;
    }

    TypeBuilder& enumValue(std::string name, T value, std::string display = {},
                           std::string desc = {}) {
        static_assert(std::is_enum_v<T>, "enumValue() requires an enum type");
        EnumValueInfo entry;
        entry.name = std::move(name);
        entry.displayName = display.empty() ? entry.name : std::move(display);
        entry.value = static_cast<int64_t>(value);
        entry.description = std::move(desc);
        info_.enumValues.push_back(std::move(entry));
        return *this;
    }

    template <typename MemberT, typename OwnerT = T>
        requires std::is_class_v<T> && std::is_base_of_v<OwnerT, T>
    TypeBuilder& property(std::string name, MemberT OwnerT::*memberPtr, PropertyDesc desc = {}) {
        static_assert(hasTypeTraits<MemberT>(),
                      "Member type must be registered with BURHAN_REFLECT_TYPE");
        PropertyInfo prop;
        prop.name = std::move(name);
        prop.displayName = desc.displayName.empty() ? prop.name : std::move(desc.displayName);
        prop.category = std::move(desc.category);
        prop.description = std::move(desc.description);
        prop.typeId = typeIdOf<MemberT>();
        prop.flags = desc.flags;
        prop.constraints = desc.constraints;
        prop.attributes = std::move(desc.attributes);

        const PropertyConstraints constraintsCopy = prop.constraints;
        const PropertyFlags flagsCopy = prop.flags;
        const std::string propNameCopy = prop.name;
        const TypeId ownerId = info_.id;

        prop.getter = [memberPtr, ownerId](ConstReflectedRef ref) -> Expected<PropertyValue> {
            if (!ref.valid() || ref.typeId != ownerId) {
                return Expected<PropertyValue>::failure("invalid or mismatched instance for property getter");
            }
            const T* obj = static_cast<const T*>(ref.data);
            return detail::memberToPropertyValue(obj->*memberPtr);
        };
        prop.setter = [memberPtr, ownerId, constraintsCopy, flagsCopy, propNameCopy](
                          ReflectedRef ref, const PropertyValue& val) -> Status {
            if (!ref.valid() || ref.typeId != ownerId) {
                return Status::failure("invalid or mismatched instance for property setter");
            }
            if (hasFlag(flagsCopy, PropertyFlags::ReadOnly)) {
                return Status::failure("property '" + propNameCopy + "' is read-only");
            }
            const Status check = constraintsCopy.validateValue(val);
            if (!check) {
                return Status::failure("property '" + propNameCopy + "': " + check.error);
            }
            T* obj = static_cast<T*>(ref.data);
            return detail::propertyValueToMember(val, &(obj->*memberPtr));
        };
        prop.toJson = [memberPtr, ownerId](ConstReflectedRef ref) -> Expected<Json> {
            if (!ref.valid() || ref.typeId != ownerId) {
                return Expected<Json>::failure("invalid instance for JSON serialization");
            }
            const T* obj = static_cast<const T*>(ref.data);
            return detail::memberToJson(obj->*memberPtr);
        };
        prop.fromJson = [memberPtr, ownerId, constraintsCopy, flagsCopy, propNameCopy](
                            ReflectedRef ref, const Json& j) -> Status {
            if (!ref.valid() || ref.typeId != ownerId) {
                return Status::failure("invalid instance for JSON deserialization");
            }
            if (hasFlag(flagsCopy, PropertyFlags::ReadOnly)) {
                return Status::failure("property '" + propNameCopy + "' is read-only");
            }
            auto pv = PropertyValue::fromJsonForType(typeIdOf<MemberT>(), j);
            if (!pv) {
                return Status::failure("property '" + propNameCopy + "': " + pv.error());
            }
            const Status check = constraintsCopy.validateValue(*pv);
            if (!check) {
                return Status::failure("property '" + propNameCopy + "': " + check.error);
            }
            T* obj = static_cast<T*>(ref.data);
            return detail::propertyValueToMember(*pv, &(obj->*memberPtr));
        };

        info_.properties.push_back(std::move(prop));
        return *this;
    }

    TypeBuilder& customProperty(PropertyInfo prop) {
        info_.properties.push_back(std::move(prop));
        return *this;
    }

    TypeBuilder& method(MethodInfo info) {
        info_.methods.push_back(std::move(info));
        return *this;
    }

    TypeBuilder& jsonSerializer(std::function<Expected<Json>(ConstReflectedRef)> toJsonFn,
                                std::function<Status(ReflectedRef, const Json&)> fromJsonFn) {
        info_.serializeJson = std::move(toJsonFn);
        info_.deserializeJson = std::move(fromJsonFn);
        return *this;
    }

    TypeInfo build() { return std::move(info_); }
    Expected<TypeId> registerInto(TypeRegistry& registry) {
        return registry.registerType(std::move(info_));
    }

private:
    TypeInfo info_;
};

// Registers built-in C++ primitives and GLM vector/quaternion types under module "core".
Status registerCoreReflectionTypes(TypeRegistry& registry);

}  // namespace burhan::reflect

#define BURHAN_REFLECT_TYPE(CppType, CanonicalName)                                   \
    namespace burhan::reflect {                                                       \
    template <>                                                                       \
    struct TypeTraits<CppType> {                                                      \
        static constexpr bool isSpecialized = true;                                   \
        static constexpr std::string_view name() noexcept { return CanonicalName; }   \
        static constexpr TypeId id() noexcept { return hashTypeName(CanonicalName); } \
    };                                                                                \
    }                                                                                 \
    static_assert(true)

// Built-in specializations for primitive and math value types.
BURHAN_REFLECT_TYPE(bool, "bool");
BURHAN_REFLECT_TYPE(int32_t, "int32");
BURHAN_REFLECT_TYPE(uint32_t, "uint32");
BURHAN_REFLECT_TYPE(int64_t, "int64");
BURHAN_REFLECT_TYPE(uint64_t, "uint64");
BURHAN_REFLECT_TYPE(float, "float");
BURHAN_REFLECT_TYPE(double, "double");
BURHAN_REFLECT_TYPE(std::string, "string");
BURHAN_REFLECT_TYPE(glm::vec2, "glm::vec2");
BURHAN_REFLECT_TYPE(glm::vec3, "glm::vec3");
BURHAN_REFLECT_TYPE(glm::vec4, "glm::vec4");
BURHAN_REFLECT_TYPE(glm::quat, "glm::quat");
