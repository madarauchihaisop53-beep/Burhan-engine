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

EngineContext* asContext(jlong handle) { return reinterpret_cast<EngineContext*>(handle); }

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
    auto* context = new EngineContext();
    context->projectFs = std::make_unique<DiskFileSystem>(toStdString(env, projectDirectory));
    context->assetFs = std::make_unique<AndroidAssetFileSystem>(manager);
    const Json result = context->bridge.createEngine(context->assetFs.get(), context->projectFs.get());
    if (!result.value("ok", false)) {
        BURHAN_ERROR("JNI", "engine creation failed: " << result.value("error", std::string("unknown")));
        delete context;
        return 0;
    }
    return reinterpret_cast<jlong>(context);
}

JNIEXPORT void JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeDestroyEngine(
    JNIEnv*, jclass, jlong handle) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
        return;
    }
    context->bridge.session()->shutdown();
    delete context;
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeSurfaceCreated(
    JNIEnv* env, jclass, jlong handle, jint width, jint height) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
        return toJString(env, failure("engine not created"));
    }
    const Json result = context->bridge.surfaceCreated(static_cast<int>(width), static_cast<int>(height),
                                                       &burhan::androidGlProcLoader, "egl");
    return toJString(env, result);
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeSurfaceChanged(
    JNIEnv* env, jclass, jlong handle, jint width, jint height) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.surfaceChanged(static_cast<int>(width), static_cast<int>(height)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeSurfaceDestroyed(
    JNIEnv* env, jclass, jlong handle) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.surfaceDestroyed());
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeRenderFrame(
    JNIEnv* env, jclass, jlong handle, jdouble deltaSeconds) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.renderFrame(static_cast<double>(deltaSeconds)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeCommand(
    JNIEnv* env, jclass, jlong handle, jstring commandJson) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.command(toStdString(env, commandJson)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeViewportEvent(
    JNIEnv* env, jclass, jlong handle, jstring eventJson) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
        return toJString(env, failure("engine not created"));
    }
    return toJString(env, context->bridge.viewportEvent(toStdString(env, eventJson)));
}

JNIEXPORT jstring JNICALL Java_com_burhan_engine_nativebridge_BurhanNative_nativeLogs(
    JNIEnv* env, jclass, jlong handle, jlong sinceSeq, jint limit) {
    EngineContext* context = asContext(handle);
    if (context == nullptr) {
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
