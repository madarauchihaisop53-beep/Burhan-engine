// Android-specific platform glue: packaged-asset file system, logcat sink and the
// EGL entry-point resolver. Compiled only for Android (see CMakeLists.txt).
#include "platform/android_platform.hpp"

#if defined(__ANDROID__)

#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <dlfcn.h>
#include <EGL/egl.h>

#include <cstdint>
#include <cstring>

#include "core/log.hpp"

namespace burhan {

AndroidAssetFileSystem::AndroidAssetFileSystem(AAssetManager* manager) : manager_(manager) {}

bool AndroidAssetFileSystem::exists(const std::string& path) const {
    if (manager_ == nullptr || path.empty()) {
        return false;
    }
    AAsset* asset = AAssetManager_open(manager_, path.c_str(), AASSET_MODE_UNKNOWN);
    if (asset == nullptr) {
        return false;
    }
    AAsset_close(asset);
    return true;
}

bool AndroidAssetFileSystem::readBinary(const std::string& path, std::vector<uint8_t>* out) const {
    if (manager_ == nullptr) {
        return false;
    }
    AAsset* asset = AAssetManager_open(manager_, path.c_str(), AASSET_MODE_BUFFER);
    if (asset == nullptr) {
        return false;
    }
    const int64_t length = static_cast<int64_t>(AAsset_getLength(asset));
    if (out != nullptr) {
        out->resize(static_cast<size_t>(length));
        if (length > 0) {
            const int read = AAsset_read(asset, out->data(), static_cast<size_t>(length));
            if (read < 0) {
                AAsset_close(asset);
                out->clear();
                return false;
            }
            out->resize(static_cast<size_t>(read));
        }
    }
    AAsset_close(asset);
    return true;
}

bool AndroidAssetFileSystem::readText(const std::string& path, std::string* out) const {
    std::vector<uint8_t> bytes;
    if (!readBinary(path, &bytes)) {
        return false;
    }
    if (out != nullptr) {
        out->assign(bytes.begin(), bytes.end());
    }
    return true;
}

std::vector<std::string> AndroidAssetFileSystem::list(const std::string& path) const {
    std::vector<std::string> entries;
    if (manager_ == nullptr) {
        return entries;
    }
    AAssetDir* dir = AAssetManager_openDir(manager_, path.c_str());
    if (dir == nullptr) {
        return entries;
    }
    while (const char* name = AAssetDir_getNextFileName(dir)) {
        entries.emplace_back(name);
    }
    AAssetDir_close(dir);
    return entries;
}

void installAndroidLogSink() {
    Logger::instance().setPlatformSink([](LogLevel level, const char* tag, const std::string& message) {
        int priority = ANDROID_LOG_INFO;
        switch (level) {
            case LogLevel::Trace: priority = ANDROID_LOG_VERBOSE; break;
            case LogLevel::Debug: priority = ANDROID_LOG_DEBUG; break;
            case LogLevel::Info: priority = ANDROID_LOG_INFO; break;
            case LogLevel::Warn: priority = ANDROID_LOG_WARN; break;
            case LogLevel::Error: priority = ANDROID_LOG_ERROR; break;
        }
        __android_log_print(priority, "BurhanEngine", "[%s] %s", tag, message.c_str());
    });
}

namespace {
// eglGetProcAddress does not resolve every core ES 3.0 symbol on all drivers, so the
// GLES library handle is kept as a fallback for the remainder.
void* glesLibrary() {
    static void* handle = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        handle = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
    }
    return handle;
}
}  // namespace

void* androidGlProcLoader(const char* name) {
    void* symbol = reinterpret_cast<void*>(eglGetProcAddress(name));
    if (symbol != nullptr) {
        return symbol;
    }
    void* library = glesLibrary();
    if (library == nullptr) {
        return nullptr;
    }
    return dlsym(library, name);
}

}  // namespace burhan

#endif  // __ANDROID__
