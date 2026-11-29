package com.burhan.engine.editor

import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.burhan.engine.project.ProjectStore
import com.burhan.engine.settings.AiSettings
import com.burhan.engine.editor.panels.AiPanel
import com.burhan.engine.editor.panels.AssetPanel
import com.burhan.engine.editor.panels.ConsolePanel
import com.burhan.engine.editor.panels.HierarchyPanel
import com.burhan.engine.editor.panels.InspectorPanel
import com.burhan.engine.editor.panels.PanelChip
import com.burhan.engine.editor.panels.PanelHeader
import java.io.File

/**
 * The editor: a live 3D viewport with docked panels, a console, the AI dock, and the
 * play/pause/stop controls. Landscape only, always dark.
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
                    project = project,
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
    }

    override fun onPause() {
        surfaceView?.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        viewModel.release()
        super.onDestroy()
    }

    companion object {
        const val EXTRA_PROJECT_NAME = "project_name"

        fun intent(context: android.content.Context, projectName: String): Intent =
            Intent(context, EditorActivity::class.java).putExtra(EXTRA_PROJECT_NAME, projectName)
    }
}

private enum class LeftTab(val label: String) { Hierarchy("Hierarchy"), Assets("Assets") }

private enum class RightTab(val label: String) { Inspector("Inspector"), Ai("AI") }

@Composable
private fun EditorScreen(
    viewModel: EditorViewModel,
    onSurfaceReady: (EngineSurfaceView) -> Unit,
    project: ProjectStore.Project,
    aiSettings: AiSettings,
    onExit: () -> Unit,
    onImport: () -> Unit,
    onSaveAiSettings: (com.burhan.engine.ai.AiProvider, String, String, String, String) -> Unit,
    onClearApiKey: () -> Unit
) {
    val state by viewModel.state.collectAsStateWithLifecycle()
    val aiMessages by viewModel.aiLog.collectAsStateWithLifecycle()

    var leftTab by remember { mutableStateOf(LeftTab.Hierarchy) }
    var rightTab by remember { mutableStateOf(RightTab.Inspector) }
    var showSettings by remember { mutableStateOf(false) }
    val aiBusy by viewModel.aiBusy.collectAsStateWithLifecycle()
    var mode by remember { mutableStateOf(aiSettings.permissionMode) }

    Row(modifier = Modifier.fillMaxSize().background(BurhanBackground)) {
        // ------------------------------------------------------------ viewport
        Column(modifier = Modifier.weight(1f).fillMaxHeight()) {
            EditorToolbar(
                state = state,
                onExit = onExit,
                onSave = viewModel::save,
                onUndo = viewModel::undo,
                onRedo = viewModel::redo,
                onPlay = viewModel::play,
                onPause = viewModel::pause,
                onStop = viewModel::stop
            )
            Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
                AndroidView(
                    modifier = Modifier.fillMaxSize(),
                    factory = { context ->
                        EngineSurfaceView(context).also { view ->
                            onSurfaceReady(view)
                            viewModel.attachSurface(view)
                            view.listener = object : EngineSurfaceView.Listener {
                                override fun onGraphicsReady(deviceInfo: org.json.JSONObject) =
                                    viewModel.onGraphicsReady(deviceInfo)

                                override fun onFrameStats(stats: org.json.JSONObject) =
                                    viewModel.onFrameStats(stats)

                                override fun onLogs(document: org.json.JSONObject) = Unit

                                override fun onCommandResult(
                                    request: org.json.JSONObject,
                                    response: org.json.JSONObject
                                ) = viewModel.onCommandResult(request, response)
                            }
                            view.engineHandle = 0L
                        }
                    }
                )
                if (!state.graphicsReady) {
                    Box(
                        modifier = Modifier.fillMaxSize().background(BurhanBackground.copy(alpha = 0.85f)),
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
                    modifier = Modifier.align(Alignment.BottomStart).padding(8.dp)
                )
            }
            HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
            Column(modifier = Modifier.fillMaxWidth().height(132.dp)) {
                PanelHeader("Console")
                ConsolePanel(lines = state.console, modifier = Modifier.weight(1f))
            }
        }

        Box(modifier = Modifier.width(1.dp).fillMaxHeight().background(BurhanDivider))

        // -------------------------------------------------------- left dock
        Column(modifier = Modifier.width(212.dp).fillMaxHeight().background(BurhanPanel)) {
            Row(modifier = Modifier.fillMaxWidth().padding(6.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                LeftTab.entries.forEach { tab ->
                    PanelChip(label = tab.label, selected = leftTab == tab, onClick = { leftTab = tab })
                }
            }
            HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
            Box(modifier = Modifier.weight(1f)) {
                when (leftTab) {
                    LeftTab.Hierarchy -> HierarchyPanel(state) { viewModel.select(it) }
                    LeftTab.Assets -> AssetPanel(state, onImport)
                }
            }
        }

        Box(modifier = Modifier.width(1.dp).fillMaxHeight().background(BurhanDivider))

        // ------------------------------------------------------- right dock
        Column(modifier = Modifier.width(286.dp).fillMaxHeight().background(BurhanPanel)) {
            Row(modifier = Modifier.fillMaxWidth().padding(6.dp), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                RightTab.entries.forEach { tab ->
                    PanelChip(label = tab.label, selected = rightTab == tab, onClick = { rightTab = tab })
                }
            }
            HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
            Box(modifier = Modifier.weight(1f)) {
                when (rightTab) {
                    RightTab.Inspector -> InspectorPanel(
                        state = state,
                        onGizmoMode = viewModel::setGizmoMode,
                        onFocus = { viewModel.send("focusSelection") },
                        onTransform = viewModel::setTransform,
                        onMaterial = { baseColor, metallic, roughness ->
                            viewModel.setMaterial(baseColor = baseColor, metallic = metallic, roughness = roughness)
                        }
                    )

                    RightTab.Ai -> AiPanel(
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
            }
        }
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

@Composable
private fun EditorToolbar(
    state: EditorState,
    onExit: () -> Unit,
    onSave: () -> Unit,
    onUndo: () -> Unit,
    onRedo: () -> Unit,
    onPlay: () -> Unit,
    onPause: () -> Unit,
    onStop: () -> Unit
) {
    Column(modifier = Modifier.fillMaxWidth().background(BurhanPanel)) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Text(text = state.projectName, style = MaterialTheme.typography.titleSmall)
            Text(
                text = state.sceneName,
                style = MaterialTheme.typography.bodySmall,
                color = BurhanTextDim
            )
            Spacer(Modifier.weight(1f))
            PanelChip(label = "Save", selected = false, onClick = onSave)
            PanelChip(label = "Undo", selected = state.undoDepth > 0, onClick = onUndo)
            PanelChip(label = "Redo", selected = state.redoDepth > 0, onClick = onRedo)
            if (state.playing) {
                PanelChip(label = "Pause", selected = true, onClick = onPause)
                PanelChip(label = "Stop", selected = false, onClick = onStop)
            } else {
                PanelChip(label = "Play", selected = false, onClick = onPlay)
            }
            PanelChip(label = "Close", selected = false, onClick = onExit)
        }
        HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
    }
}
