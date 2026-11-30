package com.burhan.engine.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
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
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.BurhanAccent
import com.burhan.engine.editor.BurhanBackground
import com.burhan.engine.editor.BurhanDivider
import com.burhan.engine.editor.BurhanPanelAlt
import com.burhan.engine.editor.BurhanSuccess
import com.burhan.engine.editor.BurhanText
import com.burhan.engine.editor.BurhanTextDim
import com.burhan.engine.editor.BurhanWarning
import com.burhan.engine.editor.BodyTypeNames
import com.burhan.engine.editor.EditorState
import com.burhan.engine.editor.GizmoModeNames
import com.burhan.engine.editor.InputTrace
import java.util.Locale

/**
 * Inspector for the selected entity.
 *
 * Values are read-only text for now: editing is done through transform fields in the next
 * milestone (the native commands already exist and are tested).
 */
@Composable
fun InspectorPanel(
    state: EditorState,
    onGizmoMode: (String) -> Unit,
    onFocus: () -> Unit,
    onTransform: (position: List<Float>?, rotation: List<Float>?, scale: List<Float>?) -> Unit,
    onMaterial: (baseColor: List<Float>?, metallic: Float?, roughness: Float?) -> Unit
) {
    val inspector = state.inspector
    if (inspector == null) {
        EmptyHint("Nothing selected. Tap an object in the viewport or the hierarchy.")
        return
    }
    Column(
        modifier = Modifier
            .fillMaxSize()
            .background(BurhanBackground)
            .verticalScroll(rememberScrollState())
            .padding(10.dp)
    ) {
        Text(text = inspector.name, style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.SemiBold)
        Text(
            text = "#${inspector.id}",
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim
        )
        Spacer(Modifier.height(10.dp))

        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            GizmoModeNames.forEach { (id, label) ->
                PanelChip(
                    label = label,
                    selected = state.gizmoMode == id,
                    onClick = { onGizmoMode(id) }
                )
            }
            PanelChip(label = "Focus", selected = false, onClick = onFocus)
        }

        Section("Transform")
        EditableVectorRow("Position", inspector.position) { onTransform(it, null, null) }
        EditableVectorRow("Rotation (°)", inspector.rotation) { onTransform(null, it, null) }
        EditableVectorRow("Scale", inspector.scale) { onTransform(null, null, it) }
        PanelChip(
            label = "Reset rotation",
            selected = false,
            onClick = { onTransform(null, listOf(0f, 0f, 0f), null) }
        )

        Section("Rendering")
        if (inspector.hasMesh) {
            InfoRow("Mesh", inspector.meshAsset ?: "—")
            InfoRow("Material", inspector.materialName ?: "—")
            SwatchRow(inspector.baseColor)
            EditableVectorRow("Base colour", inspector.baseColor) { onMaterial(it, null, null) }
            NumberRow("Metallic", inspector.metallic) { onMaterial(null, it, null) }
            NumberRow("Roughness", inspector.roughness) { onMaterial(null, null, it) }
            if (inspector.emissive.any { it > 0.001f }) {
                InfoRow("Emissive", inspector.emissive.joinToString { format(it) })
            }
        } else {
            Text(text = "No mesh component", style = MaterialTheme.typography.bodySmall, color = BurhanTextDim)
        }

        if (inspector.hasRigidBody) {
            Section("Physics")
            InfoRow("Body", BodyTypeNames.getOrElse(inspector.bodyType) { "unknown" })
            InfoRow("Mass", format(inspector.mass))
        }

        inspector.scriptPath?.let { path ->
            Section("Script")
            InfoRow("Lua", path)
            Text(
                text = "Scripts run while the scene is playing.",
                style = MaterialTheme.typography.bodySmall,
                color = BurhanTextDim
            )
        }

        if (inspector.lightEnabled) {
            Section("Light")
            Text(text = "Light component attached", style = MaterialTheme.typography.bodySmall, color = BurhanWarning)
        }
    }
}

@Composable
private fun Section(title: String) {
    Spacer(Modifier.height(14.dp))
    HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
    Spacer(Modifier.height(8.dp))
    Text(
        text = title.uppercase(),
        style = MaterialTheme.typography.labelSmall,
        color = BurhanTextDim,
        modifier = Modifier.padding(bottom = 6.dp)
    )
}

@Composable
private fun InfoRow(label: String, value: String) {
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 3.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim,
            modifier = Modifier.weight(1f)
        )
        Text(text = value, style = MaterialTheme.typography.bodyMedium)
    }
}

@Composable
private fun NumberRow(label: String, value: Float, onCommit: (Float) -> Unit) {
    var text by remember(value) { mutableStateOf(format(value)) }
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 3.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim,
            modifier = Modifier.weight(1f)
        )
        NumberField(value = text, onValueChange = { text = it }, onCommit = { text.toFloatOrNull()?.let(onCommit) })
    }
}

@Composable
private fun VectorRow(label: String, values: List<Float>) {
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 3.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim,
            modifier = Modifier.weight(1f)
        )
        Text(
            text = values.joinToString("  ") { format(it) },
            style = MaterialTheme.typography.bodySmall,
            color = BurhanText
        )
    }
}

@Composable
private fun SwatchRow(color: List<Float>) {
    val safe = color.take(3).map { it.coerceIn(0f, 1f) }
    val composeColor = if (safe.size == 3) Color(safe[0], safe[1], safe[2]) else BurhanPanelAlt
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = "Base colour",
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim,
            modifier = Modifier.weight(1f)
        )
        Box(
            modifier = Modifier
                .height(16.dp)
                .fillMaxWidth(0.35f)
                .clip(RoundedCornerShape(3.dp))
                .background(composeColor)
        )
    }
}

@Composable
fun PanelChip(label: String, selected: Boolean, enabled: Boolean = true, onClick: () -> Unit) {
    // Where this chip sits in the window, for the input trace only. A plain holder, not
    // snapshot state, so measuring never triggers a recomposition.
    val placement = remember { ChipPlacement() }
    Box(
        modifier = Modifier
            .onGloballyPositioned { placement.bounds = it.boundsInWindow() }
            .clip(RoundedCornerShape(4.dp))
            .background(if (selected) BurhanAccent.copy(alpha = 0.22f) else BurhanPanelAlt)
            .clickable(enabled = enabled) {
                val bounds = placement.bounds
                InputTrace.tap(label, bounds?.center?.x, bounds?.center?.y)
                onClick()
            }
            .padding(horizontal = 10.dp, vertical = 6.dp)
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = when {
                !enabled -> BurhanTextDim.copy(alpha = 0.45f)
                selected -> BurhanAccent
                else -> BurhanText
            }
        )
    }
}

private fun format(value: Float): String = String.format(Locale.US, "%.2f", value)

/** Mutable, non-observable holder used by [PanelChip] for its window bounds. */
private class ChipPlacement {
    var bounds: Rect? = null
}
