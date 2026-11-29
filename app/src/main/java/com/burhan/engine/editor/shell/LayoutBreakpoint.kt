package com.burhan.engine.editor.shell

/**
 * Width classes for the editor shell.
 *
 * The editor is phone-first: on a narrow window every panel is an overlay so the viewport keeps
 * most of the screen; on a tablet the docks sit beside the viewport like a desktop editor.
 * Thresholds are in density-independent pixels and match the usual window-size classes
 * (compact < 600, medium 600..899, expanded >= 900).
 */
enum class LayoutBreakpoint {
    Compact,
    Medium,
    Expanded,
}

object Breakpoints {
    /** Below this width the editor shows drawers only. */
    const val COMPACT_MAX_DP = 600

    /** At and above this width both docks can stay open beside the viewport. */
    const val MEDIUM_MAX_DP = 900

    fun forWidth(widthDp: Int): LayoutBreakpoint = when {
        widthDp < COMPACT_MAX_DP -> LayoutBreakpoint.Compact
        widthDp < MEDIUM_MAX_DP -> LayoutBreakpoint.Medium
        else -> LayoutBreakpoint.Expanded
    }
}

/** How a side panel is presented at the current width. */
enum class PanelMode {
    /** Slides over the viewport with a scrim; the viewport keeps its full width. */
    Drawer,

    /** Occupies its own column beside the viewport. */
    Dock,
}

/**
 * Resolved shell geometry. Everything the UI needs is decided here, so the layout rules stay
 * testable on the JVM without an Android device.
 */
data class ShellLayout(
    val breakpoint: LayoutBreakpoint,
    val leftMode: PanelMode,
    val rightMode: PanelMode,
    val consoleOpenByDefault: Boolean,
    /** 2 on phones/tablets (a second toolbar row for tools + panel toggles), 1 on wide screens. */
    val toolbarRows: Int,
    val leftDockWidthDp: Int,
    val rightDockWidthDp: Int,
) {
    val usesLeftDrawer: Boolean get() = leftMode == PanelMode.Drawer
    val usesRightDrawer: Boolean get() = rightMode == PanelMode.Drawer
    val usesAnyDrawer: Boolean get() = usesLeftDrawer || usesRightDrawer

    companion object {
        fun forBreakpoint(breakpoint: LayoutBreakpoint): ShellLayout = when (breakpoint) {
            LayoutBreakpoint.Compact -> ShellLayout(
                breakpoint = breakpoint,
                leftMode = PanelMode.Drawer,
                rightMode = PanelMode.Drawer,
                consoleOpenByDefault = false,
                toolbarRows = 2,
                leftDockWidthDp = 240,
                rightDockWidthDp = 300,
            )

            LayoutBreakpoint.Medium -> ShellLayout(
                breakpoint = breakpoint,
                leftMode = PanelMode.Dock,
                rightMode = PanelMode.Drawer,
                consoleOpenByDefault = false,
                toolbarRows = 2,
                leftDockWidthDp = 232,
                rightDockWidthDp = 300,
            )

            LayoutBreakpoint.Expanded -> ShellLayout(
                breakpoint = breakpoint,
                leftMode = PanelMode.Dock,
                rightMode = PanelMode.Dock,
                consoleOpenByDefault = true,
                toolbarRows = 1,
                leftDockWidthDp = 212,
                rightDockWidthDp = 286,
            )
        }

        fun forWidth(widthDp: Int): ShellLayout = forBreakpoint(Breakpoints.forWidth(widthDp))
    }
}
