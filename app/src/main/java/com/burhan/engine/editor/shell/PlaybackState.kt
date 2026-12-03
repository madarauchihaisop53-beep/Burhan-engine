package com.burhan.engine.editor.shell

/**
 * Play mode as the toolbar sees it.
 *
 * The engine owns the truth (`playing` / `paused` in the status document); this file only
 * maps that pair to a mode, the transport actions the bar may offer, and whether editing is
 * allowed. Keeping it here means the rules can be unit-tested without a Compose tree.
 */
enum class PlaybackMode { Edit, Playing, Paused }

/** Transport controls the bar can show, in bar order. */
enum class TransportAction(val label: String) {
    Play("Play"),
    Pause("Pause"),
    Resume("Resume"),
    Stop("Stop")
}

/**
 * @property mode current play state
 * @property actions transport chips to show, left to right
 * @property canEdit whether scene-editing controls (save, undo/redo, gizmos) are usable
 * @property badge short state label shown beside the transport, or null in edit mode
 */
data class PlaybackUi(
    val mode: PlaybackMode,
    val actions: List<TransportAction>,
    val canEdit: Boolean,
    val badge: String?
)

/**
 * Maps the engine status flags to the toolbar state.
 *
 * `paused` is only meaningful while `playing`; a stale `paused = true` with `playing = false`
 * must not leave the bar showing a Paused badge over an editable scene, so edit mode wins.
 */
fun playbackUi(playing: Boolean, paused: Boolean): PlaybackUi = when {
    !playing -> PlaybackUi(
        mode = PlaybackMode.Edit,
        actions = listOf(TransportAction.Play),
        canEdit = true,
        badge = null
    )
    paused -> PlaybackUi(
        mode = PlaybackMode.Paused,
        actions = listOf(TransportAction.Resume, TransportAction.Stop),
        canEdit = false,
        badge = "Paused"
    )
    else -> PlaybackUi(
        mode = PlaybackMode.Playing,
        actions = listOf(TransportAction.Pause, TransportAction.Stop),
        canEdit = false,
        badge = "Playing"
    )
}

/**
 * Whether leaving the foreground should pause the game.
 *
 * A paused game stays paused (no redundant command), and an editable scene is never touched.
 */
fun shouldAutoPauseOnBackground(playing: Boolean, paused: Boolean): Boolean = playing && !paused
