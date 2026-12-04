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

// sRGB EOTF^-1: the piecewise transfer function, not a 1/2.2 power approximation. The power
// curve is visibly wrong on dark UI/grid lines, which is where an editor spends its time.
vec3 linearToSrgb(vec3 linearColor) {
    vec3 low = linearColor * 12.92;
    vec3 high = 1.055 * pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(high, low, step(linearColor, vec3(0.0031308)));
}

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
    fragColor = vec4(linearToSrgb(mapped), 1.0);
}
