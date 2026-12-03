#version 300 es
// BURHAN ENGINE - HDR resolve: exposure, ACES filmic tone map, sRGB encode.
// The scene renders into a linear Rgba16Float target; this is the only place that
// compresses it for the display, so highlights keep their colour on the way down.
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform float uExposure;
uniform int uBloomEnabled;
uniform float uBloomStrength;

vec3 acesFilm(vec3 x) {
    // Narkowicz ACES approximation.
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 hdr = texture(uScene, vUv).rgb;
    if (uBloomEnabled == 1) {
        hdr += texture(uBloom, vUv).rgb * uBloomStrength;
    }
    hdr *= uExposure;
    vec3 mapped = acesFilm(hdr);
    fragColor = vec4(pow(mapped, vec3(1.0 / 2.2)), 1.0);
}
