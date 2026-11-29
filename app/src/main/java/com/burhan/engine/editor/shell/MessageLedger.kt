package com.burhan.engine.editor.shell

/** Severity of an editor notification. Errors are shown longer and also logged to the console. */
enum class EventLevel {
    Info,
    Warning,
    Error,
}

/** One user-visible notification: a command failure, a save confirmation, an import result. */
data class EditorEvent(
    val message: String,
    val level: EventLevel = EventLevel.Info,
    /** Timestamp in milliseconds, used for de-duplication and diagnostics. */
    val atMillis: Long = 0L,
)

/**
 * Suppresses the same notification arriving twice in a row.
 *
 * The engine reports a failure for every command that depends on the failed one, and the 1 Hz
 * refresh loop re-queries state, so without this the user sees "no viewport" five times in a
 * second. A message that is still relevant after [windowMillis] is allowed through again, which
 * keeps genuine repeats (an import retried and failing again) visible.
 */
class MessageLedger(
    private val windowMillis: Long = 1500L,
    private val maxTracked: Int = 16,
) {
    private data class Entry(val message: String, val atMillis: Long)

    private val recent = ArrayDeque<Entry>()

    fun shouldEmit(message: String, nowMillis: Long): Boolean {
        if (message.isEmpty()) return false
        prune(nowMillis)
        if (recent.any { it.message == message }) return false
        recent.addLast(Entry(message, nowMillis))
        while (recent.size > maxTracked) recent.removeFirst()
        return true
    }

    fun clear() {
        recent.clear()
    }

    private fun prune(nowMillis: Long) {
        while (recent.isNotEmpty() && nowMillis - recent.first().atMillis > windowMillis) {
            recent.removeFirst()
        }
    }
}
