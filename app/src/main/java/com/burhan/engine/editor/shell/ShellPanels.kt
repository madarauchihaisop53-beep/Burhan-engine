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
 * Which panels are currently open.
 *
 * `left`/`right` are `null` when the side is closed, which is how a phone gets its viewport
 * back. [leftTab]/[rightTab] remember the last tab each side showed, so closing a panel never
 * forgets the user's selection — that memory is what lets a rotation re-open the panel the user
 * was working in rather than a default.
 */
data class ShellPanels(
    val left: LeftDockTab? = null,
    val right: RightDockTab? = null,
    val consoleOpen: Boolean = false,
    val leftTab: LeftDockTab = LeftDockTab.Hierarchy,
    val rightTab: RightDockTab = RightDockTab.Inspector,
) {
    val isLeftOpen: Boolean get() = left != null
    val isRightOpen: Boolean get() = right != null
    val anyOpen: Boolean get() = left != null || right != null || consoleOpen

    /** The tab the left side would show if it were opened now. */
    val leftSelection: LeftDockTab get() = left ?: leftTab

    /** The tab the right side would show if it were opened now. */
    val rightSelection: RightDockTab get() = right ?: rightTab

    /**
     * Tap-to-open, tap-again-to-close. When [exclusive] is true (compact widths, where two
     * drawers would overlap) opening one side closes the other.
     */
    fun toggleLeft(tab: LeftDockTab, exclusive: Boolean = false): ShellPanels {
        val next = if (left == tab) null else tab
        return copy(
            left = next,
            leftTab = tab,
            right = if (exclusive) null else right,
        )
    }

    fun toggleRight(tab: RightDockTab, exclusive: Boolean = false): ShellPanels {
        val next = if (right == tab) null else tab
        return copy(
            right = next,
            rightTab = tab,
            left = if (exclusive) null else left,
        )
    }

    fun toggleConsole(): ShellPanels = copy(consoleOpen = !consoleOpen)

    fun closeAll(): ShellPanels = copy(left = null, right = null, consoleOpen = false)

    /**
     * Re-presents the same panels after the width class changed — a rotation, a window resize,
     * or entering multi-window.
     *
     * The rules, in order:
     *  1. The selected tab on each side always survives.
     *  2. The console survives exactly as the user left it (open stays open, closed stays closed).
     *  3. A side that was open stays open; only its presentation changes (dock ↔ drawer).
     *  4. A side that was a *closed drawer* carries no intent — closed is a drawer's resting
     *     state — so when that side becomes docked it opens with its remembered tab. A tablet
     *     therefore never lands on a half-empty screen.
     *  5. Compact layouts show at most one drawer. If both sides would be open, the side that was
     *     docked wins, because a dock represents sustained use; the other side keeps its tab and
     *     is one tap away.
     *
     * Within one width class nothing changes: the user's choices are already final.
     */
    fun adaptTo(layout: ShellLayout, from: LayoutBreakpoint): ShellPanels {
        val previous = ShellLayout.forBreakpoint(from)
        if (layout.breakpoint == previous.breakpoint) return this

        val leftSelection = this.leftSelection
        val rightSelection = this.rightSelection

        var leftOpen = isLeftOpen ||
            (previous.leftMode == PanelMode.Drawer && layout.leftMode == PanelMode.Dock)
        var rightOpen = isRightOpen ||
            (previous.rightMode == PanelMode.Drawer && layout.rightMode == PanelMode.Dock)

        val bothDrawers = layout.leftMode == PanelMode.Drawer && layout.rightMode == PanelMode.Drawer
        if (bothDrawers && leftOpen && rightOpen) {
            when {
                previous.leftMode == PanelMode.Dock -> rightOpen = false
                previous.rightMode == PanelMode.Dock -> leftOpen = false
                else -> rightOpen = false
            }
        }

        return copy(
            left = if (leftOpen) leftSelection else null,
            right = if (rightOpen) rightSelection else null,
            consoleOpen = consoleOpen,
            leftTab = leftSelection,
            rightTab = rightSelection,
        )
    }
}

/** The state a width class starts in. Docked sides open on their first tab; drawers stay shut. */
fun defaultPanels(layout: ShellLayout): ShellPanels = ShellPanels(
    left = if (layout.leftMode == PanelMode.Dock) LeftDockTab.Hierarchy else null,
    right = if (layout.rightMode == PanelMode.Dock) RightDockTab.Inspector else null,
    consoleOpen = layout.consoleOpenByDefault,
    leftTab = LeftDockTab.Hierarchy,
    rightTab = RightDockTab.Inspector,
)
