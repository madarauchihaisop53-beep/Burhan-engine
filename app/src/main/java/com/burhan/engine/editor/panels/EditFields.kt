package com.burhan.engine.editor.panels

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.burhan.engine.editor.BurhanAccent
import com.burhan.engine.editor.BurhanDivider
import com.burhan.engine.editor.BurhanPanelAlt
import com.burhan.engine.editor.BurhanText
import com.burhan.engine.editor.BurhanTextDim
import java.util.Locale

/**
 * Three editable numeric fields for a transform row.
 *
 * Values are committed on IME "done" (or when focus leaves through Apply). The engine treats
 * each commit as one undoable step, so the user can undo an experiment in one tap.
 */
@Composable
fun EditableVectorRow(
    label: String,
    values: List<Float>,
    onCommit: (List<Float>) -> Unit
) {
    var x by remember(values) { mutableStateOf(format(values.getOrElse(0) { 0f })) }
    var y by remember(values) { mutableStateOf(format(values.getOrElse(1) { 0f })) }
    var z by remember(values) { mutableStateOf(format(values.getOrElse(2) { 0f })) }

    fun commit() {
        val parsed = listOf(x, y, z).mapNotNull { it.toFloatOrNull() }
        if (parsed.size == 3) onCommit(parsed)
    }

    Column(modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp)) {
        Text(text = label, style = MaterialTheme.typography.bodySmall, color = BurhanTextDim)
        Row(
            modifier = Modifier.fillMaxWidth().padding(top = 4.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            NumberField(value = x, onValueChange = { x = it }, onCommit = ::commit, modifier = Modifier.weight(1f))
            NumberField(value = y, onValueChange = { y = it }, onCommit = ::commit, modifier = Modifier.weight(1f))
            NumberField(value = z, onValueChange = { z = it }, onCommit = ::commit, modifier = Modifier.weight(1f))
            PanelChip(label = "Set", selected = false, onClick = ::commit)
        }
    }
}

/** Single editable number with a compact editor look. */
@Composable
fun NumberField(
    value: String,
    onValueChange: (String) -> Unit,
    onCommit: () -> Unit,
    modifier: Modifier = Modifier
) {
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        modifier = modifier.width(64.dp),
        singleLine = true,
        textStyle = LocalTextStyle.current.copy(fontSize = 12.sp, color = BurhanText),
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number, imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions(onDone = { onCommit() }),
        colors = OutlinedTextFieldDefaults.colors(
            focusedBorderColor = BurhanAccent,
            unfocusedBorderColor = BurhanDivider,
            focusedContainerColor = BurhanPanelAlt,
            unfocusedContainerColor = BurhanPanelAlt,
            focusedTextColor = BurhanText,
            unfocusedTextColor = BurhanText
        )
    )
}

private fun format(value: Float): String = String.format(Locale.US, "%.2f", value)
