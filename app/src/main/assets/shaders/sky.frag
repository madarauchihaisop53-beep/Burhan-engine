#version 300 es
// BURHAN ENGINE - procedural sky: zenith/horizon/ground gradient derived from the
// view ray. Cheaper than a cubemap on low-end devices and always available offline.
precision highp float;

in vec2 vNdc;
out vec4 fragColor;

uniform mat4 uInvViewProj;
uniform vec3 uCameraPos;
uniform vec3 uSkyTop;
uniform vec3 uSkyHorizon;
uniform vec3 uGroundColor;
uniform float uExposure;
uniform int uHdr;

void main() {
    vec4 world = uInvViewProj * vec4(vNdc, 1.0, 1.0);
    vec3 dir = normalize(world.xyz / world.w - uCameraPos);

    float up = clamp(dir.y, -1.0, 1.0);
    vec3 sky = mix(uSkyHorizon, uSkyTop, pow(clamp(up, 0.0, 1.0), 0.55));
    vec3 ground = mix(uSkyHorizon * 0.65, uGroundColor, smoothstep(0.0, -0.35, up));
    vec3 color = up >= 0.0 ? sky : ground;

    // Subtle sun glow so the directional light direction is readable in the viewport.
    color += vec3(1.0, 0.92, 0.78) * 0.06 * pow(clamp(dot(dir, normalize(vec3(0.45, 0.55, 0.35))), 0.0, 1.0), 32.0);

    if (uHdr == 0) {
        color *= uExposure;
        color = color / (color + vec3(1.0));
        color = pow(color, vec3(1.0 / 2.2));
    }
    // HDR: linear output; post owns exposure, ACES and the sRGB encode.
    fragColor = vec4(color, 1.0);
}
