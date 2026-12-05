#include "core/reflect.hpp"

#include <algorithm>
#include <sstream>
#include <utility>

#include "core/log.hpp"

namespace burhan {
namespace {
constexpr const char* kTag = "reflect";
}

std::string Value::typeName() const {
    if (std::holds_alternative<std::monostate>(data)) return "empty";
    if (std::holds_alternative<bool>(data)) return "bool";
    if (std::holds_alternative<int64_t>(data)) return "int";
    if (std::holds_alternative<double>(data)) return "float";
    if (std::holds_alternative<std::string>(data)) return "string";
    if (std::holds_alternative<Vec3Value>(data)) return "vec3";
    return "color";
}

std::string Value::toString() const {
    if (std::holds_alternative<std::monostate>(data)) return "";
    if (std::holds_alternative<bool>(data)) return std::get<bool>(data) ? "true" : "false";
    if (std::holds_alternative<int64_t>(data)) return std::to_string(std::get<int64_t>(data));
    if (std::holds_alternative<double>(data)) {
        std::ostringstream os;
        os << std::get<double>(data);
        return os.str();
    }
    if (std::holds_alternative<std::string>(data)) return std::get<std::string>(data);
    if (std::holds_alternative<Vec3Value>(data)) {
        const Vec3Value& v = std::get<Vec3Value>(data);
        std::ostringstream os;
        os << "(" << v[0] << ", " << v[1] << ", " << v[2] << ")";
        return os.str();
    }
    const ColorValue& v = std::get<ColorValue>(data);
    std::ostringstream os;
    os << "(" << v[0] << ", " << v[1] << ", " << v[2] << ", " << v[3] << ")";
    return os.str();
}

const char* propertyTypeName(PropertyType type) {
    switch (type) {
        case PropertyType::Unknown: return "unknown";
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
    }
    return "unknown";
}

const PropertyInfo* TypeInfo::findProperty(const std::string& name) const {
    for (const auto& property : properties) {
        if (property.name == name) {
            return &property;
        }
    }
    return nullptr;
}

const MethodInfo* TypeInfo::findMethod(const std::string& name) const {
    for (const auto& method : methods) {
        if (method.name == name) {
            return &method;
        }
    }
    return nullptr;
}

TypeRegistry::TypeRegistry() = default;
TypeRegistry::~TypeRegistry() = default;

void TypeRegistry::setErrorReporter(ErrorReporter* reporter) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    reporter_ = reporter;
}

void TypeRegistry::reportError(const Error& error) {
    ErrorReporter* reporter = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        reporter = reporter_;
    }
    if (reporter != nullptr) {
        reporter->report(error);
    } else {
        Logger::instance().write(severityToLogLevel(error.severity),
                                 error.subsystem.empty() ? kTag : error.subsystem.c_str(),
                                 error.toString());
    }
}

Result<TypeId> TypeRegistry::registerType(const TypeInfo& info) {
    return registerTypeImpl(info, std::type_index(typeid(void)));
}

Result<TypeId> TypeRegistry::registerTypeImpl(const TypeInfo& info, const std::type_index& cppType) {
    if (info.name.empty()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Reflection,
                                        Severity::Error, "type name must not be empty", "reflect");
        reportError(error);
        return Result<TypeId>::failure(error);
    }
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (nameToId_.find(info.name) != nameToId_.end()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::AlreadyExists, ErrorCategory::Reflection, Severity::Error,
                                        "type '" + info.name + "' is already registered", "reflect");
        reportError(error);
        return Result<TypeId>::failure(error);
    }
    if (info.id != kInvalidTypeId && types_.find(info.id) != types_.end()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::AlreadyExists, ErrorCategory::Reflection, Severity::Error,
                                        "type id " + std::to_string(info.id) + " is already registered", "reflect");
        reportError(error);
        return Result<TypeId>::failure(error);
    }
    const bool hasCppType = cppType != std::type_index(typeid(void));
    if (hasCppType && cppToId_.find(cppType) != cppToId_.end()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::AlreadyExists, ErrorCategory::Reflection, Severity::Error,
                                        "C++ type for '" + info.name + "' is already registered", "reflect");
        reportError(error);
        return Result<TypeId>::failure(error);
    }
    // Validate properties/methods/bases before storing anything.
    for (size_t i = 0; i < info.properties.size(); ++i) {
        if (info.properties[i].name.empty()) {
            Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Reflection,
                                            Severity::Error,
                                            "type '" + info.name + "' has a property with an empty name",
                                            "reflect");
            reportError(error);
            return Result<TypeId>::failure(error);
        }
        for (size_t j = i + 1; j < info.properties.size(); ++j) {
            if (info.properties[i].name == info.properties[j].name) {
                Error error = BURHAN_MAKE_ERROR(ErrorCode::ValidationError, ErrorCategory::Reflection,
                                                Severity::Error,
                                                "type '" + info.name + "' has duplicate property '" +
                                                    info.properties[i].name + "'",
                                                "reflect");
                reportError(error);
                return Result<TypeId>::failure(error);
            }
        }
    }
    for (size_t i = 0; i < info.methods.size(); ++i) {
        for (size_t j = i + 1; j < info.methods.size(); ++j) {
            if (info.methods[i].name == info.methods[j].name) {
                Error error = BURHAN_MAKE_ERROR(ErrorCode::ValidationError, ErrorCategory::Reflection,
                                                Severity::Error,
                                                "type '" + info.name + "' has duplicate method '" +
                                                    info.methods[i].name + "'",
                                                "reflect");
                reportError(error);
                return Result<TypeId>::failure(error);
            }
        }
    }
    for (TypeId base : info.bases) {
        if (base == info.id && info.id != kInvalidTypeId) {
            Error error = BURHAN_MAKE_ERROR(ErrorCode::ValidationError, ErrorCategory::Reflection,
                                            Severity::Error,
                                            "type '" + info.name + "' cannot be its own base", "reflect");
            reportError(error);
            return Result<TypeId>::failure(error);
        }
        if (types_.find(base) == types_.end()) {
            Error error = BURHAN_MAKE_ERROR(ErrorCode::DependencyError, ErrorCategory::Reflection,
                                            Severity::Error,
                                            "type '" + info.name + "' lists unregistered base id " +
                                                std::to_string(base),
                                            "reflect");
            reportError(error);
            return Result<TypeId>::failure(error);
        }
    }

    TypeInfo stored = info;
    if (stored.id == kInvalidTypeId) {
        stored.id = nextId_++;
    } else if (stored.id >= nextId_) {
        nextId_ = stored.id + 1;
    }
    const TypeId id = stored.id;
    nameToId_[stored.name] = id;
    if (hasCppType) {
        cppToId_[cppType] = id;
    }
    types_[id] = std::make_unique<TypeInfo>(std::move(stored));
    return Result<TypeId>::success(id);
}

Result<void> TypeRegistry::registerModule(const std::string& moduleName,
                                          std::function<Result<void>(TypeRegistry&)> fn) {
    if (moduleName.empty()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Reflection,
                                        Severity::Error, "module name must not be empty", "reflect");
        reportError(error);
        return Result<void>::failure(error);
    }
    if (!fn) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Reflection,
                                        Severity::Error, "module registration function must not be empty",
                                        "reflect");
        reportError(error);
        return Result<void>::failure(error);
    }
    return fn(*this);
}

const TypeInfo* TypeRegistry::findById(TypeId id) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = types_.find(id);
    return it == types_.end() ? nullptr : it->second.get();
}

const TypeInfo* TypeRegistry::findByName(const std::string& name) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = nameToId_.find(name);
    if (it == nameToId_.end()) {
        return nullptr;
    }
    auto found = types_.find(it->second);
    return found == types_.end() ? nullptr : found->second.get();
}

bool TypeRegistry::isDerivedFrom(TypeId derived, TypeId base) const {
    if (derived == kInvalidTypeId || base == kInvalidTypeId) {
        return false;
    }
    if (derived == base) {
        return true;
    }
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    // BFS over direct bases (transitive closure).
    std::vector<TypeId> frontier;
    auto start = types_.find(derived);
    if (start == types_.end()) {
        return false;
    }
    frontier = start->second->bases;
    std::vector<TypeId> visited;
    while (!frontier.empty()) {
        TypeId current = frontier.back();
        frontier.pop_back();
        if (current == base) {
            return true;
        }
        if (std::find(visited.begin(), visited.end(), current) != visited.end()) {
            continue;
        }
        visited.push_back(current);
        auto it = types_.find(current);
        if (it != types_.end()) {
            for (TypeId next : it->second->bases) {
                frontier.push_back(next);
            }
        }
    }
    return false;
}

bool TypeRegistry::isDerivedFrom(const std::string& derived, const std::string& base) const {
    const TypeInfo* derivedInfo = findByName(derived);
    const TypeInfo* baseInfo = findByName(base);
    if (derivedInfo == nullptr || baseInfo == nullptr) {
        return false;
    }
    return isDerivedFrom(derivedInfo->id, baseInfo->id);
}

std::vector<TypeInfo> TypeRegistry::allTypes() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<TypeInfo> out;
    out.reserve(types_.size());
    for (const auto& entry : types_) {
        out.push_back(*entry.second);
    }
    std::sort(out.begin(), out.end(), [](const TypeInfo& a, const TypeInfo& b) { return a.id < b.id; });
    return out;
}

std::vector<TypeInfo> TypeRegistry::typesInModule(const std::string& module) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<TypeInfo> out;
    for (const auto& entry : types_) {
        if (entry.second->module == module) {
            out.push_back(*entry.second);
        }
    }
    std::sort(out.begin(), out.end(), [](const TypeInfo& a, const TypeInfo& b) { return a.id < b.id; });
    return out;
}

size_t TypeRegistry::typeCount() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return types_.size();
}

bool TypeRegistry::unregisterType(TypeId id) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = types_.find(id);
    if (it == types_.end()) {
        return false;
    }
    // Dependents must go first: refuse while another type lists us as a base.
    for (const auto& entry : types_) {
        if (entry.first == id) {
            continue;
        }
        for (TypeId base : entry.second->bases) {
            if (base == id) {
                return false;
            }
        }
    }
    nameToId_.erase(it->second->name);
    // Drop the C++ mapping for this id (there is at most one).
    for (auto cppIt = cppToId_.begin(); cppIt != cppToId_.end();) {
        if (cppIt->second == id) {
            cppIt = cppToId_.erase(cppIt);
        } else {
            ++cppIt;
        }
    }
    types_.erase(it);
    return true;
}

void TypeRegistry::clear() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    types_.clear();
    nameToId_.clear();
    cppToId_.clear();
}

std::string TypeRegistry::diagnostics() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::ostringstream os;
    os << "TypeRegistry{types=" << types_.size() << "}";
    return os.str();
}

TypeRegistry& TypeRegistry::global() {
    static TypeRegistry registry;
    return registry;
}

}  // namespace burhan
