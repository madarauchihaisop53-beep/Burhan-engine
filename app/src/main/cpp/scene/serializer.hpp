// Scene (de)serialization to the BURHAN project JSON format.
//
// Format notes:
//   * ids are 16 hex chars so they survive JSON round trips exactly;
//   * transforms store euler degrees (human editable) and are rebuilt as quaternions;
//   * hierarchy is stored through parent links and rebuilt on load;
//   * the format is versioned so future migrations are explicit.
#pragma once

#include <string>

#include "core/json.hpp"
#include "core/result.hpp"
#include "platform/file_system.hpp"
#include "scene/scene.hpp"

namespace burhan {

class SceneSerializer {
public:
    static constexpr int kFormatVersion = 1;

    static Json toJson(const Scene& scene);
    static Status fromJson(Scene* scene, const Json& json);

    static Status save(const Scene& scene, FileSystem& fs, const std::string& path);
    static Status load(Scene* scene, FileSystem& fs, const std::string& path);
};

}  // namespace burhan
