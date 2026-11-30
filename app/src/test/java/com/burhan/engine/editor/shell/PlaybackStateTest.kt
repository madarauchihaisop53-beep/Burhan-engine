package com.burhan.engine.editor.shell

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Stage 2 — play/pause/resume rules the toolbar renders, tested without Compose. */
class PlaybackStateTest {

    @Test
    fun editModeOffersPlayAndAllowsEditing() {
        val ui = playbackUi(playing = false, paused = false)
        assertEquals(PlaybackMode.Edit, ui.mode)
        assertEquals(listOf(TransportAction.Play), ui.actions)
        assertTrue(ui.canEdit)
        assertNull(ui.badge)
    }

    @Test
    fun playingModeOffersPauseAndStopAndBlocksEditing() {
        val ui = playbackUi(playing = true, paused = false)
        assertEquals(PlaybackMode.Playing, ui.mode)
        assertEquals(listOf(TransportAction.Pause, TransportAction.Stop), ui.actions)
        assertFalse(ui.canEdit)
        assertEquals("Playing", ui.badge)
    }

    @Test
    fun pausedModeOffersResumeAndStop() {
        val ui = playbackUi(playing = true, paused = true)
        assertEquals(PlaybackMode.Paused, ui.mode)
        assertEquals(listOf(TransportAction.Resume, TransportAction.Stop), ui.actions)
        assertFalse(ui.canEdit)
        assertEquals("Paused", ui.badge)
    }

    @Test
    fun stalePausedFlagWithoutPlayingFallsBackToEdit() {
        // A status document from before a stop may still carry paused = true.
        val ui = playbackUi(playing = false, paused = true)
        assertEquals(PlaybackMode.Edit, ui.mode)
        assertTrue(ui.canEdit)
        assertNull(ui.badge)
        assertEquals(listOf(TransportAction.Play), ui.actions)
    }

    @Test
    fun stopIsAlwaysReachableWhileTheGameRuns() {
        for (paused in listOf(false, true)) {
            val ui = playbackUi(playing = true, paused = paused)
            assertEquals(TransportAction.Stop, ui.actions.last())
            assertEquals(1, ui.actions.count { it == TransportAction.Stop })
        }
    }

    @Test
    fun everyModeOffersDistinctActions() {
        for (playing in listOf(false, true)) {
            for (paused in listOf(false, true)) {
                val actions = playbackUi(playing, paused).actions
                assertEquals(actions.size, actions.distinct().size)
                assertTrue(actions.isNotEmpty())
            }
        }
    }

    @Test
    fun playIsNeverOfferedWhilePlaying() {
        for (paused in listOf(false, true)) {
            assertFalse(TransportAction.Play in playbackUi(true, paused).actions)
        }
    }

    @Test
    fun resumeIsNeverOfferedUnpausedAndPauseIsNeverOfferedPaused() {
        assertFalse(TransportAction.Resume in playbackUi(true, paused = false).actions)
        assertFalse(TransportAction.Pause in playbackUi(true, paused = true).actions)
        assertFalse(TransportAction.Resume in playbackUi(false, paused = false).actions)
    }

    @Test
    fun onlyEditModeAllowsSceneEditing() {
        assertTrue(playbackUi(false, false).canEdit)
        assertFalse(playbackUi(true, false).canEdit)
        assertFalse(playbackUi(true, true).canEdit)
    }

    @Test
    fun backgroundPausesARunningGameOnly() {
        assertTrue(shouldAutoPauseOnBackground(playing = true, paused = false))
        assertFalse(shouldAutoPauseOnBackground(playing = true, paused = true))
        assertFalse(shouldAutoPauseOnBackground(playing = false, paused = false))
        assertFalse(shouldAutoPauseOnBackground(playing = false, paused = true))
    }

    @Test
    fun transportLabelsAreStableForUiTests() {
        assertEquals(
            listOf("Play", "Pause", "Resume", "Stop"),
            TransportAction.entries.map { it.label }
        )
    }
}
