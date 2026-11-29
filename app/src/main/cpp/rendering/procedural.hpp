// Procedurally generated meshes: the engine's built-in primitives, the editor grid,
// coordinate axes, gizmo handles and the fullscreen triangle used by the sky pass.
// Everything here is generated from code (no binary assets required to boot).
#pragma once

#include "rendering/mesh.hpp"

namespace burhan {
namespace procedural {

MeshData cube(float size = 1.0f);
MeshData plane(float size = 10.0f, int subdivisions = 1);
MeshData uvSphere(float radius = 0.5f, int segments = 32, int rings = 16);
MeshData cylinder(float radius = 0.5f, float height = 1.0f, int segments = 24);
// Height-field terrain generated with seeded value-noise fBm. Normals are derived
// analytically from the height field so lighting is correct without extra smoothing.
MeshData terrain(int resolution = 64, float size = 100.0f, float amplitude = 8.0f, uint32_t seed = 1337,
                 int octaves = 4);

// Line geometry (PrimitiveTopology::Lines).
MeshData gridLines(int halfCount = 20, float spacing = 0.5f);
MeshData axisLines(float length = 1.0f);
// +X aligned translate arrow (triangles) - rotate it for Y and Z.
MeshData gizmoArrowMesh(float length = 1.0f);
// +X aligned scale handle: thin shaft ending in a wire cube (lines).
MeshData gizmoScaleHandleMesh(float length = 1.0f);
// Ring lying in the XZ plane around +Y (lines) - used for the rotate gizmo.
MeshData gizmoRotateRingMesh(float radius = 1.0f, int segments = 64);
MeshData fullscreenTriangle();
// Unit cube wireframe centred at the origin (edge length = size); used for selection bounds.
MeshData boxWireLines(float size = 1.0f);

}  // namespace procedural
}  // namespace burhan
