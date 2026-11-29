package com.burhan.engine.editor.shell

/** Tabs hosted by the left dock. Labels are short on purpose: they are toolbar chips too. */
enum class LeftDockTab(val label: String) {
    Hierarchy("Tree"),
    Assets("Assets"),
}

/** Tabs hosted by the right dock. */
enum class RightDockTab(val label: String) {
    Inspector("Inspect"),
    Ai("AI"),
}

/**
 * Which panels are currently open. `null` means the side is closed, which is how a phone gets
 * its viewport back: nothing is reserved for a panel that is not visible.
 */
data class ShellPanels(
    val left: LeftDockTab? = null,
    val right: RightDockTab? = null,
    val consoleOpen: Boolean = false,
) {
    val isLeftOpen: Boolean get() = left != null
    val isRightOpen: Boolean get() = right != null
    val anyOpen: Boolean get() = left != null || right != null || consoleOpen

    /**
     * Tap-to-open, tap-again-to-close. When [exclusive] is true (compact widths, where both
     * panels would overlap) opening one side closes the other.
     */
    fun toggleLeft(tab: LeftDockTab, exclusive: Boolean = false): ShellPanels {
        val next = if (left == tab) null else tab
        return copy(left = next, right = if (exclusive) null else right)
    }

    fun toggleRight(tab: RightDockTab, exclusive: Boolean = false): ShellPanels {
        val next = if (right == tab) null else tab
        return copy(right = next, left = if (exclusive) null else left)
    }

    fun toggleConsole(): ShellPanels = copy(consoleOpen = !consoleOpen)

    fun closeAll(): ShellPanels = copy(left = null, right = null, consoleOpen = false)

    /**
     * Panels come back to their platform defaults whenever the width class changes, because a
     * layout that was sensible on a phone (everything closed) is not what a tablet should open
     * with. Within one width class the user's choices are preserved.
     */
    fun adaptTo(layout: ShellLayout, from: LayoutBreakpoint): ShellPanels =
        if (layout.breakpoint == from) this else defaultPanels(layout)
}

/** The state a width class starts in. Docked sides open on their first tab; drawers stay shut. */
fun defaultPanels(layout: ShellLayout): ShellPanels = ShellPanels(
    left = if (layout.leftMode == PanelMode.Dock) LeftDockTab.Hierarchy else null,
    right = if (layout.rightMode == PanelMode.Dock) RightDockTab.Inspector else null,
    consoleOpen = layout.consoleOpenByDefault,
)
