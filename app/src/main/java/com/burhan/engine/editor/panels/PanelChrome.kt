package com.burhan.engine.editor.panels

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.BurhanDivider
import com.burhan.engine.editor.BurhanPanel
import com.burhan.engine.editor.BurhanTextDim

/** Shared panel header so every dock looks like part of the same editor. */
@Composable
fun PanelHeader(title: String, trailing: (@Composable () -> Unit)? = null) {
    Column(modifier = Modifier.fillMaxWidth().background(BurhanPanel)) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text(text = title.uppercase(), style = androidx.compose.material3.MaterialTheme.typography.labelSmall)
            trailing?.invoke()
        }
        HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
    }
}

@Composable
fun EmptyHint(text: String) {
    Text(
        text = text,
        style = androidx.compose.material3.MaterialTheme.typography.bodySmall,
        color = BurhanTextDim,
        modifier = Modifier.fillMaxWidth().padding(12.dp)
    )
}
