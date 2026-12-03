#version 300 es
// BURHAN ENGINE - FXAA 3.11-style edge anti-aliasing on the tone-mapped LDR image.
// Single pass, no history and no motion vectors: a practical fallback where temporal AA is not
// available (and the post-chain technique P1.3 asks for). Runs after tone mapping so edge detection
// operates on display-referred luma, not HDR radiance.
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSource;
uniform vec2 uTexel;
uniform float uSubpixel;
uniform float uEdgeThreshold;
uniform float uEdgeThresholdMin;

float luma(vec3 color) {
    return dot(color, vec3(0.299, 0.587, 0.114));
}

vec3 sampleSource(vec2 uv) {
    return texture(uSource, clamp(uv, vec2(0.0), vec2(1.0))).rgb;
}

void main() {
    vec3 rgbM = sampleSource(vUv);
    float lumaM = luma(rgbM);
    float lumaN = luma(sampleSource(vUv + vec2(0.0, -uTexel.y)));
    float lumaS = luma(sampleSource(vUv + vec2(0.0, uTexel.y)));
    float lumaW = luma(sampleSource(vUv + vec2(-uTexel.x, 0.0)));
    float lumaE = luma(sampleSource(vUv + vec2(uTexel.x, 0.0)));
    float lumaMin = min(lumaM, min(min(lumaN, lumaS), min(lumaW, lumaE)));
    float lumaMax = max(lumaM, max(max(lumaN, lumaS), max(lumaW, lumaE)));
    float range = lumaMax - lumaMin;
    if (range < max(uEdgeThresholdMin, lumaMax * uEdgeThreshold)) {
        fragColor = vec4(rgbM, 1.0);
        return;
    }

    float lumaNW = luma(sampleSource(vUv + vec2(-uTexel.x, -uTexel.y)));
    float lumaNE = luma(sampleSource(vUv + vec2(uTexel.x, -uTexel.y)));
    float lumaSW = luma(sampleSource(vUv + vec2(-uTexel.x, uTexel.y)));
    float lumaSE = luma(sampleSource(vUv + vec2(uTexel.x, uTexel.y)));

    float horizontal = abs(lumaN + lumaS - 2.0 * lumaM) * 2.0 +
                       abs(lumaNW + lumaSW - 2.0 * lumaW) +
                       abs(lumaNE + lumaSE - 2.0 * lumaE);
    float vertical = abs(lumaW + lumaE - 2.0 * lumaM) * 2.0 +
                     abs(lumaNW + lumaNE - 2.0 * lumaN) +
                     abs(lumaSW + lumaSE - 2.0 * lumaS);
    bool horizontalEdge = horizontal >= vertical;
    float stepLength = horizontalEdge ? uTexel.y : uTexel.x;

    float luma1 = horizontalEdge ? lumaN : lumaW;
    float luma2 = horizontalEdge ? lumaS : lumaE;
    float gradient1 = abs(luma1 - lumaM);
    float gradient2 = abs(luma2 - lumaM);
    bool firstIsSteeper = gradient1 >= gradient2;
    float gradientScaled = 0.25 * max(gradient1, gradient2);
    float lumaLocalAverage = lumaM + (firstIsSteeper ? luma1 : luma2) * 0.5;
    if (!firstIsSteeper) {
        stepLength = -stepLength;
    }

    vec2 edgeUv = vUv;
    if (horizontalEdge) {
        edgeUv.y += stepLength * 0.5;
    } else {
        edgeUv.x += stepLength * 0.5;
    }

    // Walk along the edge in both directions until the luma leaves the local range. The walk is
    // bounded (12 taps) so cost is predictable on mobile.
    vec2 direction = horizontalEdge ? vec2(uTexel.x, 0.0) : vec2(0.0, uTexel.y);
    vec2 uv1 = edgeUv - direction;
    vec2 uv2 = edgeUv + direction;
    float lumaEnd1 = luma(sampleSource(uv1)) - lumaLocalAverage;
    float lumaEnd2 = luma(sampleSource(uv2)) - lumaLocalAverage;
    bool reached1 = abs(lumaEnd1) >= gradientScaled;
    bool reached2 = abs(lumaEnd2) >= gradientScaled;
    for (int i = 0; i < 10 && (!reached1 || !reached2); ++i) {
        if (!reached1) {
            uv1 -= direction;
            lumaEnd1 = luma(sampleSource(uv1)) - lumaLocalAverage;
            reached1 = abs(lumaEnd1) >= gradientScaled;
        }
        if (!reached2) {
            uv2 += direction;
            lumaEnd2 = luma(sampleSource(uv2)) - lumaLocalAverage;
            reached2 = abs(lumaEnd2) >= gradientScaled;
        }
    }
    float distance1 = horizontalEdge ? (vUv.x - uv1.x) : (vUv.y - uv1.y);
    float distance2 = horizontalEdge ? (uv2.x - vUv.x) : (uv2.y - vUv.y);
    float distance = min(distance1, distance2);
    float edgeLength = distance1 + distance2;
    float pixelOffset = -distance / max(edgeLength, 1e-5) + 0.5;

    // Subpixel aliasing: low-pass the 3x3 neighbourhood and blend based on how much the centre
    // differs from it. This is what removes the "staircase shimmer" on thin geometry.
    float lumaAverage = (lumaN + lumaS + lumaW + lumaE) * 0.25;
    float subpixelOffset = clamp(abs(lumaAverage - lumaM) / max(range, 1e-5), 0.0, 1.0);
    subpixelOffset = subpixelOffset * subpixelOffset * uSubpixel;
    float finalOffset = max(pixelOffset, subpixelOffset);
    if (finalOffset <= 0.0) {
        fragColor = vec4(rgbM, 1.0);
        return;
    }

    vec2 finalUv = vUv;
    if (horizontalEdge) {
        finalUv.y += finalOffset * stepLength;
    } else {
        finalUv.x += finalOffset * stepLength;
    }
    fragColor = vec4(sampleSource(finalUv), 1.0);
}
