#version 300 es
precision mediump float;
uniform vec4 uColor;
uniform int uHdr;
out vec4 fragColor;
void main() {
    // Editor overlays are linear values; the post pass encodes them for the display. In the LDR
    // fallback the shader encodes directly so the fallback looks like the old renderer.
    fragColor = uHdr == 1 ? uColor : vec4(pow(uColor.rgb, vec3(1.0 / 2.2)), uColor.a);
}
