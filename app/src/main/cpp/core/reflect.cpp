#include "core/reflect.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <mutex>
#include <queue>
#include <sstream>
#include <unordered_set>

#include "core/log.hpp"

namespace burhan::reflect {
namespace {

constexpr const char* kTag = "Reflect";

bool isValidIdentifierName(std::string_view name) {
    if (name.empty()) {
        return false;
    }
    if (std::isspace(static_cast<unsigned char>(name.front())) ||
        std::isspace(static_cast<unsigned char>(name.back()))) {
        return false;
    }
    for (const unsigned char ch : name) {
        if (ch < 0x20 || ch == 0x7f) {
            return false;
        }
    }
    return true;
}

bool isPowerOfTwoOrZero(size_t value) {
    return value == 0 || (value & (value - 1)) == 0;
}

bool vec2Finite(const glm::vec2& v) { return std::isfinite(v.x) && std::isfinite(v.y); }
bool vec3Finite(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
bool vec4Finite(const glm::vec4& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
}
bool quatFinite(const glm::quat& q) {
    return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z);
}

}  // namespace

const char* typeKindName(TypeKind kind) noexcept {
    switch (kind) {
        case TypeKind::Primitive: return "primitive";
        case TypeKind::Struct: return "struct";
        case TypeKind::Class: return "class";
        case TypeKind::Enum: return "enum";
        case TypeKind::Component: return "component";
        case TypeKind::Config: return "config";
        case TypeKind::Event: return "event";
    }
    return "unknown";
}

// -----------------------------------------------------------------------------
// PropertyValue
// -----------------------------------------------------------------------------

Expected<bool> PropertyValue::asBool() const {
    if (const auto* v = std::get_if<bool>(&storage_)) {
        return *v;
    }
    return Expected<bool>::failure("property value is not a bool");
}

Expected<int64_t> PropertyValue::asInt() const {
    if (const auto* v = std::get_if<int64_t>(&storage_)) {
        return *v;
    }
    if (const auto* u = std::get_if<uint64_t>(&storage_)) {
        if (*u <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return static_cast<int64_t>(*u);
        }
        return Expected<int64_t>::failure("uint64 value overflows int64");
    }
    return Expected<int64_t>::failure("property value is not an integer");
}

Expected<uint64_t> PropertyValue::asUInt() const {
    if (const auto* v = std::get_if<uint64_t>(&storage_)) {
        return *v;
    }
    if (const auto* s = std::get_if<int64_t>(&storage_)) {
        if (*s >= 0) {
            return static_cast<uint64_t>(*s);
        }
        return Expected<uint64_t>::failure("negative integer cannot convert to unsigned");
    }
    return Expected<uint64_t>::failure("property value is not an unsigned integer");
}

Expected<double> PropertyValue::asDouble() const {
    if (const auto* v = std::get_if<double>(&storage_)) {
        return *v;
    }
    if (const auto* s = std::get_if<int64_t>(&storage_)) {
        return static_cast<double>(*s);
    }
    if (const auto* u = std::get_if<uint64_t>(&storage_)) {
        return static_cast<double>(*u);
    }
    return Expected<double>::failure("property value is not numeric");
}

Expected<std::string> PropertyValue::asString() const {
    if (const auto* v = std::get_if<std::string>(&storage_)) {
        return *v;
    }
    return Expected<std::string>::failure("property value is not a string");
}

Expected<glm::vec2> PropertyValue::asVec2() const {
    if (const auto* v = std::get_if<glm::vec2>(&storage_)) {
        return *v;
    }
    return Expected<glm::vec2>::failure("property value is not a vec2");
}

Expected<glm::vec3> PropertyValue::asVec3() const {
    if (const auto* v = std::get_if<glm::vec3>(&storage_)) {
        return *v;
    }
    return Expected<glm::vec3>::failure("property value is not a vec3");
}

Expected<glm::vec4> PropertyValue::asVec4() const {
    if (const auto* v = std::get_if<glm::vec4>(&storage_)) {
        return *v;
    }
    return Expected<glm::vec4>::failure("property value is not a vec4");
}

Expected<glm::quat> PropertyValue::asQuat() const {
    if (const auto* v = std::get_if<glm::quat>(&storage_)) {
        return *v;
    }
    return Expected<glm::quat>::failure("property value is not a quat");
}

Json PropertyValue::toJson() const {
    if (isNull()) return Json();
    if (const auto* v = std::get_if<bool>(&storage_)) return Json(*v);
    if (const auto* v = std::get_if<int64_t>(&storage_)) return Json(*v);
    if (const auto* v = std::get_if<uint64_t>(&storage_)) return Json(*v);
    if (const auto* v = std::get_if<double>(&storage_)) return Json(*v);
    if (const auto* v = std::get_if<std::string>(&storage_)) return Json(*v);
    if (const auto* v = std::get_if<glm::vec2>(&storage_)) return Json::array({v->x, v->y});
    if (const auto* v = std::get_if<glm::vec3>(&storage_)) return Json::array({v->x, v->y, v->z});
    if (const auto* v = std::get_if<glm::vec4>(&storage_)) return Json::array({v->x, v->y, v->z, v->w});
    if (const auto* v = std::get_if<glm::quat>(&storage_)) return Json::array({v->w, v->x, v->y, v->z});
    return Json();
}

Expected<PropertyValue> PropertyValue::fromJsonForType(TypeId typeId, const Json& json) {
    if (typeId == typeIdOf<bool>()) {
        if (!json.is_boolean()) return Expected<PropertyValue>::failure("expected JSON boolean");
        return PropertyValue(json.get<bool>());
    }
    if (typeId == typeIdOf<int32_t>() || typeId == typeIdOf<int64_t>()) {
        if (!json.is_number_integer()) return Expected<PropertyValue>::failure("expected JSON integer");
        return PropertyValue(json.get<int64_t>());
    }
    if (typeId == typeIdOf<uint32_t>() || typeId == typeIdOf<uint64_t>()) {
        if (!json.is_number_integer()) return Expected<PropertyValue>::failure("expected JSON unsigned integer");
        if (json.is_number_unsigned()) return PropertyValue(json.get<uint64_t>());
        const int64_t signedVal = json.get<int64_t>();
        if (signedVal < 0) return Expected<PropertyValue>::failure("negative value for unsigned integer");
        return PropertyValue(static_cast<uint64_t>(signedVal));
    }
    if (typeId == typeIdOf<float>() || typeId == typeIdOf<double>()) {
        if (!json.is_number()) return Expected<PropertyValue>::failure("expected JSON number");
        return PropertyValue(json.get<double>());
    }
    if (typeId == typeIdOf<std::string>()) {
        if (!json.is_string()) return Expected<PropertyValue>::failure("expected JSON string");
        return PropertyValue(json.get<std::string>());
    }
    if (typeId == typeIdOf<glm::vec2>()) {
        if (!json.is_array() || json.size() != 2 || !json[0].is_number() || !json[1].is_number()) {
            return Expected<PropertyValue>::failure("expected 2-element number array for vec2");
        }
        return PropertyValue(glm::vec2(json[0].get<float>(), json[1].get<float>()));
    }
    if (typeId == typeIdOf<glm::vec3>()) {
        if (!json.is_array() || json.size() != 3 || !json[0].is_number() || !json[1].is_number() ||
            !json[2].is_number()) {
            return Expected<PropertyValue>::failure("expected 3-element number array for vec3");
        }
        return PropertyValue(glm::vec3(json[0].get<float>(), json[1].get<float>(), json[2].get<float>()));
    }
    if (typeId == typeIdOf<glm::vec4>()) {
        if (!json.is_array() || json.size() != 4 || !json[0].is_number() || !json[1].is_number() ||
            !json[2].is_number() || !json[3].is_number()) {
            return Expected<PropertyValue>::failure("expected 4-element number array for vec4");
        }
        return PropertyValue(glm::vec4(json[0].get<float>(), json[1].get<float>(),
                                       json[2].get<float>(), json[3].get<float>()));
    }
    if (typeId == typeIdOf<glm::quat>()) {
        if (!json.is_array() || json.size() != 4 || !json[0].is_number() || !json[1].is_number() ||
            !json[2].is_number() || !json[3].is_number()) {
            return Expected<PropertyValue>::failure("expected 4-element [w,x,y,z] array for quat");
        }
        return PropertyValue(glm::quat(json[0].get<float>(), json[1].get<float>(),
                                       json[2].get<float>(), json[3].get<float>()));
    }
    // Fallback for registered enums serialized as integer.
    if (json.is_number_integer()) {
        return PropertyValue(json.get<int64_t>());
    }
    return Expected<PropertyValue>::failure("unsupported JSON conversion for property type");
}

bool PropertyValue::operator==(const PropertyValue& other) const noexcept {
    if (storage_.index() != other.storage_.index()) {
        return false;
    }
    return storage_ == other.storage_;
}

// -----------------------------------------------------------------------------
// PropertyConstraints
// -----------------------------------------------------------------------------

Status PropertyConstraints::validateDefinition() const {
    if (hasMin && !std::isfinite(minValue)) {
        return Status::failure("minValue must be finite");
    }
    if (hasMax && !std::isfinite(maxValue)) {
        return Status::failure("maxValue must be finite");
    }
    if (hasMin && hasMax && minValue > maxValue) {
        return Status::failure("constraint minValue exceeds maxValue");
    }
    if (!std::isfinite(step) || step < 0.0) {
        return Status::failure("constraint step must be finite and non-negative");
    }
    return Status::success();
}

Status PropertyConstraints::validateValue(const PropertyValue& value) const {
    if (value.isFloat()) {
        const double d = *value.asDouble();
        if (requireFinite && !std::isfinite(d)) {
            return Status::failure("floating-point value must be finite");
        }
        if (hasMin && d < minValue) {
            return Status::failure("value below minimum (" + std::to_string(minValue) + ")");
        }
        if (hasMax && d > maxValue) {
            return Status::failure("value exceeds maximum (" + std::to_string(maxValue) + ")");
        }
        return Status::success();
    }
    if (value.isInt()) {
        const double d = static_cast<double>(*value.asInt());
        if (hasMin && d < minValue) {
            return Status::failure("integer value below minimum (" + std::to_string(minValue) + ")");
        }
        if (hasMax && d > maxValue) {
            return Status::failure("integer value exceeds maximum (" + std::to_string(maxValue) + ")");
        }
        return Status::success();
    }
    if (value.isUInt()) {
        const double d = static_cast<double>(*value.asUInt());
        if (hasMin && d < minValue) {
            return Status::failure("unsigned value below minimum (" + std::to_string(minValue) + ")");
        }
        if (hasMax && d > maxValue) {
            return Status::failure("unsigned value exceeds maximum (" + std::to_string(maxValue) + ")");
        }
        return Status::success();
    }
    if (value.isString()) {
        const auto s = *value.asString();
        if (nonEmpty && s.empty()) {
            return Status::failure("string property must not be empty");
        }
        if (maxLength > 0 && s.size() > maxLength) {
            return Status::failure("string property exceeds maxLength (" + std::to_string(maxLength) + ")");
        }
        return Status::success();
    }
    if (value.isVec2()) {
        const glm::vec2 v = *value.asVec2();
        if (requireFinite && !vec2Finite(v)) {
            return Status::failure("vec2 components must be finite");
        }
        if (hasMin && (v.x < minValue || v.y < minValue)) {
            return Status::failure("vec2 component below minimum");
        }
        if (hasMax && (v.x > maxValue || v.y > maxValue)) {
            return Status::failure("vec2 component exceeds maximum");
        }
        return Status::success();
    }
    if (value.isVec3()) {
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
        return Status::success();
    }
    if (value.isVec4()) {
        const glm::vec4 v = *value.asVec4();
        if (requireFinite && !vec4Finite(v)) {
            return Status::failure("vec4 components must be finite");
        }
        if (hasMin && (v.x < minValue || v.y < minValue || v.z < minValue || v.w < minValue)) {
            return Status::failure("vec4 component below minimum");
        }
        if (hasMax && (v.x > maxValue || v.y > maxValue || v.z > maxValue || v.w > maxValue)) {
            return Status::failure("vec4 component exceeds maximum");
        }
        return Status::success();
    }
    if (value.isQuat()) {
        const glm::quat q = *value.asQuat();
        if (requireFinite && !quatFinite(q)) {
            return Status::failure("quaternion components must be finite");
        }
        return Status::success();
    }
    return Status::success();
}

// -----------------------------------------------------------------------------
// Info helpers
// -----------------------------------------------------------------------------

std::optional<std::string_view> PropertyInfo::findAttribute(std::string_view key) const {
    for (const auto& attr : attributes) {
        if (attr.key == key) {
            return std::string_view(attr.value);
        }
    }
    return std::nullopt;
}

bool PropertyInfo::hasAttribute(std::string_view key) const { return findAttribute(key).has_value(); }

std::optional<std::string_view> MethodInfo::findAttribute(std::string_view key) const {
    for (const auto& attr : attributes) {
        if (attr.key == key) {
            return std::string_view(attr.value);
        }
    }
    return std::nullopt;
}

const PropertyInfo* TypeInfo::findOwnProperty(std::string_view propName) const {
    for (const auto& prop : properties) {
        if (prop.name == propName) {
            return &prop;
        }
    }
    return nullptr;
}

const MethodInfo* TypeInfo::findOwnMethod(std::string_view methodName) const {
    for (const auto& method : methods) {
        if (method.name == methodName) {
            return &method;
        }
    }
    return nullptr;
}

const EnumValueInfo* TypeInfo::findEnumByName(std::string_view enumName) const {
    for (const auto& entry : enumValues) {
        if (entry.name == enumName) {
            return &entry;
        }
    }
    return nullptr;
}

const EnumValueInfo* TypeInfo::findEnumByValue(int64_t value) const {
    for (const auto& entry : enumValues) {
        if (entry.value == value) {
            return &entry;
        }
    }
    return nullptr;
}

std::optional<std::string_view> TypeInfo::findAttribute(std::string_view key) const {
    for (const auto& attr : attributes) {
        if (attr.key == key) {
            return std::string_view(attr.value);
        }
    }
    return std::nullopt;
}

bool TypeInfo::hasAttribute(std::string_view key) const { return findAttribute(key).has_value(); }

// -----------------------------------------------------------------------------
// TypeRegistry
// -----------------------------------------------------------------------------

TypeRegistry& TypeRegistry::instance() {
    static TypeRegistry* globalRegistry = new TypeRegistry();
    return *globalRegistry;
}

void TypeRegistry::setErrorReporter(ErrorReporter* reporter) {
    std::unique_lock lock(mutex_);
    reporter_ = reporter;
}

void TypeRegistry::report(const Error& error) const {
    ErrorReporter* reporter = nullptr;
    {
        std::shared_lock lock(mutex_);
        reporter = reporter_;
    }
    if (reporter != nullptr) {
        reporter->report(error);
    }
}

void TypeRegistry::reportFailure(ErrorCode code, std::string message) const {
    ErrorReporter* reporter = nullptr;
    {
        std::shared_lock lock(mutex_);
        reporter = reporter_;
    }
    if (reporter != nullptr) {
        reporter->report(Error::make(code, ErrorCategory::Reflection, Severity::Error,
                                     std::move(message), "reflect"));
    }
}

Expected<TypeId> TypeRegistry::registerType(TypeInfo info) {
    auto fail = [this](ErrorCode code, std::string msg) {
        reportFailure(code, msg);
        return Expected<TypeId>::failure(std::move(msg));
    };

    if (!isValidIdentifierName(info.name)) {
        return fail(ErrorCode::InvalidArgument, "invalid or empty type name");
    }
    if (info.moduleName.empty()) {
        info.moduleName = "core";
    }
    const TypeId computedId = hashTypeName(info.name);
    if (info.id == kInvalidTypeId) {
        info.id = computedId;
    } else if (info.id != computedId) {
        return fail(ErrorCode::InvalidArgument,
                    "explicit type id does not match canonical name '" + info.name + "'");
    }
    if (!isPowerOfTwoOrZero(info.alignment)) {
        return fail(ErrorCode::ValidationError,
                    "type '" + info.name + "' alignment must be a power of two");
    }
    if (info.constructible && info.size == 0 && info.kind != TypeKind::Config) {
        return fail(ErrorCode::ValidationError,
                    "constructible type '" + info.name + "' must have non-zero size");
    }
    if (info.kind != TypeKind::Enum && !info.enumValues.empty()) {
        return fail(ErrorCode::ValidationError,
                    "non-enum type '" + info.name + "' cannot define enumValues");
    }
    if (info.displayName.empty()) {
        info.displayName = info.name;
    }

    // Validate base relations locally.
    std::unordered_set<TypeId> seenBases;
    for (const auto& rel : info.baseTypes) {
        if (rel.baseId == kInvalidTypeId) {
            return fail(ErrorCode::InvalidArgument,
                        "type '" + info.name + "' lists an invalid base TypeId");
        }
        if (rel.baseId == info.id) {
            return fail(ErrorCode::ValidationError,
                        "type '" + info.name + "' cannot inherit from itself");
        }
        if (!seenBases.insert(rel.baseId).second) {
            return fail(ErrorCode::ValidationError,
                        "type '" + info.name + "' lists a duplicate base type");
        }
    }

    // Validate properties and stamp ownerTypeId.
    std::unordered_set<std::string> propNames;
    for (auto& prop : info.properties) {
        if (!isValidIdentifierName(prop.name)) {
            return fail(ErrorCode::InvalidArgument,
                        "type '" + info.name + "' has property with invalid or empty name");
        }
        if (prop.typeId == kInvalidTypeId) {
            return fail(ErrorCode::InvalidArgument,
                        "property '" + info.name + "." + prop.name + "' has invalid typeId");
        }
        if (!propNames.insert(prop.name).second) {
            return fail(ErrorCode::ValidationError,
                        "duplicate property '" + prop.name + "' in type '" + info.name + "'");
        }
        const Status constraintStatus = prop.constraints.validateDefinition();
        if (!constraintStatus) {
            return fail(ErrorCode::ValidationError,
                        "property '" + info.name + "." + prop.name + "' has invalid constraints: " +
                            constraintStatus.error);
        }
        if (prop.displayName.empty()) {
            prop.displayName = prop.name;
        }
        prop.ownerTypeId = info.id;
    }

    // Validate methods and stamp ownerTypeId.
    std::unordered_set<std::string> methodNames;
    for (auto& method : info.methods) {
        if (!isValidIdentifierName(method.name)) {
            return fail(ErrorCode::InvalidArgument,
                        "type '" + info.name + "' has method with invalid or empty name");
        }
        if (!methodNames.insert(method.name).second) {
            return fail(ErrorCode::ValidationError,
                        "duplicate method '" + method.name + "' in type '" + info.name + "'");
        }
        for (const auto& param : method.parameters) {
            if (!isValidIdentifierName(param.name) || param.typeId == kInvalidTypeId) {
                return fail(ErrorCode::ValidationError,
                            "method '" + info.name + "." + method.name +
                                "' has invalid parameter metadata");
            }
        }
        if (method.displayName.empty()) {
            method.displayName = method.name;
        }
        method.ownerTypeId = info.id;
    }

    // Validate enum entries.
    std::unordered_set<std::string> enumNames;
    for (auto& entry : info.enumValues) {
        if (!isValidIdentifierName(entry.name)) {
            return fail(ErrorCode::InvalidArgument,
                        "enum '" + info.name + "' has entry with invalid or empty name");
        }
        if (!enumNames.insert(entry.name).second) {
            return fail(ErrorCode::ValidationError,
                        "duplicate enum entry '" + entry.name + "' in '" + info.name + "'");
        }
        if (entry.displayName.empty()) {
            entry.displayName = entry.name;
        }
    }

    ErrorCode lockedErrCode = ErrorCode::Ok;
    std::string lockedErrMsg;
    {
        std::unique_lock lock(mutex_);

        if (const auto nameIt = nameIndex_.find(info.name); nameIt != nameIndex_.end()) {
            const auto existing = types_.find(nameIt->second);
            const std::string owner = existing != types_.end() ? existing->second->moduleName : "unknown";
            lockedErrCode = ErrorCode::AlreadyExists;
            lockedErrMsg = "duplicate type registration '" + info.name +
                           "' (already registered by module '" + owner + "')";
        } else if (const auto idIt = types_.find(info.id); idIt != types_.end()) {
            lockedErrCode = ErrorCode::AlreadyExists;
            lockedErrMsg = "type id collision between '" + idIt->second->name + "' and '" + info.name + "'";
        } else {
            for (const auto& rel : info.baseTypes) {
                if (isDerivedFromLocked(rel.baseId, info.id)) {
                    lockedErrCode = ErrorCode::ValidationError;
                    lockedErrMsg = "inheritance cycle detected when registering '" + info.name + "'";
                    break;
                }
            }
        }

        if (lockedErrCode == ErrorCode::Ok) {
            info.registrationOrder = nextOrder_++;
            const TypeId registeredId = info.id;
            const std::string registeredName = info.name;
            auto shared = std::make_shared<const TypeInfo>(std::move(info));
            nameIndex_.emplace(registeredName, registeredId);
            types_.emplace(registeredId, std::move(shared));
            return registeredId;
        }
    }
    return fail(lockedErrCode, std::move(lockedErrMsg));
}

Status TypeRegistry::unregisterType(TypeId id) {
    if (id == kInvalidTypeId) {
        return Status::failure("cannot unregister invalid TypeId");
    }
    std::unique_lock lock(mutex_);
    const auto it = types_.find(id);
    if (it == types_.end()) {
        return Status::failure("type not found");
    }
    for (const auto& [otherId, otherInfo] : types_) {
        if (otherId == id) continue;
        for (const auto& rel : otherInfo->baseTypes) {
            if (rel.baseId == id) {
                return Status::failure("cannot unregister '" + it->second->name +
                                       "' while derived type '" + otherInfo->name + "' is registered");
            }
        }
    }
    nameIndex_.erase(it->second->name);
    types_.erase(it);
    return Status::success();
}

Status TypeRegistry::registerModule(std::string_view moduleName,
                                    const std::function<Status(TypeRegistry&)>& registrar) {
    if (!isValidIdentifierName(moduleName)) {
        reportFailure(ErrorCode::InvalidArgument, "module name must not be empty");
        return Status::failure("module name must not be empty");
    }
    if (!registrar) {
        reportFailure(ErrorCode::InvalidArgument, "module registrar callback is null");
        return Status::failure("module registrar callback is null");
    }
    {
        std::shared_lock lock(mutex_);
        for (const auto& existing : moduleOrder_) {
            if (existing == moduleName) {
                std::string msg = "module '" + std::string(moduleName) + "' is already registered";
                lock.unlock();
                reportFailure(ErrorCode::AlreadyExists, msg);
                return Status::failure(std::move(msg));
            }
        }
    }
    const Status status = registrar(*this);
    if (!status) {
        unregisterModule(moduleName);
        return status;
    }
    std::unique_lock lock(mutex_);
    for (const auto& existing : moduleOrder_) {
        if (existing == moduleName) {
            std::string msg = "module '" + std::string(moduleName) + "' was registered concurrently";
            lock.unlock();
            reportFailure(ErrorCode::AlreadyExists, msg);
            return Status::failure(std::move(msg));
        }
    }
    moduleOrder_.emplace_back(moduleName);
    return Status::success();
}

size_t TypeRegistry::unregisterModule(std::string_view moduleName) {
    std::unique_lock lock(mutex_);
    std::vector<std::shared_ptr<const TypeInfo>> toRemove;
    for (const auto& [id, info] : types_) {
        if (info->moduleName == moduleName) {
            toRemove.push_back(info);
        }
    }
    std::sort(toRemove.begin(), toRemove.end(),
              [](const auto& a, const auto& b) { return a->registrationOrder > b->registrationOrder; });
    size_t removed = 0;
    for (const auto& info : toRemove) {
        nameIndex_.erase(info->name);
        types_.erase(info->id);
        ++removed;
    }
    moduleOrder_.erase(std::remove(moduleOrder_.begin(), moduleOrder_.end(), moduleName),
                       moduleOrder_.end());
    return removed;
}

bool TypeRegistry::isModuleRegistered(std::string_view moduleName) const {
    std::shared_lock lock(mutex_);
    return std::find(moduleOrder_.begin(), moduleOrder_.end(), moduleName) != moduleOrder_.end();
}

std::vector<std::string> TypeRegistry::registeredModules() const {
    std::shared_lock lock(mutex_);
    return moduleOrder_;
}

bool TypeRegistry::hasType(TypeId id) const {
    std::shared_lock lock(mutex_);
    return types_.find(id) != types_.end();
}

bool TypeRegistry::hasType(std::string_view name) const {
    std::shared_lock lock(mutex_);
    return nameIndex_.find(std::string(name)) != nameIndex_.end();
}

std::shared_ptr<const TypeInfo> TypeRegistry::findType(TypeId id) const {
    std::shared_lock lock(mutex_);
    const auto it = types_.find(id);
    return it != types_.end() ? it->second : nullptr;
}

std::shared_ptr<const TypeInfo> TypeRegistry::findType(std::string_view name) const {
    std::shared_lock lock(mutex_);
    const auto nameIt = nameIndex_.find(std::string(name));
    if (nameIt == nameIndex_.end()) {
        return nullptr;
    }
    const auto it = types_.find(nameIt->second);
    return it != types_.end() ? it->second : nullptr;
}

TypeId TypeRegistry::resolveId(std::string_view name) const {
    std::shared_lock lock(mutex_);
    const auto it = nameIndex_.find(std::string(name));
    return it != nameIndex_.end() ? it->second : kInvalidTypeId;
}

std::vector<std::shared_ptr<const TypeInfo>> TypeRegistry::allTypes() const {
    std::shared_lock lock(mutex_);
    std::vector<std::shared_ptr<const TypeInfo>> out;
    out.reserve(types_.size());
    for (const auto& [id, info] : types_) {
        out.push_back(info);
    }
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) { return a->registrationOrder < b->registrationOrder; });
    return out;
}

std::vector<std::shared_ptr<const TypeInfo>> TypeRegistry::typesInCategory(std::string_view category) const {
    std::shared_lock lock(mutex_);
    std::vector<std::shared_ptr<const TypeInfo>> out;
    for (const auto& [id, info] : types_) {
        if (info->category == category) {
            out.push_back(info);
        }
    }
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) { return a->registrationOrder < b->registrationOrder; });
    return out;
}

std::vector<std::shared_ptr<const TypeInfo>> TypeRegistry::typesInModule(std::string_view moduleName) const {
    std::shared_lock lock(mutex_);
    std::vector<std::shared_ptr<const TypeInfo>> out;
    for (const auto& [id, info] : types_) {
        if (info->moduleName == moduleName) {
            out.push_back(info);
        }
    }
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) { return a->registrationOrder < b->registrationOrder; });
    return out;
}

size_t TypeRegistry::typeCount() const {
    std::shared_lock lock(mutex_);
    return types_.size();
}

bool TypeRegistry::isDerivedFromLocked(TypeId derived, TypeId base) const {
    if (derived == kInvalidTypeId || base == kInvalidTypeId) {
        return false;
    }
    if (derived == base) {
        return true;
    }
    std::unordered_set<TypeId> visited;
    std::queue<TypeId> pending;
    pending.push(derived);
    visited.insert(derived);
    while (!pending.empty()) {
        const TypeId cur = pending.front();
        pending.pop();
        const auto it = types_.find(cur);
        if (it == types_.end()) {
            continue;
        }
        for (const auto& rel : it->second->baseTypes) {
            if (rel.baseId == base) {
                return true;
            }
            if (visited.insert(rel.baseId).second) {
                pending.push(rel.baseId);
            }
        }
    }
    return false;
}

bool TypeRegistry::isDerivedFrom(TypeId derived, TypeId base) const {
    std::shared_lock lock(mutex_);
    return isDerivedFromLocked(derived, base);
}

bool TypeRegistry::isDerivedFrom(std::string_view derivedName, std::string_view baseName) const {
    std::shared_lock lock(mutex_);
    const auto dIt = nameIndex_.find(std::string(derivedName));
    const auto bIt = nameIndex_.find(std::string(baseName));
    if (dIt == nameIndex_.end() || bIt == nameIndex_.end()) {
        return false;
    }
    return isDerivedFromLocked(dIt->second, bIt->second);
}

std::vector<TypeId> TypeRegistry::derivedTypes(TypeId base, bool recursive) const {
    std::shared_lock lock(mutex_);
    std::vector<TypeId> out;
    if (base == kInvalidTypeId) {
        return out;
    }
    for (const auto& [id, info] : types_) {
        if (id == base) continue;
        if (recursive) {
            if (isDerivedFromLocked(id, base)) {
                out.push_back(id);
            }
        } else {
            for (const auto& rel : info->baseTypes) {
                if (rel.baseId == base) {
                    out.push_back(id);
                    break;
                }
            }
        }
    }
    return out;
}

const void* TypeRegistry::castUpLocked(const void* ptr, TypeId fromType, TypeId toBaseType) const {
    if (ptr == nullptr || fromType == kInvalidTypeId || toBaseType == kInvalidTypeId) {
        return nullptr;
    }
    if (fromType == toBaseType) {
        return ptr;
    }
    const auto it = types_.find(fromType);
    if (it == types_.end()) {
        return nullptr;
    }
    for (const auto& rel : it->second->baseTypes) {
        const void* basePtr = rel.constUpcast ? rel.constUpcast(ptr) : ptr;
        if (rel.baseId == toBaseType) {
            return basePtr;
        }
        if (const void* recursive = castUpLocked(basePtr, rel.baseId, toBaseType)) {
            return recursive;
        }
    }
    return nullptr;
}

void* TypeRegistry::castUp(void* ptr, TypeId fromType, TypeId toBaseType) const {
    return const_cast<void*>(castUp(static_cast<const void*>(ptr), fromType, toBaseType));
}

const void* TypeRegistry::castUp(const void* ptr, TypeId fromType, TypeId toBaseType) const {
    std::shared_lock lock(mutex_);
    return castUpLocked(ptr, fromType, toBaseType);
}

std::vector<PropertyInfo> TypeRegistry::allProperties(TypeId id, bool includeInherited) const {
    std::shared_lock lock(mutex_);
    std::vector<PropertyInfo> result;
    const auto rootIt = types_.find(id);
    if (rootIt == types_.end()) {
        return result;
    }
    if (!includeInherited) {
        return rootIt->second->properties;
    }

    // Collect hierarchy base-first in topological order, avoiding duplicates on diamond inheritance.
    std::vector<std::shared_ptr<const TypeInfo>> chain;
    std::unordered_set<TypeId> visited;
    std::function<void(TypeId)> collect = [&](TypeId cur) {
        if (!visited.insert(cur).second) return;
        const auto it = types_.find(cur);
        if (it == types_.end()) return;
        for (const auto& rel : it->second->baseTypes) {
            collect(rel.baseId);
        }
        chain.push_back(it->second);
    };
    collect(id);

    std::unordered_map<std::string, size_t> indexByName;
    for (const auto& info : chain) {
        for (const auto& prop : info->properties) {
            if (const auto existing = indexByName.find(prop.name); existing != indexByName.end()) {
                result[existing->second] = prop;
            } else {
                indexByName.emplace(prop.name, result.size());
                result.push_back(prop);
            }
        }
    }
    return result;
}

std::optional<PropertyInfo> TypeRegistry::findProperty(TypeId id, std::string_view name,
                                                       bool includeInherited) const {
    std::shared_lock lock(mutex_);
    std::unordered_set<TypeId> visited;
    std::queue<TypeId> pending;
    pending.push(id);
    visited.insert(id);
    while (!pending.empty()) {
        const TypeId cur = pending.front();
        pending.pop();
        const auto it = types_.find(cur);
        if (it == types_.end()) continue;
        if (const PropertyInfo* prop = it->second->findOwnProperty(name)) {
            return *prop;
        }
        if (!includeInherited) break;
        for (const auto& rel : it->second->baseTypes) {
            if (visited.insert(rel.baseId).second) {
                pending.push(rel.baseId);
            }
        }
    }
    return std::nullopt;
}

std::vector<MethodInfo> TypeRegistry::allMethods(TypeId id, bool includeInherited) const {
    std::shared_lock lock(mutex_);
    std::vector<MethodInfo> result;
    const auto rootIt = types_.find(id);
    if (rootIt == types_.end()) {
        return result;
    }
    if (!includeInherited) {
        return rootIt->second->methods;
    }
    std::vector<std::shared_ptr<const TypeInfo>> chain;
    std::unordered_set<TypeId> visited;
    std::function<void(TypeId)> collect = [&](TypeId cur) {
        if (!visited.insert(cur).second) return;
        const auto it = types_.find(cur);
        if (it == types_.end()) return;
        for (const auto& rel : it->second->baseTypes) {
            collect(rel.baseId);
        }
        chain.push_back(it->second);
    };
    collect(id);

    std::unordered_map<std::string, size_t> indexByName;
    for (const auto& info : chain) {
        for (const auto& method : info->methods) {
            if (const auto existing = indexByName.find(method.name); existing != indexByName.end()) {
                result[existing->second] = method;
            } else {
                indexByName.emplace(method.name, result.size());
                result.push_back(method);
            }
        }
    }
    return result;
}

std::optional<MethodInfo> TypeRegistry::findMethod(TypeId id, std::string_view name,
                                                   bool includeInherited) const {
    std::shared_lock lock(mutex_);
    std::unordered_set<TypeId> visited;
    std::queue<TypeId> pending;
    pending.push(id);
    visited.insert(id);
    while (!pending.empty()) {
        const TypeId cur = pending.front();
        pending.pop();
        const auto it = types_.find(cur);
        if (it == types_.end()) continue;
        if (const MethodInfo* method = it->second->findOwnMethod(name)) {
            return *method;
        }
        if (!includeInherited) break;
        for (const auto& rel : it->second->baseTypes) {
            if (visited.insert(rel.baseId).second) {
                pending.push(rel.baseId);
            }
        }
    }
    return std::nullopt;
}

Expected<ReflectedObject> TypeRegistry::createInstance(TypeId id) const {
    const auto info = findType(id);
    if (!info) {
        return Expected<ReflectedObject>::failure("unknown TypeId");
    }
    if (info->isAbstract || !info->constructible || !info->createObject) {
        return Expected<ReflectedObject>::failure("type '" + info->name + "' is not constructible");
    }
    return info->createObject();
}

Expected<ReflectedObject> TypeRegistry::createInstance(std::string_view name) const {
    const TypeId id = resolveId(name);
    if (id == kInvalidTypeId) {
        return Expected<ReflectedObject>::failure("unknown type '" + std::string(name) + "'");
    }
    return createInstance(id);
}

Expected<PropertyValue> TypeRegistry::getProperty(ConstReflectedRef instance, std::string_view name) const {
    if (!instance.valid()) {
        return Expected<PropertyValue>::failure("invalid object reference");
    }
    const auto prop = findProperty(instance.typeId, name, true);
    if (!prop) {
        return Expected<PropertyValue>::failure("property '" + std::string(name) + "' not found");
    }
    if (!prop->getter) {
        return Expected<PropertyValue>::failure("property '" + std::string(name) + "' has no getter");
    }
    const void* targetPtr = castUp(instance.data, instance.typeId, prop->ownerTypeId);
    if (targetPtr == nullptr) {
        return Expected<PropertyValue>::failure("failed to cast instance to property owner type");
    }
    return prop->getter(ConstReflectedRef{targetPtr, prop->ownerTypeId});
}

Status TypeRegistry::setProperty(ReflectedRef instance, std::string_view name,
                                 const PropertyValue& value) const {
    if (!instance.valid()) {
        return Status::failure("invalid object reference");
    }
    const auto prop = findProperty(instance.typeId, name, true);
    if (!prop) {
        return Status::failure("property '" + std::string(name) + "' not found");
    }
    if (hasFlag(prop->flags, PropertyFlags::ReadOnly)) {
        return Status::failure("property '" + std::string(name) + "' is read-only");
    }
    if (!prop->setter) {
        return Status::failure("property '" + std::string(name) + "' has no setter");
    }
    void* targetPtr = castUp(instance.data, instance.typeId, prop->ownerTypeId);
    if (targetPtr == nullptr) {
        return Status::failure("failed to cast instance to property owner type");
    }
    return prop->setter(ReflectedRef{targetPtr, prop->ownerTypeId}, value);
}

Expected<PropertyValue> TypeRegistry::invokeMethod(ReflectedRef instance, std::string_view name,
                                                   std::span<const PropertyValue> args) const {
    const auto method = findMethod(instance.typeId, name, true);
    if (!method) {
        return Expected<PropertyValue>::failure("method '" + std::string(name) + "' not found");
    }
    if (!method->invoke) {
        return Expected<PropertyValue>::failure("method '" + std::string(name) + "' is not invocable");
    }
    if (method->isStatic) {
        return method->invoke(ReflectedRef{}, args);
    }
    if (!instance.valid()) {
        return Expected<PropertyValue>::failure("invalid object reference for method invocation");
    }
    void* targetPtr = castUp(instance.data, instance.typeId, method->ownerTypeId);
    if (targetPtr == nullptr) {
        return Expected<PropertyValue>::failure("failed to cast instance to method owner type");
    }
    return method->invoke(ReflectedRef{targetPtr, method->ownerTypeId}, args);
}

Expected<Json> TypeRegistry::serializeToJson(ConstReflectedRef instance) const {
    if (!instance.valid()) {
        return Expected<Json>::failure("invalid object reference");
    }
    const auto info = findType(instance.typeId);
    if (!info) {
        return Expected<Json>::failure("unknown TypeId for serialization");
    }
    if (info->serializeJson) {
        return info->serializeJson(instance);
    }
    Json out = Json::object();
    for (const auto& prop : allProperties(instance.typeId, true)) {
        if (hasFlag(prop.flags, PropertyFlags::Transient) ||
            !hasFlag(prop.flags, PropertyFlags::Serializable)) {
            continue;
        }
        const void* targetPtr = castUp(instance.data, instance.typeId, prop.ownerTypeId);
        if (targetPtr == nullptr) {
            return Expected<Json>::failure("failed to upcast for property '" + prop.name + "'");
        }
        const ConstReflectedRef ownerRef{targetPtr, prop.ownerTypeId};
        if (prop.toJson) {
            auto val = prop.toJson(ownerRef);
            if (!val) {
                return Expected<Json>::failure("property '" + prop.name + "': " + val.error());
            }
            out[prop.name] = std::move(*val);
        } else if (prop.getter) {
            auto val = prop.getter(ownerRef);
            if (!val) {
                return Expected<Json>::failure("property '" + prop.name + "': " + val.error());
            }
            out[prop.name] = val->toJson();
        }
    }
    return out;
}

Status TypeRegistry::deserializeFromJson(ReflectedRef instance, const Json& json) const {
    if (!instance.valid()) {
        return Status::failure("invalid object reference");
    }
    if (!json.is_object()) {
        return Status::failure("expected JSON object for deserialization");
    }
    const auto info = findType(instance.typeId);
    if (!info) {
        return Status::failure("unknown TypeId for deserialization");
    }
    if (info->deserializeJson) {
        return info->deserializeJson(instance, json);
    }
    for (const auto& prop : allProperties(instance.typeId, true)) {
        if (hasFlag(prop.flags, PropertyFlags::Transient) ||
            !hasFlag(prop.flags, PropertyFlags::Serializable) ||
            hasFlag(prop.flags, PropertyFlags::ReadOnly)) {
            continue;
        }
        const auto it = json.find(prop.name);
        if (it == json.end() || it->is_null()) {
            continue;
        }
        void* targetPtr = castUp(instance.data, instance.typeId, prop.ownerTypeId);
        if (targetPtr == nullptr) {
            return Status::failure("failed to upcast for property '" + prop.name + "'");
        }
        const ReflectedRef ownerRef{targetPtr, prop.ownerTypeId};
        if (prop.fromJson) {
            const Status s = prop.fromJson(ownerRef, *it);
            if (!s) {
                return s;
            }
        } else if (prop.setter) {
            auto pv = PropertyValue::fromJsonForType(prop.typeId, *it);
            if (!pv) {
                return Status::failure("property '" + prop.name + "': " + pv.error());
            }
            const Status s = prop.setter(ownerRef, *pv);
            if (!s) {
                return s;
            }
        }
    }
    return Status::success();
}

Expected<Json> TypeRegistry::toSchemaJson(TypeId id) const {
    const auto info = findType(id);
    if (!info) {
        return Expected<Json>::failure("unknown TypeId for schema generation");
    }
    Json schema;
    schema["typeId"] = info->id;
    schema["name"] = info->name;
    schema["displayName"] = info->displayName;
    schema["category"] = info->category;
    schema["module"] = info->moduleName;
    schema["description"] = info->description;
    schema["kind"] = typeKindName(info->kind);
    schema["constructible"] = info->constructible;

    Json bases = Json::array();
    for (const auto& rel : info->baseTypes) {
        if (const auto baseInfo = findType(rel.baseId)) {
            bases.push_back(baseInfo->name);
        } else {
            bases.push_back(rel.baseId);
        }
    }
    schema["bases"] = std::move(bases);

    if (info->kind == TypeKind::Enum) {
        Json enums = Json::array();
        for (const auto& ev : info->enumValues) {
            enums.push_back(Json{{"name", ev.name},
                                 {"displayName", ev.displayName},
                                 {"value", ev.value},
                                 {"description", ev.description}});
        }
        schema["enumValues"] = std::move(enums);
    }

    Json propsJson = Json::object();
    for (const auto& prop : allProperties(id, true)) {
        Json p;
        if (const auto propType = findType(prop.typeId)) {
            p["type"] = propType->name;
            p["typeKind"] = typeKindName(propType->kind);
            if (propType->kind == TypeKind::Enum) {
                Json choices = Json::array();
                for (const auto& ev : propType->enumValues) {
                    choices.push_back(Json{{"name", ev.name}, {"value", ev.value}});
                }
                p["enum"] = std::move(choices);
            }
        } else {
            p["typeId"] = prop.typeId;
        }
        p["displayName"] = prop.displayName;
        p["category"] = prop.category;
        p["description"] = prop.description;
        p["readOnly"] = hasFlag(prop.flags, PropertyFlags::ReadOnly);
        p["serializable"] = hasFlag(prop.flags, PropertyFlags::Serializable);
        p["editorVisible"] = hasFlag(prop.flags, PropertyFlags::EditorVisible);
        p["aiInspectable"] = hasFlag(prop.flags, PropertyFlags::AiInspectable);
        p["startupOnly"] = hasFlag(prop.flags, PropertyFlags::StartupOnly);
        if (prop.constraints.hasMin) p["minimum"] = prop.constraints.minValue;
        if (prop.constraints.hasMax) p["maximum"] = prop.constraints.maxValue;
        if (prop.constraints.step > 0.0) p["step"] = prop.constraints.step;
        if (prop.constraints.nonEmpty) p["nonEmpty"] = true;
        if (prop.constraints.maxLength > 0) p["maxLength"] = prop.constraints.maxLength;
        if (!prop.attributes.empty()) {
            Json attrs = Json::object();
            for (const auto& attr : prop.attributes) {
                attrs[attr.key] = attr.value;
            }
            p["attributes"] = std::move(attrs);
        }
        propsJson[prop.name] = std::move(p);
    }
    schema["properties"] = std::move(propsJson);

    Json methodsJson = Json::array();
    for (const auto& method : allMethods(id, true)) {
        Json params = Json::array();
        for (const auto& param : method.parameters) {
            Json pm{{"name", param.name}, {"description", param.description}, {"optional", param.optional}};
            if (const auto pt = findType(param.typeId)) {
                pm["type"] = pt->name;
            } else {
                pm["typeId"] = param.typeId;
            }
            params.push_back(std::move(pm));
        }
        methodsJson.push_back(Json{{"name", method.name},
                                   {"displayName", method.displayName},
                                   {"description", method.description},
                                   {"isConst", method.isConst},
                                   {"isStatic", method.isStatic},
                                   {"parameters", std::move(params)}});
    }
    schema["methods"] = std::move(methodsJson);
    return schema;
}

Status TypeRegistry::validateRegistry() const {
    std::shared_lock lock(mutex_);
    for (const auto& [id, info] : types_) {
        for (const auto& rel : info->baseTypes) {
            if (types_.find(rel.baseId) == types_.end()) {
                return Status::failure("type '" + info->name + "' references unregistered base TypeId " +
                                       std::to_string(rel.baseId));
            }
            if (isDerivedFromLocked(rel.baseId, id)) {
                return Status::failure("inheritance cycle involving '" + info->name + "'");
            }
        }
        for (const auto& prop : info->properties) {
            if (types_.find(prop.typeId) == types_.end()) {
                return Status::failure("property '" + info->name + "." + prop.name +
                                       "' references unregistered TypeId " + std::to_string(prop.typeId));
            }
        }
        for (const auto& method : info->methods) {
            if (method.returnType != kInvalidTypeId && types_.find(method.returnType) == types_.end()) {
                return Status::failure("method '" + info->name + "." + method.name +
                                       "' references unregistered return TypeId");
            }
            for (const auto& param : method.parameters) {
                if (types_.find(param.typeId) == types_.end()) {
                    return Status::failure("method '" + info->name + "." + method.name +
                                           "' parameter '" + param.name + "' references unregistered TypeId");
                }
            }
        }
    }
    return Status::success();
}

std::string TypeRegistry::diagnostics() const {
    std::shared_lock lock(mutex_);
    std::ostringstream os;
    os << "TypeRegistry{types=" << types_.size() << ", modules=" << moduleOrder_.size() << "}";
    return os.str();
}

void TypeRegistry::clear() {
    std::unique_lock lock(mutex_);
    types_.clear();
    nameIndex_.clear();
    moduleOrder_.clear();
    nextOrder_ = 1;
}

// -----------------------------------------------------------------------------
// Built-in core types
// -----------------------------------------------------------------------------

namespace {

template <typename T>
Status registerPrimitiveIfMissing(TypeRegistry& registry, const char* displayName,
                                  const char* description) {
    if (registry.hasType(typeIdOf<T>())) {
        return Status::success();
    }
    auto res = TypeBuilder<T>()
                   .displayName(displayName)
                   .category("Primitive")
                   .module("core")
                   .description(description)
                   .kind(TypeKind::Primitive)
                   .registerInto(registry);
    return res.status();
}

}  // namespace

Status registerCoreReflectionTypes(TypeRegistry& registry) {
    Status s = registerPrimitiveIfMissing<bool>(registry, "Boolean", "True/false value");
    if (!s) return s;
    s = registerPrimitiveIfMissing<int32_t>(registry, "Int32", "32-bit signed integer");
    if (!s) return s;
    s = registerPrimitiveIfMissing<uint32_t>(registry, "UInt32", "32-bit unsigned integer");
    if (!s) return s;
    s = registerPrimitiveIfMissing<int64_t>(registry, "Int64", "64-bit signed integer");
    if (!s) return s;
    s = registerPrimitiveIfMissing<uint64_t>(registry, "UInt64", "64-bit unsigned integer");
    if (!s) return s;
    s = registerPrimitiveIfMissing<float>(registry, "Float", "32-bit floating-point number");
    if (!s) return s;
    s = registerPrimitiveIfMissing<double>(registry, "Double", "64-bit floating-point number");
    if (!s) return s;
    s = registerPrimitiveIfMissing<std::string>(registry, "String", "UTF-8 string");
    if (!s) return s;

    if (!registry.hasType(typeIdOf<glm::vec2>())) {
        auto r = TypeBuilder<glm::vec2>()
                     .displayName("Vec2")
                     .category("Math")
                     .module("core")
                     .kind(TypeKind::Struct)
                     .property("x", &glm::vec2::x)
                     .property("y", &glm::vec2::y)
                     .registerInto(registry);
        if (!r) return r.status();
    }
    if (!registry.hasType(typeIdOf<glm::vec3>())) {
        auto r = TypeBuilder<glm::vec3>()
                     .displayName("Vec3")
                     .category("Math")
                     .module("core")
                     .kind(TypeKind::Struct)
                     .property("x", &glm::vec3::x)
                     .property("y", &glm::vec3::y)
                     .property("z", &glm::vec3::z)
                     .registerInto(registry);
        if (!r) return r.status();
    }
    if (!registry.hasType(typeIdOf<glm::vec4>())) {
        auto r = TypeBuilder<glm::vec4>()
                     .displayName("Vec4")
                     .category("Math")
                     .module("core")
                     .kind(TypeKind::Struct)
                     .property("x", &glm::vec4::x)
                     .property("y", &glm::vec4::y)
                     .property("z", &glm::vec4::z)
                     .property("w", &glm::vec4::w)
                     .registerInto(registry);
        if (!r) return r.status();
    }
    if (!registry.hasType(typeIdOf<glm::quat>())) {
        auto r = TypeBuilder<glm::quat>()
                     .displayName("Quaternion")
                     .category("Math")
                     .module("core")
                     .kind(TypeKind::Struct)
                     .property("w", &glm::quat::w)
                     .property("x", &glm::quat::x)
                     .property("y", &glm::quat::y)
                     .property("z", &glm::quat::z)
                     .registerInto(registry);
        if (!r) return r.status();
    }

    BURHAN_DEBUG(kTag, "core reflection primitives registered (" << registry.typeCount() << " types)");
    return Status::success();
}

}  // namespace burhan::reflect
