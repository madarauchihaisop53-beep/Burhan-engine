package com.burhan.engine.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.BurhanAccent
import com.burhan.engine.editor.BurhanBackground
import com.burhan.engine.editor.BurhanWarning
import com.burhan.engine.editor.EditorState
import com.burhan.engine.editor.HierarchyNode

/** Scene tree. Tapping a node selects it; the engine answers with the new inspector payload. */
@Composable
fun HierarchyPanel(state: EditorState, onSelect: (String) -> Unit) {
    if (state.hierarchy.isEmpty()) {
        EmptyHint("Scene is empty. Ask the AI to build something, or import a model.")
        return
    }
    LazyColumn(modifier = Modifier.fillMaxSize().background(BurhanBackground)) {
        items(state.hierarchy, key = { it.id }) { node ->
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(if (node.id == state.selectedId) BurhanAccent.copy(alpha = 0.18f) else Color.Transparent)
                    .clickable { onSelect(node.id) }
                    .padding(start = 8.dp + (node.depth * 12).dp, end = 10.dp, top = 7.dp, bottom = 7.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(text = iconFor(node), style = androidx.compose.material3.MaterialTheme.typography.bodySmall)
                Spacer(Modifier.width(8.dp))
                Text(
                    text = node.name,
                    style = androidx.compose.material3.MaterialTheme.typography.bodyMedium,
                    fontWeight = if (node.id == state.selectedId) FontWeight.SemiBold else FontWeight.Normal,
                    modifier = Modifier.weight(1f)
                )
                if (node.hasScript) {
                    Text(
                        text = "lua",
                        style = androidx.compose.material3.MaterialTheme.typography.bodySmall,
                        color = BurhanWarning
                    )
                }
            }
        }
    }
}

private fun iconFor(node: HierarchyNode): String = when {
    node.hasCamera -> "◉"
    node.hasLight -> "☀"
    node.hasMesh -> "▣"
    else -> "○"
}
