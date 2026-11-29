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
 * Which panels are open and which tab each side is on.
 *
 * Selection and visibility are separate fields on purpose: the tab a side is showing survives
 * its panel being closed, so a rotation or a re-open always returns the user to what they were
 * working in instead of a default. Keeping them separate also makes an inconsistent state
 * (a closed panel remembering a different tab than it shows) unrepresentable.
 */
data class ShellPanels(
    val leftTab: LeftDockTab = LeftDockTab.Hierarchy,
    val rightTab: RightDockTab = RightDockTab.Inspector,
    val leftOpen: Boolean = false,
    val rightOpen: Boolean = false,
    val consoleOpen: Boolean = false,
) {
    /** The left tab when that side is visible, otherwise null. */
    val left: LeftDockTab? get() = if (leftOpen) leftTab else null

    /** The right tab when that side is visible, otherwise null. */
    val right: RightDockTab? get() = if (rightOpen) rightTab else null

    val isLeftOpen: Boolean get() = leftOpen
    val isRightOpen: Boolean get() = rightOpen
    val anyOpen: Boolean get() = leftOpen || rightOpen || consoleOpen

    /** The tab the left side shows, or will show when opened again. */
    val leftSelection: LeftDockTab get() = leftTab

    /** The tab the right side shows, or will show when opened again. */
    val rightSelection: RightDockTab get() = rightTab

    /**
     * Tap-to-open, tap-again-to-close on the same tab. When [exclusive] is true (compact widths,
     * where two drawers would overlap) opening one side closes the other.
     */
    fun toggleLeft(tab: LeftDockTab, exclusive: Boolean = false): ShellPanels {
        val closing = leftOpen && leftTab == tab
        return copy(
            leftTab = tab,
            leftOpen = !closing,
            rightOpen = if (exclusive) false else rightOpen,
        )
    }

    fun toggleRight(tab: RightDockTab, exclusive: Boolean = false): ShellPanels {
        val closing = rightOpen && rightTab == tab
        return copy(
            rightTab = tab,
            rightOpen = !closing,
            leftOpen = if (exclusive) false else leftOpen,
        )
    }

    fun toggleConsole(): ShellPanels = copy(consoleOpen = !consoleOpen)

    fun closeLeft(): ShellPanels = copy(leftOpen = false)

    fun closeRight(): ShellPanels = copy(rightOpen = false)

    fun closeAll(): ShellPanels = copy(leftOpen = false, rightOpen = false, consoleOpen = false)

    /**
     * Re-presents the same panels after the width class changed — a rotation, a window resize, or
     * entering multi-window.
     *
     * The rules, in order:
     *  1. The selected tab on each side always survives.
     *  2. The console survives exactly as the user left it (open stays open, closed stays closed).
     *  3. A side that was open stays open; only its presentation changes (dock ↔ drawer).
     *  4. A side that was a *closed drawer* carries no intent — closed is a drawer's resting
     *     state — so when that side becomes docked it opens. A tablet therefore never lands on a
     *     half-empty screen.
     *  5. Compact layouts show at most one drawer. If both sides would be open, the side that was
     *     docked wins, because a dock represents sustained use; the other keeps its tab and is one
     *     tap away.
     *
     * Within one width class nothing changes: the user's choices are already final.
     */
    fun adaptTo(layout: ShellLayout, from: LayoutBreakpoint): ShellPanels {
        val previous = ShellLayout.forBreakpoint(from)
        if (layout.breakpoint == previous.breakpoint) return this

        var leftVisible = leftOpen ||
            (previous.leftMode == PanelMode.Drawer && layout.leftMode == PanelMode.Dock)
        var rightVisible = rightOpen ||
            (previous.rightMode == PanelMode.Drawer && layout.rightMode == PanelMode.Dock)

        val bothDrawers = layout.leftMode == PanelMode.Drawer &&
            layout.rightMode == PanelMode.Drawer
        if (bothDrawers && leftVisible && rightVisible) {
            when {
                previous.leftMode == PanelMode.Dock -> rightVisible = false
                previous.rightMode == PanelMode.Dock -> leftVisible = false
                else -> rightVisible = false
            }
        }

        return copy(leftOpen = leftVisible, rightOpen = rightVisible)
    }
}

/** The state a width class starts in. Docked sides open on their first tab; drawers stay shut. */
fun defaultPanels(layout: ShellLayout): ShellPanels = ShellPanels(
    leftTab = LeftDockTab.Hierarchy,
    rightTab = RightDockTab.Inspector,
    leftOpen = layout.leftMode == PanelMode.Dock,
    rightOpen = layout.rightMode == PanelMode.Dock,
    consoleOpen = layout.consoleOpenByDefault,
)
