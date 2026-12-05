// JNI surface for the Kotlin editor.
//
// Deliberately thin: it converts Java strings into the native bridge and back.
// Every method here has a host-side counterpart in NativeBridge, which is covered by
// tests/test_native_bridge.cpp, so the Android build cannot drift from tested code.
#include "editor_bridge/jni_bridge.hpp"

#if defined(__ANDROID__)

#include <android/asset_manager_jni.h>
#include <jni.h>

#include <memory>
#include <string>

#include "core/json.hpp"
#include "core/log.hpp"
#include "editor_bridge/engine_handle_registry.hpp"
#include "editor_bridge/native_bridge.hpp"
#include "platform/android_platform.hpp"

namespace {

using burhan::AndroidAssetFileSystem;
using burhan::DiskFileSystem;
using burhan::Json;
using burhan::NativeBridge;

// Owns the file systems so the bridge only ever holds raw pointers to them.
struct EngineContext {
    std::unique_ptr<DiskFileSystem> projectFs;
    std::unique_ptr<AndroidAssetFileSystem> assetFs;
    NativeBridge bridge;
};

// Engines are owned by a registry and addressed by an opaque, never-reused id. A call on a stale or
// destroyed handle gets an empty lease instead of a dangling pointer, and a destroy waits for every
// call already in flight (for example a render on the GL thread) before the engine is freed.
using ContextRegistry = burhan::HandleRegistry<EngineContext>;
using ContextLease = ContextRegistry::Lease;

ContextRegistry& contexts() {
    static ContextRegistry registry;
    return registry;
}

ContextLease leaseContext(jlong handle) {
    return contexts().acquire(static_cast<ContextRegistry::Id>(handle));
}

std::string toStdString(JNIEnv* env, jstring value) {
    if (value == nullptr) {
        return {};
    }
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string result = chars != nullptr ? chars : "";
    if (chars != nullptr) {
        env->ReleaseStringUTFChars(value, chars);
    }
    return result;
}

jstring toJString(JNIEnv* env, const Json& json) { return env->NewStringUTF(json.dump().c_str()); }

jstring toJString(JNIEnv* env, const std::string& text) { return env->NewStringUTF(text.c_str()); }

Json failure(const char* message) { return Json{{"ok", false}, {"error", message}}; }

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeCreateEngine(
    JNIEnv* env, jclass, jobject assetManager, jstring projectDirectory) {
    burhan::installAndroidLogSink();
    AAssetManager* manager = AAssetManager_fromJava(env, assetManager);
    if (manager == nullptr) {
        BURHAN_ERROR("JNI", "AAssetManager unavailable");
        return 0;
    }
    auto owned = std::make_unique<EngineContext>();
    owned->projectFs = std::make_unique<DiskFileSystem>(toStdString(env, projectDirectory));
    owned->assetFs = std::make_unique<AndroidAssetFileSystem>(manager);
    const Json result = owned->bridge.createEngine(owned->assetFs.get(), owned->projectFs.get());
    if (!result.value("ok", false)) {
        BURHAN_ERROR("JNI", "engine creation failed: " << result.value("error", std::string("unknown")));
        return 0;  // `owned` frees the half-built context
    }
    return static_cast<jlong>(contexts().insert(std::move(owned)));
}

JNIEXPORT void JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeDestroyEngine(
    JNIEnv*, jclass, jlong handle) {
    // Blocks until in-flight calls on this handle finish. Destroying the context runs the bridge and
    // session destructors, which shut the engine down before its file systems are released.
    contexts().destroy(static_cast<ContextRegistry::Id>(handle));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeSurfaceCreated(
    JNIEnv* env, jclass, jlong handle, jint width, jint height) {
    ContextLease context = leaseContext(handle);
    if (!context) {
        return toJString(env, failure("engine not created"));
    }
    const Json result = context->bridge.surfaceCreated(static_cast<int>(width), static_cast<int>(height),
                                                       &burhan::androidGlProcLoader, "egl");
    return toJString(env, result);
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeSurfaceChanged(
    JNIEnv* env, jclass, jlong handle, jint width, jint height) {
    ContextLease context = leaseContext(handle);
    if (!context) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.surfaceChanged(static_cast<int>(width), static_cast<int>(height)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeSurfaceDestroyed(
    JNIEnv* env, jclass, jlong handle) {
    ContextLease context = leaseContext(handle);
    if (!context) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.surfaceDestroyed());
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeRenderFrame(
    JNIEnv* env, jclass, jlong handle, jdouble deltaSeconds) {
    ContextLease context = leaseContext(handle);
    if (!context) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.renderFrame(static_cast<double>(deltaSeconds)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeCommand(
    JNIEnv* env, jclass, jlong handle, jstring commandJson) {
    ContextLease context = leaseContext(handle);
    if (!context) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.command(toStdString(env, commandJson)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeViewportEvent(
    JNIEnv* env, jclass, jlong handle, jstring eventJson) {
    ContextLease context = leaseContext(handle);
    if (!context) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.viewportEvent(toStdString(env, eventJson)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeLogs(
    JNIEnv* env, jclass, jlong handle, jlong sinceSeq, jint limit) {
    ContextLease context = leaseContext(handle);
    if (!context) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.logs(static_cast<uint64_t>(sinceSeq), static_cast<int>(limit)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeVersion(
    JNIEnv* env, jclass) {
    return toJString(env, std::string(burhan::kEngineName) + " " + burhan::engineVersionString());
}

}  // extern "C"

#endif  // __ANDROID__
