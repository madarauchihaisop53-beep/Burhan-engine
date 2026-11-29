package com.burhan.engine.nativebridge

import android.content.res.AssetManager

/**
 * Raw JNI surface, one-to-one with `app/src/main/cpp/editor_bridge/jni_bridge.cpp`.
 *
 * Every call returns a JSON string. The Kotlin layer never interprets engine state itself:
 * it parses these documents and renders them, so the editor UI can never disagree with the
 * native scene graph.
 */
object BurhanNative {

    /** True once `libburhan_engine.so` has been loaded for this process. */
    @Volatile
    var loaded: Boolean = false
        private set

    /** Loads the native library; returns false when the ABI is missing from the APK. */
    fun load(): Boolean {
        if (loaded) return true
        return try {
            System.loadLibrary("burhan_engine")
            loaded = true
            true
        } catch (error: UnsatisfiedLinkError) {
            android.util.Log.e("BurhanNative", "native library unavailable for this ABI", error)
            false
        }
    }

    external fun nativeCreateEngine(assets: AssetManager, projectDirectory: String): Long
    external fun nativeDestroyEngine(handle: Long)

    external fun nativeSurfaceCreated(handle: Long, width: Int, height: Int): String
    external fun nativeSurfaceChanged(handle: Long, width: Int, height: Int): String
    external fun nativeSurfaceDestroyed(handle: Long): String

    external fun nativeRenderFrame(handle: Long, deltaSeconds: Double): String
    external fun nativeCommand(handle: Long, commandJson: String): String
    external fun nativeViewportEvent(handle: Long, eventJson: String): String
    external fun nativeLogs(handle: Long, sinceSeq: Long, limit: Int): String

    external fun nativeVersion(): String
}
