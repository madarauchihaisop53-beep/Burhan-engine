package com.burhan.engine.editor.shell

/**
 * Whether the native command channel can accept work right now.
 *
 * Extracted from [com.burhan.engine.editor.EditorViewModel] so the "can this command be sent at
 * all" decision is a pure function that unit tests can pin down. A command that cannot be sent
 * must never disappear silently: the caller gets a reason and turns it into an error.
 */
sealed interface CommandReadiness {
    data object Ready : CommandReadiness
    data class NotReady(val reason: String) : CommandReadiness
}

fun commandReadiness(hasSurface: Boolean, handle: Long): CommandReadiness = when {
    !hasSurface -> CommandReadiness.NotReady("viewport is not attached yet")
    handle == 0L -> CommandReadiness.NotReady("engine is not ready yet")
    else -> CommandReadiness.Ready
}

/**
 * Commands the user asked for by tapping. If one cannot be sent, the editor must say so; the
 * silent-drop path is what made the input defect look like a dead button.
 */
val UserInitiatedCommands: Set<String> = setOf(
    "play",
    "pause",
    "resume",
    "stop",
    "saveScene",
    "undo",
    "redo",
    "importAsset",
    "createObject",
    "deleteObject",
    "duplicateObject",
    "renameObject"
)

fun isUserInitiatedCommand(command: String): Boolean = command in UserInitiatedCommands
