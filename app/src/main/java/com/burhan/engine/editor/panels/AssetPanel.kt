package com.burhan.engine.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.AssetItem
import com.burhan.engine.editor.BurhanBackground
import com.burhan.engine.editor.BurhanError
import com.burhan.engine.editor.BurhanTextDim
import com.burhan.engine.editor.EditorState

/** Asset database browser: built-in meshes plus everything imported into the project. */
@Composable
fun AssetPanel(state: EditorState, onImport: () -> Unit) {
    Column(modifier = Modifier.fillMaxSize().background(BurhanBackground)) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(10.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            PanelChip(label = "Import model…", selected = false, onClick = onImport)
            Spacer(Modifier.width(8.dp))
            Text(
                text = "${state.assets.size} assets",
                style = MaterialTheme.typography.bodySmall,
                color = BurhanTextDim
            )
        }
        if (state.assets.isEmpty()) {
            EmptyHint("No assets yet. Import a glTF/GLB model to populate the database.")
        } else {
            LazyColumn(modifier = Modifier.fillMaxSize()) {
                items(state.assets, key = { it.id }) { asset ->
                    AssetRow(asset)
                }
            }
        }
    }
}

@Composable
private fun AssetRow(asset: AssetItem) {
    Row(
        modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = if (asset.type == "mesh") "▣" else "▤",
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim
        )
        Spacer(Modifier.width(8.dp))
        Column(modifier = Modifier.weight(1f)) {
            Text(text = asset.name, style = MaterialTheme.typography.bodyMedium)
            Text(text = asset.path, style = MaterialTheme.typography.bodySmall, color = BurhanTextDim)
        }
        if (asset.missing) {
            Text(text = "missing", style = MaterialTheme.typography.bodySmall, color = BurhanError)
        }
    }
}
