#version 300 es
// BURHAN ENGINE - fullscreen triangle used by the procedural sky gradient.
layout(location = 0) in vec3 aPosition;
out vec2 vNdc;
void main() {
    vNdc = aPosition.xy;
    gl_Position = vec4(aPosition.xy, 1.0, 1.0);
}
