package com.burhan.engine.project

import java.io.File

/**
 * Project manager on top of the app's private files directory.
 *
 * A project is a plain directory the native engine owns: `scene/main.bsn` for the scene,
 * `scripts/` for Lua, `assets.index.json` for the asset database. Nothing else is required,
 * which keeps projects portable (they can be zipped and opened on another device).
 */
class ProjectStore(root: File) {

    private val projectsDir = File(root, "projects").apply { mkdirs() }

    data class Project(val name: String, val directory: File, val lastOpened: Long) {
        val sceneFile: File get() = File(directory, "scene/main.bsn")
        val hasScene: Boolean get() = sceneFile.exists()
    }

    fun list(): List<Project> =
        projectsDir.listFiles()
            ?.filter { it.isDirectory }
            ?.map { Project(it.name, it, it.lastModified()) }
            ?.sortedByDescending { it.lastOpened }
            ?: emptyList()

    /** Creates the project skeleton. Returns null with a message when the name is unusable. */
    fun create(rawName: String): Result<Project> {
        val name = sanitize(rawName)
        if (name.isEmpty()) {
            return Result.failure(IllegalArgumentException("project name is empty"))
        }
        val directory = File(projectsDir, name)
        if (directory.exists()) {
            return Result.failure(IllegalStateException("a project called \"$name\" already exists"))
        }
        val sceneDir = File(directory, "scene")
        if (!sceneDir.mkdirs() && !sceneDir.isDirectory) {
            return Result.failure(IllegalStateException("cannot create $sceneDir"))
        }
        File(directory, "scripts").mkdirs()
        return Result.success(Project(name, directory, directory.lastModified()))
    }

    fun open(name: String): Project? {
        val directory = File(projectsDir, name)
        if (!directory.isDirectory) return null
        directory.setLastModified(System.currentTimeMillis())
        return Project(name, directory, directory.lastModified())
    }

    fun delete(name: String): Boolean {
        val directory = File(projectsDir, name)
        return directory.exists() && directory.deleteRecursively()
    }

    /** Directory used for files copied in through the Storage Access Framework. */
    fun importDirectory(project: Project): File =
        File(project.directory, "imports").apply { mkdirs() }

    companion object {
        private val ALLOWED = Regex("[^A-Za-z0-9 _-]")

        fun sanitize(raw: String): String = raw.trim().replace(ALLOWED, "").take(48)
    }
}
