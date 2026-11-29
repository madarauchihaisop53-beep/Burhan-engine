// Android platform services: packaged assets, logcat sink, EGL entry points.
#pragma once

#include <string>
#include <vector>

#include "platform/file_system.hpp"

#if defined(__ANDROID__)
#include <android/asset_manager.h>
#endif

namespace burhan {

#if defined(__ANDROID__)
// Read-only FileSystem backed by the APK's assets/ directory (AAssetManager).
class AndroidAssetFileSystem : public FileSystem {
public:
    explicit AndroidAssetFileSystem(AAssetManager* manager);

    bool exists(const std::string& path) const override;
    bool readText(const std::string& path, std::string* out) const override;
    bool readBinary(const std::string& path, std::vector<uint8_t>* out) const override;
    // Packaged assets are read-only: writes always fail so callers cannot silently
    // lose data into a non-writable location.
    bool writeText(const std::string&, const std::string&) override { return false; }
    bool writeBinary(const std::string&, const std::vector<uint8_t>&) override { return false; }
    bool createDirectories(const std::string&) override { return false; }
    std::vector<std::string> list(const std::string& path) const override;
    std::string describe() const override { return "android-assets"; }

private:
    AAssetManager* manager_ = nullptr;
};

void installAndroidLogSink();
void* androidGlProcLoader(const char* name);
#endif

}  // namespace burhan
