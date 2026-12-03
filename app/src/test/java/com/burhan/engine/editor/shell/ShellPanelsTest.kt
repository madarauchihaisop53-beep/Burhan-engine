package com.burhan.engine.editor.shell

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Panel open/close semantics and rotation behaviour.
 *
 * Panels are not reset when the width class changes: the selected tab survives, the console
 * keeps the state the user gave it, and only the presentation is adapted to the new layout.
 */
class ShellPanelsTest {

    private val compact = ShellLayout.forBreakpoint(LayoutBreakpoint.Compact)
    private val medium = ShellLayout.forBreakpoint(LayoutBreakpoint.Medium)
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
        val panels = defaultPanels(medium)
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
        val panels = ShellPanels()
            .toggleLeft(LeftDockTab.Hierarchy)
            .toggleLeft(LeftDockTab.Assets)
        assertEquals(LeftDockTab.Assets, panels.left)
        assertTrue(panels.isLeftOpen)
    }

    @Test
    fun closingAPanelKeepsTheTabItWasShowing() {
        val panels = ShellPanels().toggleLeft(LeftDockTab.Assets)
        val closed = panels.closeLeft()
        assertNull(closed.left)
        assertEquals(LeftDockTab.Assets, closed.leftSelection)
    }

    @Test
    fun exclusiveTogglingClosesTheOtherDrawer() {
        val panels = ShellPanels()
            .toggleRight(RightDockTab.Ai)
            .toggleLeft(LeftDockTab.Hierarchy, exclusive = true)
        assertEquals(LeftDockTab.Hierarchy, panels.left)
        assertNull(panels.right)
        assertEquals(RightDockTab.Ai, panels.rightSelection)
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
    fun closeAllReleasesEverythingButRemembersSelections() {
        val panels = ShellPanels(
            leftTab = LeftDockTab.Assets,
            rightTab = RightDockTab.Ai,
            leftOpen = true,
            rightOpen = true,
            consoleOpen = true
        ).closeAll()
        assertNull(panels.left)
        assertNull(panels.right)
        assertFalse(panels.consoleOpen)
        assertEquals(LeftDockTab.Assets, panels.leftSelection)
        assertEquals(RightDockTab.Ai, panels.rightSelection)
    }

    @Test
    fun stayingInTheSameWidthClassChangesNothing() {
        val panels = ShellPanels(leftTab = LeftDockTab.Assets, leftOpen = true, consoleOpen = true)
        assertSame(panels, panels.adaptTo(compact, LayoutBreakpoint.Compact))
    }

    @Test
    fun rotatingFromADockedLayoutKeepsThePanelOpenAsADrawer() {
        // Phone landscape (medium): the hierarchy is docked. Rotate to portrait (compact).
        val landscape = defaultPanels(medium)
        val portrait = landscape.adaptTo(compact, LayoutBreakpoint.Medium)
        assertEquals(LeftDockTab.Hierarchy, portrait.left)
        assertEquals(LeftDockTab.Hierarchy, portrait.leftSelection)
        assertNull(portrait.right)
    }

    @Test
    fun rotatingIntoADockedLayoutOpensTheDefaultSideWithItsRememberedTab() {
        // Compact starts closed; a dock opening on a closed drawer is not a reset, it is the
        // new layout's resting state, and it shows the tab the user had selected.
        val portrait = ShellPanels(leftTab = LeftDockTab.Assets)
        val landscape = portrait.adaptTo(medium, LayoutBreakpoint.Compact)
        assertEquals(LeftDockTab.Assets, landscape.left)
    }

    @Test
    fun rotatingToCompactKeepsOnlyOneDrawer() {
        // Tablet: both docks open. Compact cannot show two overlays.
        val tablet = ShellPanels(leftOpen = true, rightOpen = true)
        val phone = tablet.adaptTo(compact, LayoutBreakpoint.Expanded)
        assertEquals(LeftDockTab.Hierarchy, phone.left)
        assertNull(phone.right)
        assertEquals(RightDockTab.Inspector, phone.rightSelection)
    }

    @Test
    fun theDrawerThatSurvivesIsTheOneThatWasDocked() {
        // Medium has the left side docked; the open right drawer is the transient one.
        val panels = ShellPanels(
            leftTab = LeftDockTab.Assets,
            rightTab = RightDockTab.Ai,
            leftOpen = true,
            rightOpen = true
        )
        val phone = panels.adaptTo(compact, LayoutBreakpoint.Medium)
        assertEquals(LeftDockTab.Assets, phone.left)
        assertNull(phone.right)
        assertEquals(RightDockTab.Ai, phone.rightSelection)
    }

    @Test
    fun aRememberedTabIsWhatReopensAndWhatAClosedDrawerRestores() {
        val tablet = ShellPanels(rightTab = RightDockTab.Ai, leftOpen = true, rightOpen = true)
        val phone = tablet.adaptTo(compact, LayoutBreakpoint.Expanded)
        assertEquals(RightDockTab.Ai, phone.rightSelection)

        // One tap re-opens the AI drawer on the tab the user had, not the inspector default.
        assertEquals(RightDockTab.Ai, phone.toggleRight(RightDockTab.Ai, exclusive = true).right)

        // Rotating back restores both docks with the same selections.
        val back = phone.adaptTo(expanded, LayoutBreakpoint.Compact)
        assertEquals(LeftDockTab.Hierarchy, back.left)
        assertEquals(RightDockTab.Ai, back.right)
    }

    @Test
    fun anExplicitlyClosedConsoleStaysClosedAcrossRotation() {
        val closed = ShellPanels()
        val tablet = closed.adaptTo(expanded, LayoutBreakpoint.Compact)
        assertFalse(tablet.consoleOpen)
    }

    @Test
    fun anOpenConsoleStaysOpenAcrossRotation() {
        val open = ShellPanels(consoleOpen = true)
        val phone = open.adaptTo(compact, LayoutBreakpoint.Expanded)
        assertTrue(phone.consoleOpen)
    }

    @Test
    fun rotatingFromAClosedPhoneIntoTABLETOpensBothDocks() {
        val phone = defaultPanels(compact)
        val tablet = phone.adaptTo(expanded, LayoutBreakpoint.Compact)
        assertEquals(LeftDockTab.Hierarchy, tablet.left)
        assertEquals(RightDockTab.Inspector, tablet.right)
    }

    @Test
    fun rotatingBackAndForthKeepsTheUsersTabs() {
        var panels = ShellPanels()
            .toggleLeft(LeftDockTab.Assets)
            .toggleRight(RightDockTab.Ai)
        panels = panels.adaptTo(expanded, LayoutBreakpoint.Compact)
        assertEquals(LeftDockTab.Assets, panels.leftSelection)
        assertEquals(RightDockTab.Ai, panels.rightSelection)
        panels = panels.adaptTo(compact, LayoutBreakpoint.Expanded)
        assertEquals(LeftDockTab.Assets, panels.leftSelection)
        assertEquals(RightDockTab.Ai, panels.rightSelection)
        panels = panels.adaptTo(medium, LayoutBreakpoint.Compact)
        assertEquals(LeftDockTab.Assets, panels.leftSelection)
        assertEquals(RightDockTab.Ai, panels.rightSelection)
    }
}
