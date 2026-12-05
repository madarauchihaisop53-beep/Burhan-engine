package com.burhan.engine.editor

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.burhan.engine.ai.AiAgent
import com.burhan.engine.ai.AiAgentConfig
import com.burhan.engine.ai.AiMessage
import com.burhan.engine.ai.AiRole
import com.burhan.engine.editor.shell.CommandReadiness
import com.burhan.engine.editor.shell.EditorEvent
import com.burhan.engine.editor.shell.EventLevel
import com.burhan.engine.editor.shell.MessageLedger
import com.burhan.engine.editor.shell.commandReadiness
import com.burhan.engine.editor.shell.isUserInitiatedCommand
import com.burhan.engine.nativebridge.BurhanNative
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.BufferOverflow
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.json.JSONArray
import org.json.JSONObject

/**
 * Owns the editor session: the native handle, the command surface and the parsed state that
 * the Compose panels read.
 *
 * Commands go to the engine through [surface]; replies are folded into [state] here. A slow
 * refresh loop keeps the console and statistics live while the AI or the user is working.
 */
class EditorViewModel(application: Application) : AndroidViewModel(application) {

    private val _state = MutableStateFlow(EditorState())
    val state: StateFlow<EditorState> = _state.asStateFlow()

    private val _aiLog = MutableStateFlow<List<AiMessage>>(emptyList())
    val aiLog: StateFlow<List<AiMessage>> = _aiLog.asStateFlow()

    private val _aiBusy = MutableStateFlow(false)
    val aiBusy: StateFlow<Boolean> = _aiBusy.asStateFlow()

    /**
     * One-shot notifications for the shell's snackbar. Kept separate from [state] so a message
     * is shown once and never replayed after a recomposition or a rotation.
     */
    private val _events = MutableSharedFlow<EditorEvent>(
        extraBufferCapacity = 8,
        onBufferOverflow = BufferOverflow.DROP_OLDEST
    )
    val events: SharedFlow<EditorEvent> = _events.asSharedFlow()

    private val ledger = MessageLedger()
    private var localConsoleSeq: Long = 0L

    var surface: EngineSurfaceView? = null
        private set

    private var handle: Long = 0L
    private var consoleSeq: Long = 0L
    private var refreshJob: Job? = null
    private var aiAgent: AiAgent? = null
    private var toolCatalog: JSONObject? = null

    fun attachSurface(view: EngineSurfaceView) {
        surface = view
        // The engine may already exist (activity recreation): hand it to the new surface.
        if (handle != 0L) view.engineHandle = handle
    }

    /** Opens the project directory and creates the native engine. Returns false on failure. */
    fun openProject(projectName: String, projectDirectory: String): Boolean {
        if (handle != 0L) return true
        if (!BurhanNative.load()) {
            _state.update { it.copy(message = "Native library not available for this device ABI.") }
            return false
        }
        handle = BurhanNative.nativeCreateEngine(getApplication<Application>().assets, projectDirectory)
        if (handle == 0L) {
            _state.update { it.copy(message = "Engine failed to initialise the project.") }
            return false
        }
        _state.update {
            it.copy(projectName = projectName, version = BurhanNative.nativeVersion())
        }
        surface?.engineHandle = handle
        startRefreshLoop()
        refreshAll()
        return true
    }

    fun release() {
        refreshJob?.cancel()
        aiAgent?.cancel()
        surface?.engineHandle = 0L
        if (handle != 0L) {
            BurhanNative.nativeDestroyEngine(handle)
            handle = 0L
        }
    }

    // ---------------------------------------------------------------- commands

    /**
     * Queues a command for the GL thread.
     *
     * A command that cannot be sent is never dropped in silence: it is traced, and if the user
     * asked for it by tapping, the failure is shown. Refresh-loop commands stay quiet so a
     * startup without a surface does not spray errors at the user.
     */
    fun send(json: JSONObject) {
        val command = json.optString("cmd")
        when (val readiness = commandReadiness(surface != null, handle)) {
            is CommandReadiness.Ready -> {
                InputTrace.commandQueued(command)
                surface?.command(json)
            }
            is CommandReadiness.NotReady -> {
                InputTrace.commandDropped(command, readiness.reason)
                if (isUserInitiatedCommand(command)) {
                    reportError("$command: ${readiness.reason}", force = true)
                }
            }
        }
    }

    fun send(command: String, vararg args: Pair<String, Any>) {
        val json = JSONObject().put("cmd", command)
        for ((key, value) in args) json.put(key, value)
        send(json)
    }

    /** Called by [EngineSurfaceView] when a command reply arrives. */
    fun onCommandResult(request: JSONObject, response: JSONObject) {
        val command = request.optString("cmd")
        val ok = response.optBoolean("ok", false)
        InputTrace.reply(command, ok, response.optString("error"))
        if (!ok) {
            val error = response.optString("error", "command failed")
            // A tap that fails again must answer again: the dedupe window exists for the 1 Hz
            // refresh loop, not for a user pressing the same button twice.
            reportError(
                if (command.isEmpty()) error else "$command: $error",
                force = isUserInitiatedCommand(command)
            )
            return
        }
        when (request.optString("cmd")) {
            "hierarchy" -> applyHierarchy(response)
            "inspector" -> applyInspector(response)
            "status" -> applyStatus(response)
            "assets" -> applyAssets(response)
            "console" -> applyConsole(response)
            "tools" -> applyTools(response)
            "select" -> {
                val selected = response.optString("selected", "").ifEmpty { null }
                _state.update { it.copy(selectedId = selected) }
                if (selected != null) send("inspector", "entity" to selected)
            }
            "saveScene" -> notify("Scene saved")
            "importAsset" -> {
                notify("Imported ${response.optInt("entities", 0)} objects")
                send("assets")
            }
            "play" -> {
                applyPlayback(response)
                refreshAll()
                notify("Playing ${_state.value.sceneName}")
            }
            "pause" -> {
                applyPlayback(response)
                notify(if (response.optBoolean("paused")) "Paused" else "Resumed")
            }
            "resume" -> {
                applyPlayback(response)
                notify("Resumed")
            }
            "stop" -> {
                applyPlayback(response)
                refreshAll()
                notify("Stopped — scene restored")
            }
            "createObject", "deleteObject", "setTransform", "setMaterial" -> refreshAll()
            "undo", "redo" -> refreshAll()
            else -> Unit
        }
    }

    // ------------------------------------------------------------ state folding

    private fun applyHierarchy(document: JSONObject) {
        val nodes = mutableListOf<HierarchyNode>()
        val array = document.optJSONArray("nodes") ?: JSONArray()
        for (index in 0 until array.length()) {
            val node = array.optJSONObject(index) ?: continue
            nodes.add(
                HierarchyNode(
                    id = node.optString("id"),
                    name = node.optString("name", "Entity"),
                    depth = node.optInt("depth", 0),
                    parent = node.optString("parent").ifEmpty { null },
                    hasMesh = node.optBoolean("hasMesh"),
                    hasLight = node.optBoolean("hasLight"),
                    hasScript = node.optBoolean("hasScript"),
                    hasCamera = node.optBoolean("hasCamera"),
                    hasRigidBody = node.optBoolean("hasRigidBody")
                )
            )
        }
        val selected = document.optString("selected").ifEmpty { null }
        _state.update { it.copy(hierarchy = nodes, selectedId = selected) }
    }

    private fun applyInspector(document: JSONObject) {
        val entity = document.optJSONObject("entity")
        if (entity == null) {
            _state.update { it.copy(inspector = null) }
            return
        }
        val material = document.optJSONObject("material")
        val mesh = entity.optJSONObject("mesh")
        val body = entity.optJSONObject("rigidBody")
        val script = entity.optJSONObject("script")
        val light = entity.optJSONObject("light")
        val inspector = InspectorData(
            id = entity.optString("id"),
            name = entity.optString("name"),
            position = vector(entity.optJSONArray("position")),
            rotation = vector(entity.optJSONArray("rotation")),
            scale = vector(entity.optJSONArray("scale"), fallback = 1f),
            hasMesh = mesh != null,
            meshAsset = mesh?.optString("meshAsset")?.takeIf { it.isNotEmpty() },
            materialId = document.optString("materialId").ifEmpty { null },
            materialName = material?.optString("name"),
            baseColor = vector(material?.optJSONArray("baseColor"), 3, 0.8f),
            metallic = material?.optDouble("metallic", 0.0)?.toFloat() ?: 0f,
            roughness = material?.optDouble("roughness", 0.5)?.toFloat() ?: 0.5f,
            emissive = vector(material?.optJSONArray("emissive"), 3, 0f),
            hasRigidBody = body != null,
            bodyType = body?.optInt("bodyType", 0) ?: 0,
            mass = body?.optDouble("mass", 1.0)?.toFloat() ?: 1f,
            scriptPath = script?.optString("path")?.takeIf { it.isNotEmpty() },
            lightEnabled = light != null
        )
        _state.update { it.copy(inspector = inspector, selectedId = inspector.id) }
    }

    /** Folds a play/pause/resume/stop reply so the transport never waits for a poll. */
    private fun applyPlayback(document: JSONObject) {
        _state.update {
            it.copy(
                playing = document.optBoolean("playing", it.playing),
                paused = document.optBoolean("paused", it.paused)
            )
        }
    }

    private fun applyStatus(document: JSONObject) {
        val gpu = document.optJSONObject("gpu")
        _state.update {
            it.copy(
                graphicsReady = document.optBoolean("graphicsReady"),
                version = document.optString("version", it.version),
                sceneName = document.optString("scene", it.sceneName),
                fps = document.optDouble("fps", 0.0),
                drawCalls = document.optInt("drawCalls", 0),
                triangles = document.optInt("triangles", 0),
                culled = document.optInt("culled", 0),
                entityCount = document.optInt("entities", 0),
                playing = document.optBoolean("playing"),
                paused = document.optBoolean("paused", it.paused),
                undoDepth = document.optInt("undoDepth", 0),
                redoDepth = document.optInt("redoDepth", 0),
                deviceSummary = if (gpu != null) {
                    "${gpu.optString("renderer")} · ${gpu.optString("version")} · max ${gpu.optInt("maxTextureSize")}px"
                } else {
                    it.deviceSummary
                }
            )
        }
    }

    private fun applyAssets(document: JSONObject) {
        val list = mutableListOf<AssetItem>()
        val array = document.optJSONArray("assets") ?: JSONArray()
        for (index in 0 until array.length()) {
            val asset = array.optJSONObject(index) ?: continue
            list.add(
                AssetItem(
                    id = asset.optString("id"),
                    name = asset.optString("name", asset.optString("path")),
                    path = asset.optString("path"),
                    type = asset.optString("type", "mesh"),
                    missing = asset.optBoolean("missing")
                )
            )
        }
        _state.update { it.copy(assets = list) }
    }

    private fun applyConsole(document: JSONObject) {
        val array = document.optJSONArray("entries") ?: return
        if (array.length() == 0) return
        val additions = mutableListOf<ConsoleLine>()
        for (index in 0 until array.length()) {
            val entry = array.optJSONObject(index) ?: continue
            val seq = entry.optLong("seq")
            if (seq <= consoleSeq) continue
            consoleSeq = maxOf(consoleSeq, seq)
            additions.add(
                ConsoleLine(
                    seq = seq,
                    level = entry.optString("level", "INFO"),
                    tag = entry.optString("tag", "Engine"),
                    message = entry.optString("message")
                )
            )
        }
        if (additions.isEmpty()) return
        _state.update { current ->
            val merged = (current.console + additions).takeLast(400)
            current.copy(console = merged)
        }
    }

    private fun applyTools(document: JSONObject) {
        val tools = document.optJSONArray("tools") ?: return
        toolCatalog = document
        _state.update { it.copy(toolCount = tools.length()) }
    }

    /** Frame statistics pushed by the renderer (about 4 Hz). */
    fun onFrameStats(stats: JSONObject) {
        _state.update {
            it.copy(
                fps = stats.optDouble("fps", it.fps),
                drawCalls = stats.optInt("drawCalls", it.drawCalls),
                triangles = stats.optInt("triangles", it.triangles),
                culled = stats.optInt("culled", it.culled)
            )
        }
    }

    fun onGraphicsReady(info: JSONObject) {
        val ok = info.optBoolean("ok", false)
        _state.update {
            it.copy(
                graphicsReady = ok,
                deviceSummary = if (ok) {
                    "${info.optString("renderer")} · ${info.optString("glVersion")} · max ${info.optInt("maxTextureSize")}px"
                } else {
                    it.deviceSummary
                },
                message = if (ok) null else info.optString("error", "graphics initialisation failed")
            )
        }
        if (ok) {
            send("tools")
            refreshAll()
        } else {
            emit(info.optString("error", "graphics initialisation failed"), EventLevel.Error)
        }
    }

    // ---------------------------------------------------------------- actions

    fun select(id: String) = send("select", "entity" to id)

    /** Commits one transform row; the engine applies only the keys present and undoes as one step. */
    fun setTransform(position: List<Float>? = null, rotation: List<Float>? = null, scale: List<Float>? = null) {
        val entity = _state.value.selectedId ?: return
        val request = JSONObject().put("cmd", "setTransform").put("entity", entity)
        position?.let { request.put("position", JSONArray(it)) }
        rotation?.let { request.put("rotation", JSONArray(it)) }
        scale?.let { request.put("scale", JSONArray(it)) }
        send(request)
        refreshSelection()
    }

    /** Material edits go to the scene material the entity references. */
    fun setMaterial(
        baseColor: List<Float>? = null,
        metallic: Float? = null,
        roughness: Float? = null,
        emissive: List<Float>? = null
    ) {
        val material = _state.value.inspector?.materialId ?: return
        val request = JSONObject().put("cmd", "setMaterial").put("material", material)
        baseColor?.let { request.put("baseColor", JSONArray(it)) }
        metallic?.let { request.put("metallic", it) }
        roughness?.let { request.put("roughness", it) }
        emissive?.let { request.put("emissive", JSONArray(it)) }
        send(request)
        refreshSelection()
    }

    private fun refreshSelection() {
        val selected = _state.value.selectedId ?: return
        send("inspector", "entity" to selected)
        send("status")
    }

    fun setGizmoMode(mode: String) {
        send("setGizmoMode", "mode" to mode)
        _state.update { it.copy(gizmoMode = mode) }
    }

    fun play() = send("play")
    fun pause() = send("pause")
    fun resume() = send("resume")
    fun stop() {
        send("stop")
        refreshAll()
    }

    /**
     * Called from the activity when the editor leaves the foreground.
     *
     * A running game is paused: rendering stops with the surface anyway, and pausing here
     * means coming back does not drop an accumulated delta into the first physics step.
     */
    /**
     * App lifecycle is forwarded as its own event. The engine decides the consequence (a running play
     * session pauses, and only that pause is undone on foreground), so the UI no longer pauses it.
     */
    fun onBackgrounded() {
        send("appLifecycle", "state" to "background")
    }

    fun onForegrounded() {
        send("appLifecycle", "state" to "foreground")
    }

    fun save() = send("saveScene")
    fun undo() = send("undo")
    fun redo() = send("redo")

    fun importAsset(relativePath: String) {
        send("importAsset", "path" to relativePath)
        refreshAll()
    }

    fun refreshAll() {
        send("hierarchy")
        send("status")
        send("assets")
        send("console", "sinceSeq" to consoleSeq)
        _state.value.selectedId?.let { send("inspector", "entity" to it) }
    }

    private fun notify(text: String) {
        _state.update { it.copy(message = text) }
        emit(text, EventLevel.Info)
    }

    /** A failed command: visible in the overlay, as a transient message, and in the console. */
    private fun reportError(text: String, force: Boolean = false) {
        _state.update { it.copy(message = text) }
        emit(text, EventLevel.Error, force)
    }

    /**
     * Emits a notification once per [MessageLedger] window and mirrors it into the console, so
     * engine failures leave a trail even after the snackbar is gone.
     */
    private fun emit(text: String, level: EventLevel, force: Boolean = false) {
        if (text.isBlank()) return
        val now = System.currentTimeMillis()
        // Always record, so de-duplication stays correct even for forced emissions.
        val allowed = ledger.shouldEmit(text, now)
        if (!allowed && !force) return
        appendConsoleLine(level, text)
        _events.tryEmit(EditorEvent(message = text, level = level, atMillis = now))
    }

    private fun appendConsoleLine(level: EventLevel, text: String) {
        localConsoleSeq += 1
        val line = ConsoleLine(
            seq = -localConsoleSeq,
            level = when (level) {
                EventLevel.Info -> "INFO"
                EventLevel.Warning -> "WARN"
                EventLevel.Error -> "ERROR"
            },
            tag = "Editor",
            message = text
        )
        _state.update { current -> current.copy(console = (current.console + line).takeLast(400)) }
    }

    fun consumeMessage() = _state.update { it.copy(message = null) }

    // -------------------------------------------------------------- AI agent

    fun configureAgent(config: AiAgentConfig) {
        aiAgent?.cancel()
        aiAgent = AiAgent(
            config = config,
            toolExecutor = { name, arguments, mode ->
                val request = JSONObject()
                    .put("cmd", "tool")
                    .put("name", name)
                    .put("arguments", arguments)
                    .put("mode", mode)
                executeBlocking(request)
            },
            logSink = { message -> appendAi(message) },
            sceneSummary = {
                _state.value.hierarchy.take(40).joinToString(", ") { it.name }
            }
        )
    }

    /** Runs one AI turn: the agent plans, calls engine tools, and reports back. */
    fun runAgent(prompt: String, mode: String) {
        val agent = aiAgent ?: run {
            notify("AI is not configured yet.")
            return
        }
        val catalog = toolCatalog ?: run {
            notify("Engine tools are not loaded yet.")
            send("tools")
            return
        }
        appendAi(AiMessage(AiRole.User, prompt))
        _aiBusy.value = true
        viewModelScope.launch {
            try {
                agent.run(prompt, mode, catalog)
            } finally {
                _aiBusy.value = false
                refreshAll()
            }
        }
    }

    fun stopAgent() {
        aiAgent?.cancel()
        _aiBusy.value = false
        appendAi(AiMessage(AiRole.System, "Stopped by the user."))
    }

    fun appendAi(message: AiMessage) {
        _aiLog.update { (it + message).takeLast(200) }
    }

    private fun startRefreshLoop() {
        refreshJob?.cancel()
        refreshJob = viewModelScope.launch {
            while (isActive) {
                delay(1000)
                send("console", "sinceSeq" to consoleSeq)
                send("status")
            }
        }
    }

    /**
     * Executes a command and blocks until the GL thread replies. Only used by the AI loop,
     * which runs on an IO dispatcher, never on the render thread.
     */
    private fun executeBlocking(request: JSONObject): JSONObject {
        val view = surface ?: return JSONObject().put("ok", false).put("error", "no viewport")
        return view.executeBlocking(request)
    }

    override fun onCleared() {
        release()
        super.onCleared()
    }

    private fun vector(array: JSONArray?, fallback: Float = 0f): List<Float> = vector(array, 3, fallback)

    private fun vector(array: JSONArray?, size: Int, fallback: Float): List<Float> {
        if (array == null || array.length() < size) return List(size) { fallback }
        return List(size) { index -> array.optDouble(index, fallback.toDouble()).toFloat() }
    }
}
