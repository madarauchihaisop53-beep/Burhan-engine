package com.burhan.engine.editor.shell

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.listSaver
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.burhan.engine.editor.BurhanBackground
import com.burhan.engine.editor.BurhanDivider
import com.burhan.engine.editor.BurhanPanel
import com.burhan.engine.editor.BurhanTextDim
import com.burhan.engine.editor.panels.PanelChip

/** Survives rotation and process death without re-opening panels the user closed. */
val ShellPanelsSaver = listSaver<ShellPanels, String>(
    save = { panels ->
        listOf(
            panels.left?.name ?: "",
            panels.right?.name ?: "",
            panels.consoleOpen.toString(),
            panels.leftTab.name,
            panels.rightTab.name
        )
    },
    restore = { saved ->
        ShellPanels(
            left = LeftDockTab.entries.firstOrNull { it.name == saved.getOrNull(0) },
            right = RightDockTab.entries.firstOrNull { it.name == saved.getOrNull(1) },
            consoleOpen = saved.getOrNull(2)?.toBoolean() ?: false,
            leftTab = LeftDockTab.entries.firstOrNull { it.name == saved.getOrNull(3) }
                ?: LeftDockTab.Hierarchy,
            rightTab = RightDockTab.entries.firstOrNull { it.name == saved.getOrNull(4) }
                ?: RightDockTab.Inspector
        )
    }
)

/**
 * Adaptive editor layout.
 *
 * The viewport is the anchor: it is always the middle child of the same `Row`, even when both
 * docks are closed, because moving a `GLSurfaceView` between composition slots would recreate
 * the surface and lose the GL context. Panels open beside it on wide screens and slide over it
 * on phones.
 */
@Composable
fun EditorShell(
    layout: ShellLayout,
    panels: ShellPanels,
    onPanelsChange: (ShellPanels) -> Unit,
    toolbar: @Composable () -> Unit,
    viewport: @Composable (Modifier) -> Unit,
    leftContent: @Composable (LeftDockTab) -> Unit,
    rightContent: @Composable (RightDockTab) -> Unit,
    consoleContent: @Composable () -> Unit,
) {
    BoxWithConstraints(modifier = Modifier.fillMaxSize().background(BurhanBackground)) {
        // The same allocation the layout tests assert, computed from the real constraints.
        val metrics = shellMetrics(
            widthDp = maxWidth.value.toInt(),
            heightDp = maxHeight.value.toInt(),
            layout = layout,
            panels = panels
        )

        Column(modifier = Modifier.fillMaxSize()) {
            toolbar()
            HorizontalDivider(color = BurhanDivider, thickness = 1.dp)

            Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
                Row(modifier = Modifier.fillMaxSize()) {
                    SideColumn(
                        visible = layout.leftMode == PanelMode.Dock && panels.isLeftOpen,
                        width = layout.leftDockWidthDp.dp,
                        tabs = LeftDockTab.entries.map { it.label },
                        selectedLabel = panels.left?.label,
                        onSelect = { index ->
                            onPanelsChange(panels.toggleLeft(LeftDockTab.entries[index]))
                        },
                        onClose = { onPanelsChange(panels.copy(left = null)) }
                    ) {
                        val tab = panels.left
                        if (tab != null) leftContent(tab)
                    }

                    Box(modifier = Modifier.weight(1f).fillMaxHeight()) {
                        viewport(Modifier.fillMaxSize())
                    }

                    SideColumn(
                        visible = layout.rightMode == PanelMode.Dock && panels.isRightOpen,
                        width = layout.rightDockWidthDp.dp,
                        tabs = RightDockTab.entries.map { it.label },
                        selectedLabel = panels.right?.label,
                        onSelect = { index ->
                            onPanelsChange(panels.toggleRight(RightDockTab.entries[index]))
                        },
                        onClose = { onPanelsChange(panels.copy(right = null)) }
                    ) {
                        val tab = panels.right
                        if (tab != null) rightContent(tab)
                    }
                }

                val leftDrawer = layout.leftMode == PanelMode.Drawer && panels.isLeftOpen
                val rightDrawer = layout.rightMode == PanelMode.Drawer && panels.isRightOpen
                if (leftDrawer || rightDrawer) {
                    Scrim(onDismiss = { onPanelsChange(panels.closeAll()) })
                }
                if (leftDrawer) {
                    DrawerColumn(
                        alignment = Alignment.CenterStart,
                        width = metrics.drawerWidthDp.dp,
                        tabs = LeftDockTab.entries.map { it.label },
                        selectedLabel = panels.left?.label,
                        onSelect = { index ->
                            onPanelsChange(
                                panels.toggleLeft(LeftDockTab.entries[index], exclusive = true)
                            )
                        },
                        onClose = { onPanelsChange(panels.copy(left = null)) }
                    ) {
                        val tab = panels.left
                        if (tab != null) leftContent(tab)
                    }
                }
                if (rightDrawer) {
                    DrawerColumn(
                        alignment = Alignment.CenterEnd,
                        width = metrics.drawerWidthDp.dp,
                        tabs = RightDockTab.entries.map { it.label },
                        selectedLabel = panels.right?.label,
                        onSelect = { index ->
                            onPanelsChange(
                                panels.toggleRight(RightDockTab.entries[index], exclusive = true)
                            )
                        },
                        onClose = { onPanelsChange(panels.copy(right = null)) }
                    ) {
                        val tab = panels.right
                        if (tab != null) rightContent(tab)
                    }
                }

                ConsoleSheet(
                    open = panels.consoleOpen,
                    sheetHeight = metrics.consoleSheetHeightDp.dp,
                    onToggle = { onPanelsChange(panels.toggleConsole()) },
                    content = consoleContent
                )
            }
        }
    }
}

/**
 * A docked side column.
 *
 * Always composed and always exactly one layout node, so the viewport keeps the same index in
 * its parent `Row` whether the dock is open or closed. If the slot emitted a different number of
 * siblings, closing a panel would shift the viewport's position and Compose would rebuild the
 * `AndroidView`, recreating the GL surface.
 */
@Composable
private fun SideColumn(
    visible: Boolean,
    width: Dp,
    tabs: List<String>,
    selectedLabel: String?,
    onSelect: (Int) -> Unit,
    onClose: () -> Unit,
    content: @Composable () -> Unit,
) {
    if (!visible) {
        Spacer(modifier = Modifier.width(0.dp).fillMaxHeight())
        return
    }
    Row(modifier = Modifier.width(width).fillMaxHeight().background(BurhanPanel)) {
        Column(modifier = Modifier.width(width - 1.dp).fillMaxHeight()) {
            DockTabs(tabs = tabs, selectedLabel = selectedLabel, onSelect = onSelect, onClose = onClose)
            Box(modifier = Modifier.weight(1f).fillMaxWidth()) { content() }
        }
        Box(modifier = Modifier.width(1.dp).fillMaxHeight().background(BurhanDivider))
    }
}

/** A side panel that slides over the viewport on compact widths. */
@Composable
private fun BoxScope.DrawerColumn(
    alignment: Alignment,
    width: Dp,
    tabs: List<String>,
    selectedLabel: String?,
    onSelect: (Int) -> Unit,
    onClose: () -> Unit,
    content: @Composable () -> Unit,
) {
    Column(
        modifier = Modifier
            .align(alignment)
            .fillMaxHeight()
            .width(width)
            .background(BurhanPanel)
    ) {
        DockTabs(tabs = tabs, selectedLabel = selectedLabel, onSelect = onSelect, onClose = onClose)
        Box(modifier = Modifier.weight(1f).fillMaxWidth()) { content() }
    }
}

@Composable
private fun DockTabs(
    tabs: List<String>,
    selectedLabel: String?,
    onSelect: (Int) -> Unit,
    onClose: () -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth().padding(6.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        tabs.forEachIndexed { index, label ->
            PanelChip(
                label = label,
                selected = selectedLabel == label,
                onClick = { onSelect(index) }
            )
        }
        Spacer(modifier = Modifier.weight(1f))
        PanelChip(label = "✕", selected = false, onClick = onClose)
    }
    HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
}

@Composable
private fun BoxScope.Scrim(onDismiss: () -> Unit) {
    val interaction = remember { MutableInteractionSource() }
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color.Black.copy(alpha = 0.45f))
            .clickable(
                interactionSource = interaction,
                indication = null,
                onClick = onDismiss
            )
    )
}

@Composable
private fun BoxScope.ConsoleSheet(
    open: Boolean,
    sheetHeight: Dp,
    onToggle: () -> Unit,
    content: @Composable () -> Unit,
) {
    // A closed console is not composed at all: it costs the viewport nothing and is opened from
    // the toolbar's Log chip. An open one shows a header with its own Hide control.
    if (!open) return

    Column(
        modifier = Modifier
            .align(Alignment.BottomCenter)
            .fillMaxWidth()
            .background(BurhanPanel)
    ) {
        HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .height(ShellDimens.CONSOLE_HANDLE_DP.dp)
                .clickable(onClick = onToggle)
                .padding(horizontal = 10.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(text = "CONSOLE", style = MaterialTheme.typography.labelSmall)
            Spacer(modifier = Modifier.weight(1f))
            Text(
                text = "Hide",
                style = MaterialTheme.typography.bodySmall,
                color = BurhanTextDim
            )
        }
        HorizontalDivider(color = BurhanDivider, thickness = 1.dp)
        Box(modifier = Modifier.fillMaxWidth().height(sheetHeight)) { content() }
    }
}
