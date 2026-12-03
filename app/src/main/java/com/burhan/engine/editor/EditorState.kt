package com.burhan.engine.editor

import androidx.compose.runtime.Immutable

/**
 * Everything the panels render, parsed from native JSON documents.
 *
 * The UI is a projection of engine state: no field here is invented in Kotlin, and any
 * property the engine does not report simply stays at its default.
 */
@Immutable
data class EditorState(
    val projectName: String = "",
    val version: String = "",
    val graphicsReady: Boolean = false,
    val deviceSummary: String = "",
    val hierarchy: List<HierarchyNode> = emptyList(),
    val selectedId: String? = null,
    val inspector: InspectorData? = null,
    val assets: List<AssetItem> = emptyList(),
    val console: List<ConsoleLine> = emptyList(),
    val toolCount: Int = 0,
    val playing: Boolean = false,
    val paused: Boolean = false,
    val sceneName: String = "",
    val gizmoMode: String = "translate",
    val fps: Double = 0.0,
    val drawCalls: Int = 0,
    val triangles: Int = 0,
    val culled: Int = 0,
    val entityCount: Int = 0,
    val undoDepth: Int = 0,
    val redoDepth: Int = 0,
    val message: String? = null
)

@Immutable
data class HierarchyNode(
    val id: String,
    val name: String,
    val depth: Int,
    val parent: String?,
    val hasMesh: Boolean,
    val hasLight: Boolean,
    val hasScript: Boolean,
    val hasCamera: Boolean,
    val hasRigidBody: Boolean
)

@Immutable
data class AssetItem(
    val id: String,
    val name: String,
    val path: String,
    val type: String,
    val missing: Boolean
)

@Immutable
data class ConsoleLine(
    val seq: Long,
    val level: String,
    val tag: String,
    val message: String
)

/** Inspector payload; arrays are always length 3 and safe to index. */
@Immutable
data class InspectorData(
    val id: String,
    val name: String,
    val position: List<Float>,
    val rotation: List<Float>,
    val scale: List<Float>,
    val hasMesh: Boolean,
    val meshAsset: String?,
    val materialId: String?,
    val materialName: String?,
    val baseColor: List<Float>,
    val metallic: Float,
    val roughness: Float,
    val emissive: List<Float>,
    val hasRigidBody: Boolean,
    val bodyType: Int,
    val mass: Float,
    val scriptPath: String?,
    val lightEnabled: Boolean
)

/** Gizmo modes understood by the native editor bridge, in toolbar order. */
val GizmoModeNames: List<Pair<String, String>> = listOf(
    "select" to "Select",
    "translate" to "Move",
    "rotate" to "Rotate",
    "scale" to "Scale"
)

/** `BodyType` enum ordinals reported by the native inspector. */
val BodyTypeNames: List<String> = listOf("static", "dynamic", "kinematic")
