package com.burhan.engine.project

import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.io.File

/**
 * JVM tests for project management (run with `./gradlew testDebugUnitTest`).
 *
 * These cover the parts of the Kotlin layer that do not need an Android framework, so they run
 * on a developer machine and in CI without an emulator.
 */
class ProjectStoreTest {

    private lateinit var root: File

    @Before
    fun setUp() {
        root = File.createTempFile("burhan-projectstore", "").let { file ->
            file.delete()
            File(file, "root").apply { mkdirs() }
        }
    }

    @After
    fun tearDown() {
        root.deleteRecursively()
    }

    @Test
    fun sanitizeStripsUnsafeCharacters() {
        // Unsafe characters are removed rather than replaced, so the name stays a valid
        // directory name on every filesystem the app can write to.
        assertEquals("My Game", ProjectStore.sanitize("  My Game  "))
        assertEquals("Level1-b", ProjectStore.sanitize("Level/1-b"))
        assertEquals("", ProjectStore.sanitize("///"))
    }

    @Test
    fun sanitizeBoundsLength() {
        val long = ProjectStore.sanitize("A".repeat(200))
        assertEquals(48, long.length)
    }

    @Test
    fun createMakesSceneAndScriptDirectories() {
        val store = ProjectStore(root)
        val result = store.create("Demo")
        assertTrue(result.isSuccess)
        val project = result.getOrThrow()
        assertTrue(File(project.directory, "scene").isDirectory)
        assertTrue(File(project.directory, "scripts").isDirectory)
        assertFalse(project.hasScene)
    }

    @Test
    fun createRejectsDuplicates() {
        val store = ProjectStore(root)
        assertTrue(store.create("Demo").isSuccess)
        val second = store.create("Demo")
        assertTrue(second.isFailure)
        assertNotNull(second.exceptionOrNull())
    }

    @Test
    fun listAndDeleteRoundTrip() {
        val store = ProjectStore(root)
        store.create("Alpha")
        store.create("Beta")
        assertEquals(2, store.list().size)
        assertTrue(store.delete("Alpha"))
        assertEquals(1, store.list().size)
        assertEquals("Beta", store.list().first().name)
    }

    @Test
    fun openReturnsNullForUnknownProject() {
        val store = ProjectStore(root)
        assertNull(store.open("Nope"))
    }

    @Test
    fun importDirectoryIsCreatedOnDemand() {
        val store = ProjectStore(root)
        val project = store.create("Importer").getOrThrow()
        val imports = store.importDirectory(project)
        assertTrue(imports.isDirectory)
        assertEquals("imports", imports.name)
    }
}
