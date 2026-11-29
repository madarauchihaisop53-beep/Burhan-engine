package com.burhan.engine.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import com.burhan.engine.ai.AiMessage
import com.burhan.engine.ai.AiRole
import com.burhan.engine.editor.BurhanAccent
import com.burhan.engine.editor.BurhanBackground
import com.burhan.engine.editor.BurhanDivider
import com.burhan.engine.editor.BurhanPanelAlt
import com.burhan.engine.editor.BurhanSuccess
import com.burhan.engine.editor.BurhanText
import com.burhan.engine.editor.BurhanTextDim
import com.burhan.engine.editor.BurhanWarning

/**
 * The AI dock: provider status, permission mode, transcript and prompt box.
 *
 * Tool calls appear inline as they execute, so the user can see exactly what the agent is
 * doing to the scene, and can stop it at any time.
 */
@Composable
fun AiPanel(
    messages: List<AiMessage>,
    providerSummary: String,
    mode: String,
    busy: Boolean,
    onSend: (String) -> Unit,
    onStop: () -> Unit,
    onModeChange: (String) -> Unit,
    onOpenSettings: () -> Unit
) {
    var draft by remember { mutableStateOf("") }
    val listState = rememberLazyListState()

    LaunchedEffect(messages.size) {
        if (messages.isNotEmpty()) listState.animateScrollToItem(messages.size - 1)
    }

    Column(modifier = Modifier.fillMaxSize().background(BurhanBackground)) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(8.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            PanelChip(label = providerSummary, selected = false, onClick = onOpenSettings)
        }
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            PermissionModes.forEach { (id, label) ->
                PanelChip(label = label, selected = mode == id, onClick = { onModeChange(id) })
            }
        }
        Spacer(Modifier.height(8.dp))
        LazyColumn(state = listState, modifier = Modifier.weight(1f).fillMaxWidth()) {
            items(messages) { message -> MessageRow(message) }
        }
        Row(
            modifier = Modifier.fillMaxWidth().padding(8.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            OutlinedTextField(
                value = draft,
                onValueChange = { draft = it },
                modifier = Modifier.weight(1f),
                placeholder = { Text("Ask the engine to build something…", style = MaterialTheme.typography.bodySmall) },
                textStyle = MaterialTheme.typography.bodyMedium,
                maxLines = 4,
                keyboardOptions = androidx.compose.foundation.text.KeyboardOptions(imeAction = ImeAction.Send),
                colors = OutlinedTextFieldDefaults.colors(
                    focusedBorderColor = BurhanAccent,
                    unfocusedBorderColor = BurhanDivider,
                    focusedContainerColor = BurhanPanelAlt,
                    unfocusedContainerColor = BurhanPanelAlt,
                    focusedTextColor = BurhanText,
                    unfocusedTextColor = BurhanText
                )
            )
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                PanelChip(
                    label = if (busy) "Stop" else "Send",
                    selected = busy,
                    onClick = {
                        if (busy) {
                            onStop()
                        } else if (draft.isNotBlank()) {
                            onSend(draft.trim())
                            draft = ""
                        }
                    }
                )
                PanelChip(label = "Key…", selected = false, onClick = onOpenSettings)
            }
        }
    }
}

@Composable
private fun MessageRow(message: AiMessage) {
    val (label, color) = when (message.role) {
        AiRole.User -> "You" to BurhanAccent
        AiRole.Assistant -> "Agent" to BurhanSuccess
        AiRole.Tool -> (message.toolName ?: "tool") to BurhanWarning
        AiRole.System -> "Engine" to BurhanTextDim
    }
    Column(modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 4.dp)) {
        Text(text = label, style = MaterialTheme.typography.labelSmall, color = color)
        Text(text = message.text, style = MaterialTheme.typography.bodySmall, color = BurhanText)
    }
}

private val PermissionModes = listOf(
    "assisted" to "Assisted",
    "autonomous_scene" to "Scene",
    "autonomous_project" to "Project",
    "autonomous_full" to "Full"
)
