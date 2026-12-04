#version 300 es
// BART conventional spatial reconstruction.
// Edge-aware bicubic upsampling plus a restrained local-contrast restore. This is the always
// available non-AI path; it has no model, no inference dependency and no backend-specific state.
// Linear HDR contract (P2-BART-2.4): the input is linear Rgba16F scene colour and the output stays
// linear HDR. Values above 1.0 are preserved for the tone map in post.frag; only a non-negative
// floor is applied, because negative linear light is never meaningful. Upper clamping here would
// clip every highlight before exposure and ACES.
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSource;
uniform vec2 uSourceTexel;
uniform vec2 uOutputTexel;
uniform float uSharpness;
uniform int uChromaPreserve;

float luma(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 sampleSource(vec2 uv) {
    return texture(uSource, clamp(uv, vec2(0.0), vec2(1.0))).rgb;
}

void main() {
    // Catmull-Rom reconstruction. The 12 taps are split into four bilinear-friendly groups so a
    // mobile GPU can execute the pass without a large gather.
    vec2 sourceSize = 1.0 / uSourceTexel;
    vec2 position = vUv * sourceSize - 0.5;
    vec2 base = floor(position);
    vec2 fraction = position - base;
    vec2 t2 = fraction * fraction;
    vec2 t3 = t2 * fraction;
    vec2 w0 = -0.5 * t3 + t2 - 0.5 * fraction;
    vec2 w1 = 1.5 * t3 - 2.5 * t2 + 1.0;
    vec2 w2 = -1.5 * t3 + 2.0 * t2 + 0.5 * fraction;
    vec2 w3 = 0.5 * t3 - 0.5 * t2;

    vec3 color = vec3(0.0);
    for (int y = 0; y < 4; ++y) {
        float wy = y == 0 ? w0.y : (y == 1 ? w1.y : (y == 2 ? w2.y : w3.y));
        vec3 row = vec3(0.0);
        for (int x = 0; x < 4; ++x) {
            float wx = x == 0 ? w0.x : (x == 1 ? w1.x : (x == 2 ? w2.x : w3.x));
            vec2 uv = (base + vec2(float(x - 1), float(y - 1)) + 0.5) * uSourceTexel;
            row += sampleSource(uv) * wx;
        }
        color += row * wy;
    }

    // Edge-aware restraint: the cross-shaped neighbourhood bounds the reconstruction so a sharp
    // edge cannot acquire a bright/dark halo.
    vec3 center = sampleSource(vUv);
    vec3 minNeighbor = min(center,
        min(sampleSource(vUv + vec2(uSourceTexel.x, 0.0)),
            sampleSource(vUv - vec2(uSourceTexel.x, 0.0))));
    minNeighbor = min(minNeighbor,
        min(sampleSource(vUv + vec2(0.0, uSourceTexel.y)),
            sampleSource(vUv - vec2(0.0, uSourceTexel.y))));
    vec3 maxNeighbor = max(center,
        max(sampleSource(vUv + vec2(uSourceTexel.x, 0.0)),
            sampleSource(vUv - vec2(uSourceTexel.x, 0.0))));
    maxNeighbor = max(maxNeighbor,
        max(sampleSource(vUv + vec2(0.0, uSourceTexel.y)),
            sampleSource(vUv - vec2(0.0, uSourceTexel.y))));
    color = clamp(color, minNeighbor, maxNeighbor);

    // Restrained local contrast restoration, deliberately conservative on saturated chroma.
    float sharpness = clamp(uSharpness, 0.0, 1.0) * 0.6;
    if (sharpness > 0.0) {
        vec3 blur = (sampleSource(vUv + vec2(uOutputTexel.x, 0.0)) +
                     sampleSource(vUv - vec2(uOutputTexel.x, 0.0)) +
                     sampleSource(vUv + vec2(0.0, uOutputTexel.y)) +
                     sampleSource(vUv - vec2(0.0, uOutputTexel.y))) * 0.25;
        vec3 sharpened = color + sharpness * (color - blur);
        if (uChromaPreserve == 1) {
            float lumaDelta = luma(sharpened) - luma(color);
            sharpened = color + vec3(lumaDelta);
        }
        color = max(sharpened, vec3(0.0));  // HDR-safe: no upper clamp (see contract above)
    }
    fragColor = vec4(color, 1.0);
}
