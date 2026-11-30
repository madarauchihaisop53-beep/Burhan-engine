package com.burhan.engine.editor.shell

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Regression cover for the "tap does nothing" defect: a command that cannot be sent must be
 * classifiable, and user-initiated commands must be recognisable so the editor can report the
 * drop instead of swallowing it.
 */
class CommandGateTest {

    @Test
    fun readyOnlyWhenViewportAndEngineExist() {
        assertTrue(commandReadiness(hasSurface = true, handle = 42L) is CommandReadiness.Ready)
    }

    @Test
    fun aMissingViewportIsNotReady() {
        val readiness = commandReadiness(hasSurface = false, handle = 42L)
        assertTrue(readiness is CommandReadiness.NotReady)
        assertTrue((readiness as CommandReadiness.NotReady).reason.contains("viewport"))
    }

    @Test
    fun aMissingEngineIsNotReady() {
        val readiness = commandReadiness(hasSurface = true, handle = 0L)
        assertTrue(readiness is CommandReadiness.NotReady)
        assertTrue((readiness as CommandReadiness.NotReady).reason.contains("engine"))
    }

    @Test
    fun nothingIsReadyBeforeBothExist() {
        val readiness = commandReadiness(hasSurface = false, handle = 0L)
        assertTrue(readiness is CommandReadiness.NotReady)
    }

    @Test
    fun theTwoReasonsAreDistinct() {
        val noSurface = commandReadiness(hasSurface = false, handle = 0L) as CommandReadiness.NotReady
        val noEngine = commandReadiness(hasSurface = true, handle = 0L) as CommandReadiness.NotReady
        assertFalse(noSurface.reason == noEngine.reason)
        assertTrue(noSurface.reason.isNotBlank())
        assertTrue(noEngine.reason.isNotBlank())
    }

    @Test
    fun everyTransportAndHistoryCommandIsUserInitiated() {
        listOf("play", "pause", "resume", "stop", "saveScene", "undo", "redo").forEach { command ->
            assertTrue("$command must report a drop", isUserInitiatedCommand(command))
        }
    }

    @Test
    fun sceneEditingCommandsAreUserInitiated() {
        listOf("createObject", "deleteObject", "duplicateObject", "renameObject", "importAsset")
            .forEach { command ->
                assertTrue("$command must report a drop", isUserInitiatedCommand(command))
            }
    }

    @Test
    fun refreshCommandsStayQuiet() {
        // The 1 Hz loop and the panel refreshes run before the surface exists; they must not
        // spray errors at the user.
        listOf("status", "hierarchy", "assets", "console", "inspector", "tools")
            .forEach { command ->
                assertFalse("$command must stay silent", isUserInitiatedCommand(command))
            }
    }

    @Test
    fun unknownCommandsAreTreatedAsBackground() {
        assertFalse(isUserInitiatedCommand(""))
        assertFalse(isUserInitiatedCommand("somethingNew"))
    }

    @Test
    fun theGateIsPureAndRepeatable() {
        val first = commandReadiness(hasSurface = true, handle = 7L)
        val second = commandReadiness(hasSurface = true, handle = 7L)
        assertEquals(first, second)
        assertEquals(CommandReadiness.Ready, first)
    }
}
