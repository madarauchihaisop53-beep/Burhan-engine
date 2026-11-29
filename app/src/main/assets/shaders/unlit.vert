#version 300 es
// BURHAN ENGINE - unlit stage used for the grid, axes, gizmo handles, selection
// bounds and other editor overlays. The colour comes from a uniform so a single
// mesh can be re-used with different tints.
layout(location = 0) in vec3 aPosition;
uniform mat4 uModel;
uniform mat4 uViewProj;
void main() {
    gl_Position = uViewProj * uModel * vec4(aPosition, 1.0);
}
