#include "rendering/gl_api.hpp"

#include <cstring>

namespace burhan {

bool loadGlApi(GlApi* api, GlProcLoader loader) {
    if (api == nullptr || loader == nullptr) {
        return false;
    }
    bool allResolved = true;
#define BURHAN_LOAD(name)                                                                    \
    api->name = reinterpret_cast<decltype(api->name)>(loader("gl" #name));                    \
    if (api->name == nullptr) {                                                              \
        allResolved = false;                                                                 \
    }
    BURHAN_GL_FUNCTION_LIST(BURHAN_LOAD)
#undef BURHAN_LOAD
    return allResolved;
}

bool GlApi::complete() const {
    int count = 0;
    const char* first = nullptr;
    this->missing(&count, &first);
    return count == 0;
}

void GlApi::missing(int* count, const char** firstMissing) const {
    int missingCount = 0;
    const char* first = nullptr;
#define BURHAN_CHECK(name)                     \
    if (this->name == nullptr) {               \
        if (first == nullptr) {                \
            first = "gl" #name;                \
        }                                      \
        ++missingCount;                        \
    }
    BURHAN_GL_FUNCTION_LIST(BURHAN_CHECK)
#undef BURHAN_CHECK
    if (count != nullptr) {
        *count = missingCount;
    }
    if (firstMissing != nullptr) {
        *firstMissing = first;
    }
}

namespace {
std::string glString(const gl::Ubyte* s) {
    if (s == nullptr) {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(s));
}
}  // namespace

GlDeviceInfo queryGlDeviceInfo(const GlApi& api) {
    GlDeviceInfo info;
    if (api.GetString == nullptr) {
        return info;
    }
    info.vendor = glString(api.GetString(gl::kVendor));
    info.renderer = glString(api.GetString(gl::kRenderer));
    info.version = glString(api.GetString(gl::kVersion));
    if (api.GetIntegerv != nullptr) {
        gl::Int maxSize = 0;
        api.GetIntegerv(gl::kMaxTextureSize, &maxSize);
        info.maxTextureSize = maxSize;
    }
    info.valid = !info.version.empty();
    return info;
}

}  // namespace burhan
