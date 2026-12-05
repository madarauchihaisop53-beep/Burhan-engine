#include "editor_bridge/native_bridge.hpp"

#include <vector>

#include "core/log.hpp"
#include "core/version.hpp"

namespace burhan {
namespace {
constexpr const char* kTag = "Bridge";
}  // namespace

NativeBridge::NativeBridge() = default;
NativeBridge::~NativeBridge() = default;

Json NativeBridge::notCreated() const {
    return Json{{"ok", false}, {"error", "engine not created"}};
}

Json NativeBridge::createEngine(FileSystem* assetFiles, FileSystem* projectFiles) {
    if (assetFiles == nullptr || projectFiles == nullptr) {
        return Json{{"ok", false}, {"error", "asset and project file systems are required"}};
    }
    if (session_ != nullptr) {
        // Replacing a live session would destroy an engine that other calls may still be using.
        return Json{{"ok", false}, {"error", "engine already created"}};
    }
    session_ = std::make_unique<EditorSession>();
    EngineConfig config;
    config.assetFiles = assetFiles;
    config.projectFiles = projectFiles;
    const Status status = session_->initialize(config);
    if (!status) {
        BURHAN_ERROR(kTag, "engine initialize failed: " << status.error);
        session_.reset();
        return Json{{"ok", false}, {"error", status.error}};
    }
    BURHAN_INFO(kTag, "engine " << kEngineVersion << " created in " << projectFiles->describe());
    return Json{{"ok", true}, {"version", kEngineVersion}, {"project", projectFiles->describe()}};
}

Json NativeBridge::surfaceCreated(int width, int height, GlProcLoader loader, const char* label) {
    if (session_ == nullptr) {
        return notCreated();
    }
    if (loader == nullptr) {
        return Json{{"ok", false}, {"error", "no GL proc loader supplied"}};
    }
    if (!loadGlApi(&gl_, loader)) {
        int missingCount = 0;
        const char* firstMissing = nullptr;
        gl_.missing(&missingCount, &firstMissing);
        const std::string error = std::string("OpenGL ES 3.0 entry points missing (") +
                                  std::to_string(missingCount) + ", first: " +
                                  (firstMissing != nullptr ? firstMissing : "?") + ")";
        BURHAN_ERROR(kTag, error);
        return Json{{"ok", false}, {"error", error}, {"missing", missingCount}};
    }
    session_->resizeViewport(width, height);
    const Status status = session_->initializeGraphics(gl_);
    if (!status) {
        BURHAN_ERROR(kTag, "graphics init failed: " << status.error);
        return Json{{"ok", false}, {"error", status.error}};
    }
    const GlDeviceInfo info = queryGlDeviceInfo(gl_);
    BURHAN_INFO(kTag, "GL ready via " << (label != nullptr ? label : "loader") << ": " << info.renderer);
    return Json{{"ok", true},
                {"glVersion", info.version},
                {"vendor", info.vendor},
                {"renderer", info.renderer},
                {"maxTextureSize", info.maxTextureSize},
                {"loader", label != nullptr ? label : ""}};
}

Json NativeBridge::surfaceChanged(int width, int height) {
    if (session_ == nullptr) {
        return notCreated();
    }
    session_->resizeViewport(width, height);
    return Json{{"ok", true}, {"width", width}, {"height", height}};
}

Json NativeBridge::surfaceDestroyed() {
    if (session_ == nullptr) {
        return notCreated();
    }
    session_->shutdownGraphics();
    return Json{{"ok", true}};
}

Json NativeBridge::renderFrame(double deltaSeconds) {
    if (session_ == nullptr) {
        return Json{{"ready", false}, {"error", "engine not created"}};
    }
    return session_->renderFrame(deltaSeconds);
}

Json NativeBridge::command(const std::string& json) {
    if (session_ == nullptr) {
        return notCreated();
    }
    const Json parsed = parseJsonOr(json, Json());
    if (parsed.is_discarded() || !parsed.is_object()) {
        return Json{{"ok", false}, {"error", "invalid JSON command"}};
    }
    return session_->handleCommand(parsed);
}

Json NativeBridge::viewportEvent(const std::string& json) {
    if (session_ == nullptr) {
        return notCreated();
    }
    const Json parsed = parseJsonOr(json, Json());
    if (parsed.is_discarded() || !parsed.is_object()) {
        return Json{{"ok", false}, {"error", "invalid JSON event"}};
    }
    return session_->viewportEvent(parsed);
}

Json NativeBridge::logs(uint64_t sinceSequence, int limit) const {
    const auto entries = Logger::instance().entriesAfter(sinceSequence, static_cast<size_t>(limit));
    Json lines = Json::array();
    for (const auto& entry : entries) {
        lines.push_back(Json{{"seq", entry.seq},
                             {"time", entry.time},
                             {"level", logLevelName(entry.level)},
                             {"tag", entry.tag},
                             {"message", entry.message}});
    }
    return Json{{"lastSeq", Logger::instance().lastSeq()}, {"entries", lines}};
}

}  // namespace burhan
