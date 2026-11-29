package com.burhan.engine.editor.shell

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Space allocation at real phone and tablet sizes, in both orientations.
 *
 * This is the arithmetic the Compose layout actually performs — [EditorShell] calls
 * [shellMetrics] with its own constraints — so these assertions describe the shipped layout, not
 * a parallel model. What it cannot prove is pixels on a screen: rendered-layout coverage needs an
 * emulator or a device, and this project runs neither in CI. The manual checklist that covers
 * that gap lives in `docs/M2_PROGRESS.md`.
 */
class ShellMetricsTest {

    private fun metrics(
        widthDp: Int,
        heightDp: Int,
        panels: ShellPanels = defaultPanels(ShellLayout.forWidth(widthDp)),
    ): ShellMetrics = shellMetrics(
        widthDp = widthDp,
        heightDp = heightDp,
        layout = ShellLayout.forWidth(widthDp),
        panels = panels
    )

    // ---------------------------------------------------------------- phone portrait

    @Test
    fun compactPortrait360ShowsTheViewportAtFullWidth() {
        val m = metrics(360, 800, ShellPanels().closeAll())
        assertEquals(LayoutBreakpoint.Compact, ShellLayout.forWidth(360).breakpoint)
        assertEquals(360, m.viewportWidthDp)
        assertEquals(1.0f, m.viewportWidthFraction, 0.0001f)
        assertTrue("viewport keeps most of the height", m.viewportHeightFraction >= 0.8f)
        assertEquals(2 * ShellDimens.TOOLBAR_ROW_DP + ShellDimens.DIVIDER_DP, m.toolbarHeightDp)
    }

    @Test
    fun compactPortrait411ShowsTheViewportAtFullWidth() {
        val m = metrics(411, 891, ShellPanels().closeAll())
        assertEquals(411, m.viewportWidthDp)
        assertEquals(1.0f, m.viewportWidthFraction, 0.0001f)
        assertTrue(m.viewportHeightFraction >= 0.8f)
    }

    @Test
    fun compactDrawersTakeNoSpaceFromTheViewport() {
        val open = ShellPanels().toggleLeft(LeftDockTab.Hierarchy)
        val closed = ShellPanels().closeAll()
        val m = metrics(360, 800, open)
        assertEquals(metrics(360, 800, closed).viewportWidthDp, m.viewportWidthDp)
        // 360 * 0.88 = 316.8 -> 317 dp drawer, capped at 340 on wider screens.
        assertEquals(317, m.drawerWidthDp)
    }

    // ---------------------------------------------------------------- phone landscape

    @Test
    fun phoneLandscape800IsMediumAndKeepsTheViewportUsable() {
        val layout = ShellLayout.forWidth(800)
        assertEquals(LayoutBreakpoint.Medium, layout.breakpoint)
        val m = shellMetrics(800, 360, layout, ShellPanels().closeAll())
        assertEquals(800, m.viewportWidthDp)
        assertTrue(m.viewportWidthFraction >= 0.7f)
        assertTrue(m.viewportHeightFraction >= 0.7f)
    }

    @Test
    fun phoneLandscapeWithTheDockedPanelStillLeavesMostOfTheWidth() {
        val layout = ShellLayout.forWidth(800)
        val m = shellMetrics(800, 360, layout, defaultPanels(layout))
        // A 232 dp dock column with its divider inside that width.
        assertEquals(232, m.leftDockWidthDp)
        assertEquals(568, m.viewportWidthDp)
        assertTrue(m.viewportWidthFraction >= 0.7f)
    }

    @Test
    fun phoneLandscape891KeepsTheViewportAboveSeventyPercent() {
        val layout = ShellLayout.forWidth(891)
        val m = shellMetrics(891, 411, layout, defaultPanels(layout))
        assertEquals(659, m.viewportWidthDp)
        assertTrue(m.viewportWidthFraction >= 0.7f)
    }

    // ---------------------------------------------------------------- tablet

    @Test
    fun tabletPortrait800By1280KeepsTheViewportAboveSeventyPercent() {
        val layout = ShellLayout.forWidth(800)
        val m = shellMetrics(800, 1280, layout, defaultPanels(layout))
        assertEquals(568, m.viewportWidthDp)
        assertTrue(m.viewportWidthFraction >= 0.7f)
        assertTrue(m.viewportHeightFraction >= 0.8f)
    }

    @Test
    fun tabletLandscape1280IsExpandedAndDocksBothSides() {
        val layout = ShellLayout.forWidth(1280)
        assertEquals(LayoutBreakpoint.Expanded, layout.breakpoint)
        val m = shellMetrics(1280, 800, layout, defaultPanels(layout))
        assertEquals(212, m.leftDockWidthDp)
        assertEquals(286, m.rightDockWidthDp)
        assertEquals(782, m.viewportWidthDp)

        val closed = shellMetrics(1280, 800, layout, ShellPanels().closeAll())
        assertEquals(1280, closed.viewportWidthDp)
        assertTrue(closed.viewportWidthFraction >= 0.7f)
        assertTrue(closed.viewportHeightFraction >= 0.8f)
    }

    @Test
    fun anExpandedConsoleOverlayIsClampedAndStillLeavesAViewport() {
        val layout = ShellLayout.forWidth(1280)
        val m = shellMetrics(1280, 800, layout, defaultPanels(layout))
        // 42 percent of the 761 dp body is ~320 dp, clamped to 260 for the list itself.
        assertEquals(260, m.consoleSheetHeightDp)
        assertTrue(m.viewportHeightDp > 0)
        assertEquals(800 - 39 - 294, m.viewportHeightDp)
    }

    @Test
    fun openDockWidthsEqualTheColumnsSideColumnIsLaidOutWith() {
        // SideColumn is given layout.leftDockWidthDp and keeps its divider inside that width,
        // so the metric must not add anything on top of it.
        val layout = ShellLayout.forWidth(1280)
        val m = shellMetrics(1280, 800, layout, defaultPanels(layout))
        assertEquals(layout.leftDockWidthDp, m.leftDockWidthDp)
        assertEquals(layout.rightDockWidthDp, m.rightDockWidthDp)
        assertEquals(1280 - layout.leftDockWidthDp - layout.rightDockWidthDp, m.viewportWidthDp)
    }

    @Test
    fun openConsoleOverlayEqualsItsParts() {
        // divider + header + divider + list, and the list height is the clamped value itself.
        val layout = ShellLayout.forWidth(1280)
        val m = shellMetrics(1280, 800, layout, defaultPanels(layout))
        assertTrue(m.consoleSheetHeightDp <= ShellDimens.CONSOLE_MAX_HEIGHT_DP)
        assertTrue(m.consoleSheetHeightDp >= ShellDimens.CONSOLE_MIN_HEIGHT_DP)
        val body = m.heightDp - m.toolbarHeightDp
        val overlay = 2 * ShellDimens.DIVIDER_DP + ShellDimens.CONSOLE_HANDLE_DP + m.consoleSheetHeightDp
        assertEquals(body - overlay, m.viewportHeightDp)
    }

    @Test
    fun drawerWidthIsCappedOnWideScreens() {
        assertEquals(340, metrics(1280, 800).drawerWidthDp)
        assertEquals(340, metrics(891, 411).drawerWidthDp)
    }

    @Test
    fun docksTakeSpaceOnlyWhenOpen() {
        val layout = ShellLayout.forWidth(800)
        val open = shellMetrics(800, 360, layout, ShellPanels(leftTab = LeftDockTab.Assets, leftOpen = true))
        val closed = shellMetrics(800, 360, layout, ShellPanels())
        assertEquals(232, open.leftDockWidthDp)
        assertEquals(0, closed.leftDockWidthDp)
        assertEquals(0, open.rightDockWidthDp)
    }

    @Test
    fun aTinyWindowNeverProducesNegativeSpace() {
        val m = metrics(200, 120, ShellPanels(consoleOpen = true))
        assertTrue(m.viewportWidthDp >= 0)
        assertTrue(m.viewportHeightDp >= 0)
        assertTrue(m.drawerWidthDp >= 0)
        assertTrue(m.consoleSheetHeightDp >= 0)
    }

    @Test
    fun everyOrientationOfEveryReferenceWidthKeepsAPositiveViewport() {
        val sizes = listOf(360 to 800, 800 to 360, 411 to 891, 891 to 411, 800 to 1280, 1280 to 800)
        sizes.forEach { (width, height) ->
            val layout = ShellLayout.forWidth(width)
            listOf(ShellPanels().closeAll(), defaultPanels(layout)).forEach { panels ->
                val m = shellMetrics(width, height, layout, panels)
                assertTrue("viewport width at ${width}x$height", m.viewportWidthDp > 0)
                assertTrue("viewport height at ${width}x$height", m.viewportHeightDp > 0)
            }
        }
    }
}
