#version 300 es
// BART conventional temporal accumulation (experimental).
// History is reprojected with the previous view-projection matrix. A depth-aware validity test
// rejects disocclusions, then a 3x3 neighbourhood clamp limits ghosting. No motion-vector texture is
// required: camera motion is reconstructed from depth, which is what a forward renderer has.
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSource;
uniform sampler2D uDepth;
uniform sampler2D uHistory;
uniform mat4 uInvViewProj;
uniform mat4 uPrevViewProj;
uniform vec2 uSourceTexel;
uniform float uHistoryWeight;
uniform int uHistoryValid;

vec3 worldFromDepth(vec2 uv, float depth) {
    vec4 clip = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 world = uInvViewProj * clip;
    return world.xyz / max(world.w, 1e-6);
}

void main() {
    vec3 current = texture(uSource, vUv).rgb;
    if (uHistoryValid == 0) {
        fragColor = vec4(current, 1.0);
        return;
    }
    float depth = texture(uDepth, vUv).r;
    if (depth >= 1.0) {
        fragColor = vec4(current, 1.0);
        return;
    }
    vec3 world = worldFromDepth(vUv, depth);
    vec4 previousClip = uPrevViewProj * vec4(world, 1.0);
    vec2 historyUv = (previousClip.xy / max(previousClip.w, 1e-6)) * 0.5 + 0.5;
    if (historyUv.x < 0.0 || historyUv.x > 1.0 || historyUv.y < 0.0 || historyUv.y > 1.0) {
        fragColor = vec4(current, 1.0);
        return;
    }
    vec3 history = texture(uHistory, historyUv).rgb;

    // 3x3 neighbourhood clamp: the standard anti-ghosting guard. History outside the local colour
    // range is clamped, so a disoccluded object cannot drag stale colour into the image.
    vec3 minColor = current;
    vec3 maxColor = current;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec3 sampleColor = texture(uSource, vUv + vec2(float(x), float(y)) * uSourceTexel).rgb;
            minColor = min(minColor, sampleColor);
            maxColor = max(maxColor, sampleColor);
        }
    }
    history = clamp(history, minColor, maxColor);
    // Depth discontinuity rejection: a 2% relative depth jump marks a likely disocclusion.
    float previousDepth = texture(uDepth, historyUv).r;
    if (abs(previousDepth - depth) > 0.02 * max(depth, 0.01)) {
        fragColor = vec4(current, 1.0);
        return;
    }
    fragColor = vec4(mix(current, history, clamp(uHistoryWeight, 0.0, 0.95)), 1.0);
}
