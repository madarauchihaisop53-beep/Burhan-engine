package com.burhan.engine.editor

import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SnackbarDuration
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.burhan.engine.ai.AiProvider
import com.burhan.engine.editor.panels.AiPanel
import com.burhan.engine.editor.panels.AssetPanel
import com.burhan.engine.editor.panels.ConsolePanel
import com.burhan.engine.editor.panels.HierarchyPanel
import com.burhan.engine.editor.panels.InspectorPanel
import com.burhan.engine.editor.shell.EditorShell
import com.burhan.engine.editor.shell.EditorToolbar
import com.burhan.engine.editor.shell.EventLevel
import com.burhan.engine.editor.shell.LayoutBreakpoint
import com.burhan.engine.editor.shell.LeftDockTab
import com.burhan.engine.editor.shell.RightDockTab
import com.burhan.engine.editor.shell.ShellLayout
import com.burhan.engine.editor.shell.ShellPanelsSaver
import com.burhan.engine.editor.shell.defaultPanels
import com.burhan.engine.project.ProjectStore
import com.burhan.engine.settings.AiSettings
import kotlinx.coroutines.flow.collect
import java.io.File
import org.json.JSONObject

/**
 * The editor: a live 3D viewport with adaptive panels, a collapsible console, the AI dock and
 * the play/pause/stop controls. Always dark.
 *
 * The activity owns project/AI wiring; [EditorShell] owns the layout so the same screen works as
 * a phone (panels slide over the viewport) and as a tablet (docks sit beside it).
 */
class EditorActivity : ComponentActivity() {

    private val viewModel: EditorViewModel by viewModels()
    private lateinit var aiSettings: AiSettings
    private lateinit var project: ProjectStore.Project
    private var surfaceView: EngineSurfaceView? = null

    private val importModel =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
            uri?.let { copyIntoProject(it) }
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        // Android 15+ enforces edge-to-edge for targetSdk 35 whether the app asks or not; doing
        // it explicitly on every API level keeps the insets contract identical everywhere, and
        // the Compose roots then pad the system bars out themselves (see EditorScreen).
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT)
        )
        super.onCreate(savedInstanceState)
        aiSettings = AiSettings(this)
        val projectName = intent.getStringExtra(EXTRA_PROJECT_NAME)
        if (projectName.isNullOrBlank()) {
            finish()
            return
        }
        val store = ProjectStore(filesDir)
        val opened = store.open(projectName)
        if (opened == null) {
            Toast.makeText(this, "Project $projectName is missing", Toast.LENGTH_LONG).show()
            finish()
            return
        }
        project = opened

        if (viewModel.openProject(project.name, project.directory.absolutePath)) {
            applyAiSettings()
        }

        setContent {
            BurhanTheme {
                EditorScreen(
                    viewModel = viewModel,
                    onSurfaceReady = { surfaceView = it },
                    aiSettings = aiSettings,
                    onExit = { finish() },
                    onImport = {
                        importModel.launch(
                            arrayOf(
                                "model/gltf-binary",
                                "model/gltf+json",
                                "image/png",
                                "image/jpeg",
                                "application/octet-stream"
                            )
                        )
                    },
                    onSaveAiSettings = { provider, endpoint, model, key, mode ->
                        aiSettings.provider = provider
                        aiSettings.endpoint = endpoint
                        aiSettings.model = model
                        if (key.isNotBlank()) aiSettings.saveApiKey(key)
                        aiSettings.permissionMode = mode
                        applyAiSettings()
                    },
                    onClearApiKey = {
                        aiSettings.clearApiKey()
                        applyAiSettings()
                    }
                )
            }
        }
    }

    private fun applyAiSettings() {
        val config = aiSettings.toAgentConfig()
        if (config != null) viewModel.configureAgent(config)
    }

    /** Copies a SAF document into `imports/` so the native asset pipeline can read it. */
    private fun copyIntoProject(uri: Uri) {
        val name = queryDisplayName(uri) ?: "import_${System.currentTimeMillis()}"
        val safeName = name.replace(Regex("[^A-Za-z0-9._-]"), "_")
        val target = File(ProjectStore(filesDir).importDirectory(project), safeName)
        try {
            contentResolver.openInputStream(uri)?.use { input ->
                target.outputStream().use { output -> input.copyTo(output) }
            } ?: throw IllegalStateException("cannot open document")
        } catch (error: Exception) {
            Toast.makeText(this, "Import failed: ${error.message}", Toast.LENGTH_LONG).show()
            return
        }
        // The engine resolves paths relative to the project root.
        val relative = target.relativeTo(project.directory).path.replace(File.separatorChar, '/')
        viewModel.importAsset(relative)
    }

    private fun queryDisplayName(uri: Uri): String? =
        contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { cursor ->
                if (cursor.moveToFirst()) cursor.getString(0) else null
            }

    override fun onResume() {
        super.onResume()
        // The GL context is preserved across pause/resume, so the scene keeps its GPU state.
        surfaceView?.onResume()
        viewModel.onForegrounded()
    }

    override fun onPause() {
        // Pause a running game before the GL thread stops: otherwise returning to the
        // editor would resume simulation from a stale clock.
        viewModel.onBackgrounded()
        surfaceView?.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        // Deliberately does not release the engine. The ViewModel owns it and survives configuration
        // changes and activity recreation (locale, font scale, fold). It is released in onCleared(),
        // which runs only when the editor is finished for good. Releasing here would destroy the
        // engine on every recreation and rebuild it from disk.
        super.onDestroy()
    }

    companion object {
        const val EXTRA_PROJECT_NAME = "project_name"

        fun intent(context: android.content.Context, projectName: String): Intent =
            Intent(context, EditorActivity::class.java).putExtra(EXTRA_PROJECT_NAME, projectName)
    }
}

@Composable
private fun EditorScreen(
    viewModel: EditorViewModel,
    onSurfaceReady: (EngineSurfaceView) -> Unit,
    aiSettings: AiSettings,
    onExit: () -> Unit,
    onImport: () -> Unit,
    onSaveAiSettings: (AiProvider, String, String, String, String) -> Unit,
    onClearApiKey: () -> Unit
) {
    val state by viewModel.state.collectAsStateWithLifecycle()
    val aiMessages by viewModel.aiLog.collectAsStateWithLifecycle()
    val aiBusy by viewModel.aiBusy.collectAsStateWithLifecycle()

    val configuration = LocalConfiguration.current
    val layout = remember(configuration.screenWidthDp) {
        ShellLayout.forWidth(configuration.screenWidthDp)
    }

    var panels by rememberSaveable(stateSaver = ShellPanelsSaver) {
        mutableStateOf(defaultPanels(layout))
    }
    var appliedBreakpoint by rememberSaveable { mutableStateOf(layout.breakpoint.name) }
    LaunchedEffect(layout.breakpoint) {
        if (appliedBreakpoint != layout.breakpoint.name) {
            val previous = runCatching { LayoutBreakpoint.valueOf(appliedBreakpoint) }.getOrNull()
            if (previous != null) panels = panels.adaptTo(layout, previous)
            appliedBreakpoint = layout.breakpoint.name
        }
    }

    var showSettings by rememberSaveable { mutableStateOf(false) }
    var mode by rememberSaveable { mutableStateOf(aiSettings.permissionMode) }

    val snackbar = remember { SnackbarHostState() }
    LaunchedEffect(viewModel) {
        viewModel.events.collect { event ->
            snackbar.showSnackbar(
                message = event.message,
                duration = if (event.level == EventLevel.Error) {
                    SnackbarDuration.Long
                } else {
                    SnackbarDuration.Short
                }
            )
        }
    }

    // Back closes whatever is open before it leaves the editor.
    BackHandler(enabled = panels.anyOpen) { panels = panels.closeAll() }

    // The chrome owns everything above the system bars. Without this, toolbar row 1 (Play,
    // Pause, Stop, Save, Undo, Redo, Settings) sits inside the status-bar strip, where the
    // system consumes the touch before Compose sees it - the "dead button" defect.
    val density = LocalDensity.current
    // Read the insets during composition: WindowInsets.safeDrawing is a @Composable getter.
    val safeDrawingPadding = WindowInsets.safeDrawing.asPaddingValues()
    val insetTopPx = with(density) { safeDrawingPadding.calculateTopPadding().roundToPx() }
    val insetBottomPx = with(density) { safeDrawingPadding.calculateBottomPadding().roundToPx() }
    LaunchedEffect(insetTopPx, insetBottomPx, layout.breakpoint) {
        InputTrace.layout(
            shellWidthPx = with(density) { configuration.screenWidthDp.dp.roundToPx() },
            shellHeightPx = with(density) { configuration.screenHeightDp.dp.roundToPx() },
            insetTopPx = insetTopPx,
            insetBottomPx = insetBottomPx
        )
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(BurhanBackground)
            .windowInsetsPadding(WindowInsets.safeDrawing)
    ) {
        EditorShell(
            layout = layout,
            panels = panels,
            onPanelsChange = { panels = it },
            toolbar = {
                EditorToolbar(
                    state = state,
                    layout = layout,
                    panels = panels,
                    onSave = viewModel::save,
                    onUndo = viewModel::undo,
                    onRedo = viewModel::redo,
                    onGizmoMode = viewModel::setGizmoMode,
                    onPlay = viewModel::play,
                    onPause = viewModel::pause,
                    onResume = viewModel::resume,
                    onStop = viewModel::stop,
                    onSettings = { showSettings = true },
                    onExit = onExit,
                    onToggleLeft = { tab ->
                        panels = panels.toggleLeft(tab, exclusive = layout.usesLeftDrawer)
                    },
                    onToggleRight = { tab ->
                        panels = panels.toggleRight(tab, exclusive = layout.usesRightDrawer)
                    },
                    onToggleConsole = { panels = panels.toggleConsole() }
                )
            },
            viewport = { modifier ->
                ViewportSurface(
                    modifier = modifier,
                    state = state,
                    viewModel = viewModel,
                    onSurfaceReady = onSurfaceReady
                )
            },
            leftContent = { tab ->
                when (tab) {
                    LeftDockTab.Hierarchy -> HierarchyPanel(state) { viewModel.select(it) }
                    LeftDockTab.Assets -> AssetPanel(state, onImport)
                }
            },
            rightContent = { tab ->
                when (tab) {
                    RightDockTab.Inspector -> InspectorPanel(
                        state = state,
                        onGizmoMode = viewModel::setGizmoMode,
                        onFocus = { viewModel.send("focusSelection") },
                        onTransform = viewModel::setTransform,
                        onMaterial = { baseColor, metallic, roughness ->
                            viewModel.setMaterial(
                                baseColor = baseColor,
                                metallic = metallic,
                                roughness = roughness
                            )
                        }
                    )

                    RightDockTab.Ai -> AiPanel(
                        messages = aiMessages,
                        providerSummary = aiSettings.describe(),
                        mode = mode,
                        busy = aiBusy,
                        onSend = { prompt -> viewModel.runAgent(prompt, mode) },
                        onStop = viewModel::stopAgent,
                        onModeChange = {
                            mode = it
                            aiSettings.permissionMode = it
                        },
                        onOpenSettings = { showSettings = true }
                    )
                }
            },
            consoleContent = { ConsolePanel(lines = state.console, modifier = Modifier.fillMaxSize()) }
        )

        SnackbarHost(
            hostState = snackbar,
            modifier = Modifier.align(Alignment.BottomCenter).padding(bottom = 44.dp)
        )
    }

    if (showSettings) {
        AiSettingsDialog(
            settings = aiSettings,
            onDismiss = { showSettings = false },
            onSave = { provider, endpoint, model, key, permissionMode ->
                onSaveAiSettings(provider, endpoint, model, key, permissionMode)
                mode = permissionMode
                showSettings = false
            },
            onClearKey = {
                onClearApiKey()
                showSettings = false
            }
        )
    }
}

/**
 * The GL surface plus the two overlays that belong to the viewport itself: the initialisation
 * veil and the statistics line. Kept in one composable so it survives panel changes untouched.
 */
@Composable
private fun ViewportSurface(
    modifier: Modifier,
    state: EditorState,
    viewModel: EditorViewModel,
    onSurfaceReady: (EngineSurfaceView) -> Unit
) {
    Box(modifier = modifier) {
        AndroidView(
            modifier = Modifier.fillMaxSize(),
            factory = { context ->
                EngineSurfaceView(context).also { view ->
                    onSurfaceReady(view)
                    viewModel.attachSurface(view)
                    view.listener = object : EngineSurfaceView.Listener {
                        override fun onGraphicsReady(deviceInfo: JSONObject) =
                            viewModel.onGraphicsReady(deviceInfo)

                        override fun onFrameStats(stats: JSONObject) =
                            viewModel.onFrameStats(stats)

                        override fun onLogs(document: JSONObject) = Unit

                        override fun onCommandResult(
                            request: JSONObject,
                            response: JSONObject
                        ) = viewModel.onCommandResult(request, response)
                    }
                }
            }
        )

        if (!state.graphicsReady) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(BurhanBackground.copy(alpha = 0.85f)),
                contentAlignment = Alignment.Center
            ) {
                Text(
                    text = state.message ?: "Initialising OpenGL ES 3.0…",
                    style = MaterialTheme.typography.bodyMedium,
                    color = BurhanTextDim
                )
            }
        }

        Text(
            text = "fps ${state.fps.toInt()} · ${state.drawCalls} draws · ${state.triangles} tris" +
                " · ${state.entityCount} objects · undo ${state.undoDepth}",
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim,
            modifier = Modifier
                .align(Alignment.BottomStart)
                .padding(start = 8.dp, bottom = 40.dp)
        )
    }
}
