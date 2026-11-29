package com.burhan.engine.editor

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.AlertDialog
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
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import com.burhan.engine.ai.AiProvider
import com.burhan.engine.editor.panels.PanelChip
import com.burhan.engine.settings.AiSettings

/**
 * Provider setup. The API key is written straight into the Keystore-backed [AiSettings];
 * it is never echoed back into the UI, logged, or stored in the project.
 */
@Composable
fun AiSettingsDialog(
    settings: AiSettings,
    onDismiss: () -> Unit,
    onSave: (AiProvider, String, String, String, String) -> Unit,
    onClearKey: () -> Unit
) {
    var provider by remember { mutableStateOf(settings.provider) }
    var endpoint by remember { mutableStateOf(settings.endpoint) }
    var model by remember { mutableStateOf(settings.model) }
    var key by remember { mutableStateOf("") }
    var mode by remember { mutableStateOf(settings.permissionMode) }

    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = BurhanPanel,
        title = { Text("AI provider", style = MaterialTheme.typography.titleSmall) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    AiProvider.entries.forEach { entry ->
                        PanelChip(
                            label = entry.label,
                            selected = provider == entry,
                            onClick = {
                                provider = entry
                                if (endpoint.isBlank() || endpoint == settings.endpoint) {
                                    endpoint = entry.defaultEndpoint
                                }
                                if (model.isBlank() || model == settings.model) {
                                    model = entry.defaultModel
                                }
                            }
                        )
                    }
                }
                Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    ModeOptions.forEach { (id, label) ->
                        PanelChip(label = label, selected = mode == id, onClick = { mode = id })
                    }
                }
                Text(
                    text = "Modes: Assisted can only read the scene; Scene may build objects; " +
                        "Project may also write scripts; Full allows both.",
                    style = MaterialTheme.typography.bodySmall,
                    color = BurhanTextDim
                )
                Spacer(Modifier.height(2.dp))
                OutlinedTextField(
                    value = endpoint,
                    onValueChange = { endpoint = it },
                    label = { Text("Endpoint") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                    colors = dialogColors()
                )
                OutlinedTextField(
                    value = model,
                    onValueChange = { model = it },
                    label = { Text("Model") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                    colors = dialogColors()
                )
                OutlinedTextField(
                    value = key,
                    onValueChange = { key = it },
                    label = { Text(if (settings.hasApiKey()) "API key (stored in Keystore)" else "API key") },
                    singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    modifier = Modifier.fillMaxWidth(),
                    colors = dialogColors()
                )
                Text(
                    text = "Leave the key empty to keep the stored one. Keys never leave the device " +
                        "except in requests to the provider you choose.",
                    style = MaterialTheme.typography.bodySmall,
                    color = BurhanTextDim
                )
            }
        },
        confirmButton = {
            TextButton(onClick = { onSave(provider, endpoint, model, key, mode) }) { Text("Save") }
        },
        dismissButton = {
            Row {
                TextButton(onClick = onClearKey) { Text("Delete key") }
                Spacer(Modifier.width(4.dp))
                TextButton(onClick = onDismiss) { Text("Cancel") }
            }
        }
    )
}

@Composable
private fun dialogColors() = OutlinedTextFieldDefaults.colors(
    focusedTextColor = BurhanText,
    unfocusedTextColor = BurhanText,
    focusedBorderColor = BurhanAccent,
    unfocusedBorderColor = BurhanDivider,
    focusedLabelColor = BurhanAccent,
    unfocusedLabelColor = BurhanTextDim,
    focusedContainerColor = BurhanPanelAlt,
    unfocusedContainerColor = BurhanPanelAlt
)

private val ModeOptions = listOf(
    "assisted" to "Assisted",
    "autonomous_scene" to "Scene",
    "autonomous_project" to "Project",
    "autonomous_full" to "Full"
)
