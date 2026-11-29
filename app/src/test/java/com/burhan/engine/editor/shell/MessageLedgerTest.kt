package com.burhan.engine.editor.shell

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Notification de-duplication.
 *
 * The engine reports one failure per command that depended on it, so a single broken import can
 * produce five identical errors in a second. Each distinct message must still get through, and a
 * genuine retry that fails the same way must surface again once the window has passed.
 */
class MessageLedgerTest {

    @Test
    fun firstMessageIsAlwaysEmitted() {
        val ledger = MessageLedger()
        assertTrue(ledger.shouldEmit("saveScene: failed to write scene.json", 1_000))
    }

    @Test
    fun theSameMessageInsideTheWindowIsSuppressed() {
        val ledger = MessageLedger(windowMillis = 1_500)
        assertTrue(ledger.shouldEmit("no viewport", 1_000))
        assertFalse(ledger.shouldEmit("no viewport", 1_100))
        assertFalse(ledger.shouldEmit("no viewport", 2_400))
    }

    @Test
    fun theSameMessageAfterTheWindowIsEmittedAgain() {
        val ledger = MessageLedger(windowMillis = 1_500)
        assertTrue(ledger.shouldEmit("import failed", 1_000))
        assertTrue(ledger.shouldEmit("import failed", 2_600))
    }

    @Test
    fun differentMessagesDoNotSuppressEachOther() {
        val ledger = MessageLedger()
        assertTrue(ledger.shouldEmit("Scene saved", 1_000))
        assertTrue(ledger.shouldEmit("Imported 3 objects", 1_001))
        assertTrue(ledger.shouldEmit("setTransform: entity not found", 1_002))
    }

    @Test
    fun blankMessagesAreDropped() {
        val ledger = MessageLedger()
        assertFalse(ledger.shouldEmit("", 1_000))
    }

    @Test
    fun trackingIsBoundedSoALongSessionCannotGrowMemory() {
        val ledger = MessageLedger(windowMillis = 60_000, maxTracked = 2)
        assertTrue(ledger.shouldEmit("a", 1_000))
        assertTrue(ledger.shouldEmit("b", 1_001))
        assertTrue(ledger.shouldEmit("c", 1_002))
        // "a" was evicted by the size bound, so it is treated as new again.
        assertTrue(ledger.shouldEmit("a", 1_003))
    }

    @Test
    fun clearForgetsEverything() {
        val ledger = MessageLedger()
        assertTrue(ledger.shouldEmit("boom", 1_000))
        ledger.clear()
        assertTrue(ledger.shouldEmit("boom", 1_001))
    }
}
