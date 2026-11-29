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
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.BurhanBackground
import com.burhan.engine.editor.BurhanError
import com.burhan.engine.editor.BurhanSuccess
import com.burhan.engine.editor.BurhanTextDim
import com.burhan.engine.editor.BurhanWarning
import com.burhan.engine.editor.ConsoleLine

/** Engine log stream, newest at the bottom, auto-scrolling like a terminal. */
@Composable
fun ConsolePanel(lines: List<ConsoleLine>, modifier: Modifier = Modifier) {
    val listState = rememberLazyListState()
    LaunchedEffect(lines.size) {
        if (lines.isNotEmpty()) listState.animateScrollToItem(lines.size - 1)
    }
    LazyColumn(
        state = listState,
        modifier = modifier.fillMaxSize().background(BurhanBackground)
    ) {
        items(lines, key = { it.seq }) { line ->
            Row(modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 2.dp)) {
                Text(
                    text = line.level.take(1),
                    style = MaterialTheme.typography.bodySmall,
                    color = colorFor(line.level)
                )
                Spacer(Modifier.width(6.dp))
                Text(
                    text = line.tag,
                    style = MaterialTheme.typography.bodySmall,
                    color = BurhanTextDim,
                    modifier = Modifier.width(64.dp)
                )
                Text(text = line.message, style = MaterialTheme.typography.bodySmall)
            }
        }
    }
}

private fun colorFor(level: String) = when (level) {
    "ERROR" -> BurhanError
    "WARN" -> BurhanWarning
    "DEBUG" -> BurhanTextDim
    else -> BurhanSuccess
}
