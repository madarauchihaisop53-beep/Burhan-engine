// Single JSON header alias plus the helpers the engine uses when talking to Kotlin,
// to the AI tool layer and to on-disk project files.
#pragma once

#include <string>

#include <nlohmann/json.hpp>  // vendored: third_party/nlohmann/json.hpp

namespace burhan {

using Json = nlohmann::json;

template <class T>
T jsonValue(const Json& object, const char* key, T fallback) {
    if (!object.is_object()) {
        return fallback;
    }
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) {
        return fallback;
    }
    try {
        return it->get<T>();
    } catch (...) {
        return fallback;
    }
}

inline Json parseJsonOr(const std::string& text, const Json& fallback) {
    Json parsed = Json::parse(text, nullptr, false);
    if (parsed.is_discarded()) {
        return fallback;
    }
    return parsed;
}

}  // namespace burhan
