package com.burhan.engine.editor.shell

import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Intrinsic sizes the adaptive shell is built from. The UI reads the same constants the layout
 * tests assert, so a test failure means the real screen changed, not a parallel model.
 */
object ShellDimens {
    /** One toolbar row: chip vertical padding (6+6) plus its text line (~26 dp total) and gaps. */
    const val TOOLBAR_ROW_DP = 38
    const val DIVIDER_DP = 1

    /** Header row of the open console sheet. A closed console occupies nothing. */
    const val CONSOLE_HANDLE_DP = 32
    const val CONSOLE_HEIGHT_FRACTION = 0.42f
    const val CONSOLE_MIN_HEIGHT_DP = 120
    const val CONSOLE_MAX_HEIGHT_DP = 260

    const val DRAWER_WIDTH_FRACTION = 0.88f
    const val DRAWER_MAX_WIDTH_DP = 340
}

/**
 * Space allocation for one composition: what the viewport actually gets once the toolbar,
 * docked panels and the console overlay have taken theirs.
 *
 * This is arithmetic, not rendering — it is the budget the Compose layout performs, extracted so
 * it can be asserted at real device widths (360, 411, 800, 1280 dp) in both orientations without
 * an emulator.
 */
data class ShellMetrics(
    val widthDp: Int,
    val heightDp: Int,
    val toolbarHeightDp: Int,
    val leftDockWidthDp: Int,
    val rightDockWidthDp: Int,
    val viewportWidthDp: Int,
    val viewportHeightDp: Int,
    val drawerWidthDp: Int,
    val consoleSheetHeightDp: Int,
) {
    val viewportWidthFraction: Float
        get() = if (widthDp <= 0) 0f else viewportWidthDp.toFloat() / widthDp

    val viewportHeightFraction: Float
        get() = if (heightDp <= 0) 0f else viewportHeightDp.toFloat() / heightDp
}

/**
 * Computes the allocation for [widthDp] x [heightDp].
 *
 * The console is an overlay, so it reduces the *viewport* height but never the window width. A
 * docked panel takes its column plus a one-pixel divider; a drawer takes nothing until opened.
 */
fun shellMetrics(
    widthDp: Int,
    heightDp: Int,
    layout: ShellLayout,
    panels: ShellPanels,
): ShellMetrics {
    val width = maxOf(widthDp, 0)
    val height = maxOf(heightDp, 0)

    val toolbar = layout.toolbarRows * ShellDimens.TOOLBAR_ROW_DP + ShellDimens.DIVIDER_DP
    val bodyHeight = maxOf(height - toolbar, 0)

    val leftDock = if (layout.leftMode == PanelMode.Dock && panels.isLeftOpen) {
        layout.leftDockWidthDp + ShellDimens.DIVIDER_DP
    } else {
        0
    }
    val rightDock = if (layout.rightMode == PanelMode.Dock && panels.isRightOpen) {
        layout.rightDockWidthDp + ShellDimens.DIVIDER_DP
    } else {
        0
    }
    val viewportWidth = maxOf(width - leftDock - rightDock, 0)

    val consoleSheet = if (panels.consoleOpen) {
        (bodyHeight * ShellDimens.CONSOLE_HEIGHT_FRACTION).roundToInt()
            .coerceIn(ShellDimens.CONSOLE_MIN_HEIGHT_DP, ShellDimens.CONSOLE_MAX_HEIGHT_DP) +
            ShellDimens.DIVIDER_DP
    } else {
        0
    }
    // A closed console is invisible: it is opened from the toolbar. Only an open sheet (plus its
    // header) overlaps the viewport.
    val consoleOverlay = if (panels.consoleOpen) {
        ShellDimens.CONSOLE_HANDLE_DP + ShellDimens.DIVIDER_DP + consoleSheet
    } else {
        0
    }
    val viewportHeight = maxOf(bodyHeight - consoleOverlay, 0)

    val drawerWidth = min(
        (width * ShellDimens.DRAWER_WIDTH_FRACTION).roundToInt(),
        ShellDimens.DRAWER_MAX_WIDTH_DP
    ).coerceAtLeast(0)

    return ShellMetrics(
        widthDp = width,
        heightDp = height,
        toolbarHeightDp = toolbar,
        leftDockWidthDp = leftDock,
        rightDockWidthDp = rightDock,
        viewportWidthDp = viewportWidth,
        viewportHeightDp = viewportHeight,
        drawerWidthDp = drawerWidth,
        consoleSheetHeightDp = consoleSheet,
    )
}
