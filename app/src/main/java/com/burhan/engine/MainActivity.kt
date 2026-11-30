package com.burhan.engine

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.BurhanAccent
import com.burhan.engine.editor.BurhanBackground
import com.burhan.engine.editor.BurhanDivider
import com.burhan.engine.editor.BurhanPanel
import com.burhan.engine.editor.BurhanPanelAlt
import com.burhan.engine.editor.BurhanText
import com.burhan.engine.editor.BurhanTextDim
import com.burhan.engine.editor.BurhanTheme
import com.burhan.engine.editor.EditorActivity
import com.burhan.engine.editor.panels.PanelChip
import com.burhan.engine.nativebridge.BurhanNative
import com.burhan.engine.project.ProjectStore

/** Project manager: pick a project, open the editor. */
class MainActivity : ComponentActivity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        // Same insets contract as the editor: the window is edge-to-edge on Android 15+, so the
        // list pads the system bars itself instead of drawing under them.
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT)
        )
        super.onCreate(savedInstanceState)
        val store = ProjectStore(filesDir)
        val version = if (BurhanNative.load()) BurhanNative.nativeVersion() else "native library unavailable"

        setContent {
            BurhanTheme {
                ProjectManagerScreen(
                    store = store,
                    version = version,
                    onOpen = { project -> startActivity(EditorActivity.intent(this, project.name)) }
                )
            }
        }
    }
}

@Composable
private fun ProjectManagerScreen(
    store: ProjectStore,
    version: String,
    onOpen: (ProjectStore.Project) -> Unit
) {
    var projects by remember { mutableStateOf(store.list()) }
    var showCreate by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf<String?>(null) }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .background(BurhanBackground)
            .windowInsetsPadding(WindowInsets.safeDrawing)
            .padding(20.dp)
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f)) {
                Text(text = "BURHAN ENGINE", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                Text(text = version, style = MaterialTheme.typography.bodySmall, color = BurhanTextDim)
            }
            PanelChip(label = "New project", selected = true, onClick = { showCreate = true })
        }
        Spacer(Modifier.height(16.dp))
        HorizontalDivider(color = BurhanDivider)
        Spacer(Modifier.height(8.dp))
        if (projects.isEmpty()) {
            Text(
                text = "No projects yet. Create one to start building a scene.",
                style = MaterialTheme.typography.bodyMedium,
                color = BurhanTextDim,
                modifier = Modifier.padding(vertical = 24.dp)
            )
        } else {
            LazyColumn(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(projects, key = { it.name }) { project ->
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(6.dp))
                            .background(BurhanPanel)
                            .clickable { onOpen(project) }
                            .padding(14.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(text = project.name, style = MaterialTheme.typography.bodyLarge)
                            Text(
                                text = if (project.hasScene) "scene saved" else "empty scene will be created",
                                style = MaterialTheme.typography.bodySmall,
                                color = BurhanTextDim
                            )
                        }
                        Text(text = "Open", style = MaterialTheme.typography.bodyMedium, color = BurhanAccent)
                        Spacer(Modifier.width(16.dp))
                        TextButton(onClick = {
                            store.delete(project.name)
                            projects = store.list()
                        }) {
                            Text(text = "Delete", color = BurhanTextDim)
                        }
                    }
                }
            }
        }
        error?.let {
            Spacer(Modifier.height(12.dp))
            Text(text = it, style = MaterialTheme.typography.bodySmall, color = BurhanAccent)
        }
    }

    if (showCreate) {
        var name by remember { mutableStateOf("My Game") }
        AlertDialog(
            onDismissRequest = { showCreate = false },
            containerColor = BurhanPanel,
            title = { Text("New project", style = MaterialTheme.typography.titleSmall) },
            text = {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    label = { Text("Project name") },
                    singleLine = true,
                    colors = OutlinedTextFieldDefaults.colors(
                        focusedTextColor = BurhanText,
                        unfocusedTextColor = BurhanText,
                        focusedBorderColor = BurhanAccent,
                        unfocusedBorderColor = BurhanDivider,
                        focusedContainerColor = BurhanPanelAlt,
                        unfocusedContainerColor = BurhanPanelAlt
                    )
                )
            },
            confirmButton = {
                TextButton(onClick = {
                    val result = store.create(name)
                    result.onSuccess {
                        showCreate = false
                        error = null
                        projects = store.list()
                        onOpen(it)
                    }.onFailure {
                        error = it.message
                        showCreate = false
                    }
                }) { Text("Create") }
            },
            dismissButton = {
                TextButton(onClick = { showCreate = false }) { Text("Cancel") }
            }
        )
    }
}
