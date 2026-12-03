package com.burhan.engine.editor

import android.content.Context
import android.opengl.GLSurfaceView
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.MotionEvent
import com.burhan.engine.nativebridge.BurhanNative
import org.json.JSONObject
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicReference
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/**
 * The 3D viewport.
 *
 * All engine calls happen on the GL thread (the engine's GL state is thread-affine). Kotlin
 * talks to it through [command] and [viewportEvent], which queue work with `queueEvent` and
 * deliver the JSON reply back on the main thread in request order.
 */
class EngineSurfaceView(context: Context) : GLSurfaceView(context) {

    interface Listener {
        /** Reply to `nativeSurfaceCreated`: renderer name, GL version, max texture size. */
        fun onGraphicsReady(deviceInfo: JSONObject)

        /** One frame's statistics (throttled: about 4 per second). */
        fun onFrameStats(stats: JSONObject)

        /** New log entries collected from the native logger. */
        fun onLogs(document: JSONObject)

        /** A queued command finished. Calls arrive on the main thread, in order. */
        fun onCommandResult(request: JSONObject, response: JSONObject)
    }

    var listener: Listener? = null

    private val mainHandler = Handler(Looper.getMainLooper())
    private val renderer = EngineRenderer()

    @Volatile
    var engineHandle: Long = 0L
        set(value) {
            field = value
            renderer.handle = value
        }

    /** Number of frames rendered since the surface was created; useful for diagnostics. */
    @Volatile
    var frameCount: Long = 0L
        private set

    /** True when graphics initialisation succeeded on the GL thread. */
    @Volatile
    var graphicsReady: Boolean = false
        private set

    init {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(8, 8, 8, 8, 24, 0)
        preserveEGLContextOnPause = true
        setRenderer(renderer)
        renderMode = RENDERMODE_CONTINUOUSLY
    }

    /** Queues a command document; the reply is delivered through [Listener.onCommandResult]. */
    fun command(request: JSONObject) {
        queueEvent {
            val handle = engineHandle
            val response = if (handle == 0L) {
                JSONObject().put("ok", false).put("error", "engine not ready")
            } else {
                parse(BurhanNative.nativeCommand(handle, request.toString()))
            }
            mainHandler.post { listener?.onCommandResult(request, response) }
        }
    }

    /** Fire-and-forget convenience for commands whose reply only refreshes panels. */
    fun command(json: String) {
        command(JSONObject(json))
    }

    /** Pointer/gesture events for the viewport (tap select, orbit, pan, zoom, gizmo drag). */
    fun viewportEvent(event: JSONObject) {
        queueEvent {
            val handle = engineHandle
            if (handle != 0L) {
                BurhanNative.nativeViewportEvent(handle, event.toString())
            }
        }
    }

    /**
     * Executes a command and blocks until the GL thread answers. Used by the AI agent loop,
     * which runs on a background dispatcher; never call this from the main thread.
     */
    fun executeBlocking(request: JSONObject, timeoutMillis: Long = 3000): JSONObject {
        val latch = CountDownLatch(1)
        val result = AtomicReference(
            JSONObject().put("ok", false).put("error", "engine did not answer in ${timeoutMillis}ms")
        )
        queueEvent {
            val handle = engineHandle
            val response = if (handle == 0L) {
                JSONObject().put("ok", false).put("error", "engine not ready")
            } else {
                parse(BurhanNative.nativeCommand(handle, request.toString()))
            }
            result.set(response)
            latch.countDown()
        }
        return try {
            if (latch.await(timeoutMillis, TimeUnit.MILLISECONDS)) result.get() else result.get()
        } catch (interrupted: InterruptedException) {
            Thread.currentThread().interrupt()
            result.get()
        }
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (event.actionMasked == MotionEvent.ACTION_DOWN) {
            // Boundary trace: a line here proves the touch reached the app window and hit the
            // surface rather than being consumed by the system or another window.
            InputTrace.viewportTouch("down", event.x, event.y)
        }
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> viewportEvent(
                JSONObject()
                    .put("type", "down")
                    .put("x", event.x.toDouble())
                    .put("y", event.y.toDouble())
            )

            MotionEvent.ACTION_MOVE -> viewportEvent(
                JSONObject()
                    .put("type", "move")
                    .put("x", event.x.toDouble())
                    .put("y", event.y.toDouble())
                    .put("dx", (event.x - lastX).toDouble())
                    .put("dy", (event.y - lastY).toDouble())
                    .put("pointerCount", event.pointerCount)
            )

            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> viewportEvent(
                JSONObject()
                    .put("type", "up")
                    .put("x", event.x.toDouble())
                    .put("y", event.y.toDouble())
            )
        }
        lastX = event.x
        lastY = event.y
        return true
    }

    private var lastX = 0f
    private var lastY = 0f

    /** Releases native GL objects; call from the activity before detaching the engine. */
    fun releaseGraphics() {
        queueEvent {
            val handle = engineHandle
            if (handle != 0L) {
                BurhanNative.nativeSurfaceDestroyed(handle)
            }
            graphicsReady = false
        }
    }

    private inner class EngineRenderer : Renderer {

        @Volatile
        var handle: Long = 0L

        private var lastNanos = 0L
        private var statsTick = 0
        private var lastLogSeq = 0L

        override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
            Log.i(TAG, "GL context created")
            val current = handle
            if (current == 0L) {
                mainHandler.post {
                    listener?.onGraphicsReady(JSONObject().put("ok", false).put("error", "engine not created"))
                }
                return
            }
            // A new context invalidates every GL object: drop the old ones first.
            BurhanNative.nativeSurfaceDestroyed(current)
            graphicsReady = false
            val response = parse(BurhanNative.nativeSurfaceCreated(current, width, height))
            graphicsReady = response.optBoolean("ok", false)
            mainHandler.post { listener?.onGraphicsReady(response) }
        }

        override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
            val current = handle
            if (current != 0L) {
                BurhanNative.nativeSurfaceChanged(current, width, height)
            }
        }

        override fun onDrawFrame(gl: GL10?) {
            val current = handle
            if (current == 0L) return
            val now = System.nanoTime()
            val delta = if (lastNanos == 0L) 1.0 / 60.0 else ((now - lastNanos) / 1_000_000_000.0)
            lastNanos = now

            val response = parse(BurhanNative.nativeRenderFrame(current, delta.coerceIn(0.0, 0.1)))
            frameCount++
            if (++statsTick % 15 == 0) {
                mainHandler.post { listener?.onFrameStats(response) }
            }
            if (statsTick % 30 == 0) {
                val logs = parse(BurhanNative.nativeLogs(current, lastLogSeq, 64))
                lastLogSeq = logs.optLong("lastSeq", lastLogSeq)
                mainHandler.post { listener?.onLogs(logs) }
            }
        }
    }

    companion object {
        private const val TAG = "EngineSurfaceView"

        fun parse(text: String?): JSONObject = try {
            if (text.isNullOrBlank()) JSONObject() else JSONObject(text)
        } catch (error: org.json.JSONException) {
            JSONObject().put("ok", false).put("error", "malformed native response")
        }
    }
}
