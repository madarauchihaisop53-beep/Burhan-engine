// NativeBridge: the platform independent half of the JNI surface.
//
// The JNI layer (jni_bridge.cpp) only marshals strings and handles. Everything it
// does is funnelled through this class, which is compiled and unit tested on the
// host against the mock GL implementation. If Kotlin can call it, a test can too.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "core/json.hpp"
#include "editor_bridge/editor_session.hpp"
#include "platform/file_system.hpp"
#include "rendering/gl_api.hpp"

namespace burhan {

class NativeBridge {
public:
    NativeBridge();
    ~NativeBridge();

    NativeBridge(const NativeBridge&) = delete;
    NativeBridge& operator=(const NativeBridge&) = delete;

    // Creates the engine inside `projectFiles`; assets come from `assetFiles`
    // (the APK asset manager on Android, a directory in tests).
    Json createEngine(FileSystem* assetFiles, FileSystem* projectFiles);

    // Called from GLSurfaceView.onSurfaceCreated. `loader` resolves the ES 3.0 entry
    // points for the freshly created context; `label` names the loader in errors.
    Json surfaceCreated(int width, int height, GlProcLoader loader, const char* label);
    Json surfaceChanged(int width, int height);
    Json surfaceDestroyed();

    Json renderFrame(double deltaSeconds);

    Json command(const std::string& json);
    Json viewportEvent(const std::string& json);
    Json logs(uint64_t sinceSequence, int limit) const;

    bool created() const { return session_ != nullptr; }
    bool graphicsReady() const { return session_ != nullptr && session_->graphicsReady(); }
    EditorSession* session() { return session_.get(); }

private:
    Json notCreated() const;

    std::unique_ptr<EditorSession> session_;
    GlApi gl_;
};

}  // namespace burhan
