package com.burhan.engine.editor.shell

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The shell's width rules, tested on the JVM.
 *
 * These are the rules that decide whether a phone gets its viewport back or loses it to two
 * fixed docks — the defect that made the editor unusable on a phone before Milestone 2.
 */
class LayoutBreakpointTest {

    @Test
    fun widthsBelowSixHundredAreCompact() {
        assertEquals(LayoutBreakpoint.Compact, Breakpoints.forWidth(320))
        assertEquals(LayoutBreakpoint.Compact, Breakpoints.forWidth(359))
        assertEquals(LayoutBreakpoint.Compact, Breakpoints.forWidth(411))
        assertEquals(LayoutBreakpoint.Compact, Breakpoints.forWidth(599))
    }

    @Test
    fun sixHundredUpToNineHundredIsMedium() {
        assertEquals(LayoutBreakpoint.Medium, Breakpoints.forWidth(600))
        assertEquals(LayoutBreakpoint.Medium, Breakpoints.forWidth(800))
        assertEquals(LayoutBreakpoint.Medium, Breakpoints.forWidth(899))
    }

    @Test
    fun nineHundredAndAboveIsExpanded() {
        assertEquals(LayoutBreakpoint.Expanded, Breakpoints.forWidth(900))
        assertEquals(LayoutBreakpoint.Expanded, Breakpoints.forWidth(1280))
        assertEquals(LayoutBreakpoint.Expanded, Breakpoints.forWidth(1600))
    }

    @Test
    fun aGalaxyA17InLandscapeIsNotCompact() {
        // 1080x2340 px at ~2.75 density: ~851 dp of width, well past the compact threshold.
        val layout = ShellLayout.forWidth(851)
        assertEquals(LayoutBreakpoint.Medium, layout.breakpoint)
        assertTrue(layout.leftMode == PanelMode.Dock)
        assertTrue(layout.rightMode == PanelMode.Drawer)
    }

    @Test
    fun compactUsesDrawersOnBothSides() {
        val layout = ShellLayout.forBreakpoint(LayoutBreakpoint.Compact)
        assertEquals(PanelMode.Drawer, layout.leftMode)
        assertEquals(PanelMode.Drawer, layout.rightMode)
        assertTrue(layout.usesAnyDrawer)
        assertFalse(layout.consoleOpenByDefault)
        assertEquals(2, layout.toolbarRows)
    }

    @Test
    fun mediumDocksTheLeftSideOnly() {
        val layout = ShellLayout.forBreakpoint(LayoutBreakpoint.Medium)
        assertEquals(PanelMode.Dock, layout.leftMode)
        assertEquals(PanelMode.Drawer, layout.rightMode)
        assertFalse(layout.usesLeftDrawer)
        assertTrue(layout.usesRightDrawer)
        assertEquals(2, layout.toolbarRows)
    }

    @Test
    fun expandedDocksBothSidesAndOpensTheConsole() {
        val layout = ShellLayout.forBreakpoint(LayoutBreakpoint.Expanded)
        assertEquals(PanelMode.Dock, layout.leftMode)
        assertEquals(PanelMode.Dock, layout.rightMode)
        assertFalse(layout.usesAnyDrawer)
        assertTrue(layout.consoleOpenByDefault)
        assertEquals(1, layout.toolbarRows)
    }

    @Test
    fun expandedKeepsTheOriginalDockWidths() {
        val layout = ShellLayout.forBreakpoint(LayoutBreakpoint.Expanded)
        assertEquals(212, layout.leftDockWidthDp)
        assertEquals(286, layout.rightDockWidthDp)
    }

    @Test
    fun dockWidthsAreAlwaysPositiveAndSmallerThanACompactScreen() {
        LayoutBreakpoint.entries.forEach { breakpoint ->
            val layout = ShellLayout.forBreakpoint(breakpoint)
            assertTrue(layout.leftDockWidthDp > 0)
            assertTrue(layout.rightDockWidthDp > 0)
            // Even the widest dock must leave room for a viewport on a 600 dp screen.
            assertTrue(layout.leftDockWidthDp + layout.rightDockWidthDp < Breakpoints.COMPACT_MAX_DP)
        }
    }

    @Test
    fun forWidthIsForBreakpointOfTheSameWidth() {
        listOf(360, 851, 1280).forEach { width ->
            assertEquals(
                ShellLayout.forBreakpoint(Breakpoints.forWidth(width)),
                ShellLayout.forWidth(width)
            )
        }
    }
}
