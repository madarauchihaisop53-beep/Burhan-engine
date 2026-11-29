package com.burhan.engine.editor.shell

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Panel open/close semantics: tap to open, tap again to close, one drawer at a time. */
class ShellPanelsTest {

    private val compact = ShellLayout.forBreakpoint(LayoutBreakpoint.Compact)
    private val expanded = ShellLayout.forBreakpoint(LayoutBreakpoint.Expanded)

    @Test
    fun phonesStartWithEverythingClosed() {
        val panels = defaultPanels(compact)
        assertNull(panels.left)
        assertNull(panels.right)
        assertFalse(panels.consoleOpen)
        assertFalse(panels.anyOpen)
    }

    @Test
    fun tabletsStartWithDockedPanelsAndAnOpenConsole() {
        val panels = defaultPanels(expanded)
        assertEquals(LeftDockTab.Hierarchy, panels.left)
        assertEquals(RightDockTab.Inspector, panels.right)
        assertTrue(panels.consoleOpen)
    }

    @Test
    fun mediumOpensTheDockedSideOnly() {
        val panels = defaultPanels(ShellLayout.forBreakpoint(LayoutBreakpoint.Medium))
        assertEquals(LeftDockTab.Hierarchy, panels.left)
        assertNull(panels.right)
    }

    @Test
    fun tappingTheOpenTabClosesIt() {
        val opened = ShellPanels().toggleLeft(LeftDockTab.Hierarchy)
        assertEquals(LeftDockTab.Hierarchy, opened.left)
        assertNull(opened.toggleLeft(LeftDockTab.Hierarchy).left)
    }

    @Test
    fun tappingAnotherTabSwitchesWithoutClosing() {
        val panels = ShellPanels().toggleLeft(LeftDockTab.Hierarchy)
            .toggleLeft(LeftDockTab.Assets)
        assertEquals(LeftDockTab.Assets, panels.left)
        assertTrue(panels.isLeftOpen)
    }

    @Test
    fun exclusiveTogglingClosesTheOtherDrawer() {
        val panels = ShellPanels()
            .toggleRight(RightDockTab.Ai)
            .toggleLeft(LeftDockTab.Hierarchy, exclusive = true)
        assertEquals(LeftDockTab.Hierarchy, panels.left)
        assertNull(panels.right)
    }

    @Test
    fun nonExclusiveTogglingKeepsBothSidesOpen() {
        val panels = ShellPanels()
            .toggleRight(RightDockTab.Ai)
            .toggleLeft(LeftDockTab.Assets)
        assertEquals(LeftDockTab.Assets, panels.left)
        assertEquals(RightDockTab.Ai, panels.right)
    }

    @Test
    fun consoleTogglesIndependently() {
        val panels = ShellPanels().toggleConsole()
        assertTrue(panels.consoleOpen)
        assertTrue(panels.anyOpen)
        assertFalse(panels.toggleConsole().consoleOpen)
    }

    @Test
    fun closeAllReleasesEverything() {
        val panels = ShellPanels(LeftDockTab.Hierarchy, RightDockTab.Inspector, true).closeAll()
        assertNull(panels.left)
        assertNull(panels.right)
        assertFalse(panels.consoleOpen)
        assertFalse(panels.anyOpen)
    }

    @Test
    fun changingWidthClassRestoresTheNewLayoutsDefaults() {
        val phone = defaultPanels(compact)
        val adapted = phone.adaptTo(expanded, LayoutBreakpoint.Compact)
        assertEquals(LeftDockTab.Hierarchy, adapted.left)
        assertEquals(RightDockTab.Inspector, adapted.right)
        assertTrue(adapted.consoleOpen)
    }

    @Test
    fun stayingInTheSameWidthClassPreservesUserChoices() {
        val closed = ShellPanels().copy(consoleOpen = false)
        val adapted = closed.adaptTo(compact, LayoutBreakpoint.Compact)
        assertEquals(closed, adapted)
    }

    @Test
    fun tabletPortraitToLandscapeResetsToDefaults() {
        val portrait = defaultPanels(ShellLayout.forBreakpoint(LayoutBreakpoint.Medium))
        val landscape = ShellLayout.forBreakpoint(LayoutBreakpoint.Expanded)
        val adapted = portrait.adaptTo(landscape, LayoutBreakpoint.Medium)
        assertEquals(defaultPanels(landscape), adapted)
    }
}
