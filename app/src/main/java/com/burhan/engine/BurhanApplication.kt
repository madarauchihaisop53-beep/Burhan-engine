package com.burhan.engine

import android.app.Application

/**
 * Process-wide entry point.
 *
 * The native library is loaded lazily by [com.burhan.engine.nativebridge.BurhanNative] when the
 * editor opens a project, so a device without the correct ABI fails at open-project time with a
 * readable message instead of crashing during application startup.
 */
class BurhanApplication : Application() {

    override fun onCreate() {
        super.onCreate()
        instance = this
    }

    companion object {
        lateinit var instance: BurhanApplication
            private set
    }
}
