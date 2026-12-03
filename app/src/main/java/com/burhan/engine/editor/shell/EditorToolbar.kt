package com.burhan.engine.editor.shell

import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.BurhanAccent
import com.burhan.engine.editor.BurhanDivider
import com.burhan.engine.editor.BurhanPanel
import com.burhan.engine.editor.BurhanPanelAlt
import com.burhan.engine.editor.BurhanTextDim
import com.burhan.engine.editor.EditorState
import com.burhan.engine.editor.GizmoModeNames
import com.burhan.engine.editor.panels.PanelChip

/**
 * The editor's top bar.
 *
 * Row 1 is identity and transport (project, scene, save, history, playback, settings, exit).
 * Row 2 carries the editing tools and the panel toggles, and only exists on compact/medium
 * widths where a single row would either overflow or shrink the chips below a comfortable
 * touch target. Both rows scroll horizontally as a last resort so no control can ever be
 * unreachable on a narrow phone.
 */
@Composable
fun EditorToolbar(
    state: EditorState,
    layout: ShellLayout,
    panels: ShellPanels,
    onSave: () -> Unit,
    onUndo: () -> Unit,
    onRedo: () -> Unit,
    onGizmoMode: (String) -> Unit,
    onPlay: () -> Unit,
    onPause: () -> Unit,
    onResume: () -> Unit,
    onStop: () -> Unit,
    onSettings: () -> Unit,
    onExit: () -> Unit,
    onToggleLeft: (LeftDockTab) -> Unit,
    onToggleRight: (RightDockTab) -> Unit,
    onToggleConsole: () -> Unit,
) {
    // Play state drives which transport chips exist and whether editing is allowed.
    val transport = playbackUi(state.playing, state.paused)
    Column(modifier = Modifier.fillMaxWidth().background(BurhanPanel)) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState())
                .padding(horizontal = 8.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            NamePlate(state)
            ToolbarRule()
            PanelChip(label = "Save", selected = false, enabled = transport.canEdit, onClick = onSave)
            PanelChip(
                label = "Undo",
                selected = state.undoDepth > 0,
                enabled = transport.canEdit,
                onClick = onUndo
            )
            PanelChip(
                label = "Redo",
                selected = state.redoDepth > 0,
                enabled = transport.canEdit,
                onClick = onRedo
            )
            if (layout.toolbarRows == 1) {
                ToolbarRule()
                GizmoChips(state.gizmoMode, transport.canEdit, onGizmoMode)
                PanelToggleChips(panels, onToggleLeft, onToggleRight, onToggleConsole)
            }
            ToolbarRule()
            PlaybackChips(transport, onPlay, onPause, onResume, onStop)
            PanelChip(label = "Settings", selected = false, onClick = onSettings)
            PanelChip(label = "Close", selected = false, onClick = onExit)
        }

        if (layout.toolbarRows > 1) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .horizontalScroll(rememberScrollState())
                    .padding(start = 8.dp, end = 8.dp, bottom = 6.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                GizmoChips(state.gizmoMode, transport.canEdit, onGizmoMode)
                ToolbarRule()
                PanelToggleChips(panels, onToggleLeft, onToggleRight, onToggleConsole)
            }
        }

        HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
    }
}

@Composable
private fun NamePlate(state: EditorState) {
    Column(modifier = Modifier.widthIn(max = 190.dp)) {
        Text(
            text = state.projectName.ifEmpty { "Burhan" },
            style = MaterialTheme.typography.titleSmall,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
        Text(
            text = state.sceneName.ifEmpty { "no scene" },
            style = MaterialTheme.typography.bodySmall,
            color = BurhanTextDim,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
    }
}

@Composable
private fun ToolbarRule() {
    Column(
        modifier = Modifier.width(1.dp).height(22.dp).background(BurhanDivider)
    ) {}
}

@Composable
private fun GizmoChips(mode: String, enabled: Boolean, onGizmoMode: (String) -> Unit) {
    GizmoModeNames.forEach { (id, label) ->
        PanelChip(
            label = label,
            selected = mode == id,
            enabled = enabled,
            onClick = { onGizmoMode(id) }
        )
    }
}

@Composable
private fun PanelToggleChips(
    panels: ShellPanels,
    onToggleLeft: (LeftDockTab) -> Unit,
    onToggleRight: (RightDockTab) -> Unit,
    onToggleConsole: () -> Unit,
) {
    LeftDockTab.entries.forEach { tab ->
        PanelChip(
            label = tab.label,
            selected = panels.left == tab,
            onClick = { onToggleLeft(tab) }
        )
    }
    RightDockTab.entries.forEach { tab ->
        PanelChip(
            label = tab.label,
            selected = panels.right == tab,
            onClick = { onToggleRight(tab) }
        )
    }
    PanelChip(label = "Log", selected = panels.consoleOpen, onClick = onToggleConsole)
}

@Composable
private fun PlaybackChips(
    transport: PlaybackUi,
    onPlay: () -> Unit,
    onPause: () -> Unit,
    onResume: () -> Unit,
    onStop: () -> Unit,
) {
    transport.actions.forEach { action ->
        when (action) {
            TransportAction.Play ->
                PanelChip(label = action.label, selected = false, onClick = onPlay)
            TransportAction.Pause ->
                PanelChip(label = action.label, selected = true, onClick = onPause)
            TransportAction.Resume ->
                PanelChip(label = action.label, selected = true, onClick = onResume)
            TransportAction.Stop ->
                PanelChip(label = action.label, selected = false, onClick = onStop)
        }
    }
    transport.badge?.let { StaticChip(label = it, accent = true) }
}

/** A chip-shaped label that is not a control. Used for state that has no action yet. */
@Composable
private fun StaticChip(label: String, accent: Boolean) {
    Box(
        modifier = Modifier
            .background(if (accent) BurhanPanelAlt else BurhanPanel)
            .padding(horizontal = 10.dp, vertical = 6.dp)
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = if (accent) BurhanAccent else BurhanTextDim
        )
    }
}
