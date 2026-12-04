#version 300 es
// BURHAN ENGINE - SSAO bilateral upsample.
// The raw AO field is half the scene resolution and noisy; this pass renders at full scene
// resolution and blends a 5x5 spatial Gaussian against each tap's view-space depth difference,
// so AO survives edges instead of bleeding across them. Writes the filtered AO field in r.
precision highp float;
precision highp sampler2D;

uniform sampler2D uSource;      // half-resolution raw AO from ssao.frag
uniform sampler2D uSceneDepth;  // full-resolution resolved scene depth, [0,1]
uniform mat4 uInvProjection;
uniform vec2 uTexelSource;      // 1.0 / AO target size
uniform float uDepthSigma;      // view-space depth tolerance (world units)

in vec2 vUv;
out vec4 fragColor;

float viewDepth(vec2 uv) {
    float depth = texture(uSceneDepth, uv).r;
    vec4 ndc = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 view = uInvProjection * ndc;
    return view.z / view.w;
}

void main() {
    float centerDepth = texture(uSceneDepth, vUv).r;
    if (centerDepth >= 0.99999) {
        fragColor = vec4(1.0, 1.0, 1.0, 1.0);
        return;
    }
    float centerZ = viewDepth(vUv);
    float total = 0.0;
    float weightSum = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec2 offset = vec2(float(x), float(y)) * uTexelSource;
            float ao = texture(uSource, vUv + offset).r;
            float gauss = exp(-float(x * x + y * y) / 3.92);  // sigma = 1.4
            float dz = abs(viewDepth(vUv + offset) - centerZ);
            float depthWeight = exp(-(dz * dz) / (uDepthSigma * uDepthSigma));
            float weight = gauss * depthWeight;
            total += ao * weight;
            weightSum += weight;
        }
    }
    float ao = weightSum > 1e-5 ? total / weightSum : texture(uSource, vUv).r;
    fragColor = vec4(clamp(ao, 0.0, 1.0), 1.0, 1.0, 1.0);
}
