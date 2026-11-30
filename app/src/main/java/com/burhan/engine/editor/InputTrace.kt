package com.burhan.engine.editor

import android.util.Log

/**
 * Boundary tracer for input and command handling.
 *
 * A lost tap has three possible graves: the system (before Compose), the editor's command
 * dispatch, or the native round trip. This object puts one line at each boundary so a device log
 * identifies which one is responsible:
 *
 * ```
 * $ adb shell setprop log.tag.BurhanInput DEBUG
 * $ adb logcat -s BurhanInput
 * ```
 *
 * Reading the log:
 * * no `tap` line for a press the user made  → the touch never reached Compose (system bars,
 *   another window, or a scrim on top);
 * * `tap` but no `queued` / `dropped`        → a ViewModel bug between callback and dispatch;
 * * `queued` but no `reply`                   → the GL thread never ran the command;
 * * `reply ok=false …`                        → the engine rejected it (message shown to the user).
 *
 * All calls are no-ops unless the tag is enabled: `Log.isLoggable` returns false in release with
 * the default level, so this costs one property read per event.
 */
object InputTrace {

    const val TAG = "BurhanInput"

    fun enabled(): Boolean = Log.isLoggable(TAG, Log.DEBUG)

    /** A chatty-chip press that actually reached Compose. [yInWindow] is its centre, in px. */
    fun tap(control: String, xInWindow: Float? = null, yInWindow: Float? = null) {
        if (!enabled()) return
        Log.d(TAG, "tap '$control' at x=${xInWindow ?: -1f} y=${yInWindow ?: -1f} (window px)")
    }

    /**
     * Layout facts, so a tap line can be compared with the area owned by the system.
     *
     * Only the vertical insets are logged: they are what the status bar and the navigation bar
     * occupy, and they are the strips that used to swallow taps.
     */
    fun layout(shellWidthPx: Int, shellHeightPx: Int, insetTopPx: Int, insetBottomPx: Int) {
        if (!enabled()) return
        Log.d(TAG, "layout shell=${shellWidthPx}x${shellHeightPx}px insets t=$insetTopPx b=$insetBottomPx px")
    }

    /** A command left the ViewModel for the GL thread. */
    fun commandQueued(command: String) {
        if (!enabled()) return
        Log.d(TAG, "queued '$command'")
    }

    /** A command was not sent. This is the path that used to be invisible. */
    fun commandDropped(command: String, reason: String) {
        if (!enabled()) return
        Log.w(TAG, "dropped '$command': $reason")
    }

    /** The native side answered. */
    fun reply(command: String, ok: Boolean, error: String?) {
        if (!enabled()) return
        if (ok) {
            Log.d(TAG, "reply '$command' ok")
        } else {
            Log.w(TAG, "reply '$command' failed: ${error.orEmpty()}")
        }
    }

    /** A pointer event reached the viewport surface (proves touches reach the app window). */
    fun viewportTouch(type: String, x: Float, y: Float) {
        if (!enabled()) return
        Log.d(TAG, "viewport $type at x=$x y=$y")
    }
}
