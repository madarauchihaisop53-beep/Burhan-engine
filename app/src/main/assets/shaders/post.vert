#version 300 es
// BURHAN ENGINE - fullscreen triangle for post-processing passes.
layout(location = 0) in vec3 aPosition;
out vec2 vUv;
void main() {
    // The fullscreen triangle covers [-1,3]x[-1,3]; the visible part is [0,1] in UV space.
    vUv = aPosition.xy * 0.5 + 0.5;
    gl_Position = vec4(aPosition.xy, 0.0, 1.0);
}
