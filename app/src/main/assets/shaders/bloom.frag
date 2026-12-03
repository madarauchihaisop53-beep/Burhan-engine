#version 300 es
// BURHAN ENGINE - bloom extraction and separable blur.
// One program, three modes: bright-pass extraction, horizontal blur, vertical blur.
precision highp float;

in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uSource;
uniform vec2 uTexel;      // one texel in source coordinates
uniform int uMode;        // 0 = extract, 1 = blur horizontal, 2 = blur vertical
uniform float uThreshold;

float luminance(vec3 color) {
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

void main() {
    vec3 color = texture(uSource, vUv).rgb;
    if (uMode == 0) {
        // Soft knee: subtract the threshold, keep HDR energy above it.
        float brightness = luminance(color);
        float contribution = max(brightness - uThreshold, 0.0) / max(brightness, 1e-4);
        fragColor = vec4(color * contribution, 1.0);
        return;
    }
    vec2 direction = uMode == 1 ? vec2(uTexel.x, 0.0) : vec2(0.0, uTexel.y);
    // 9-tap Gaussian, normalised.
    const float weights[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec3 result = color * weights[0];
    for (int i = 1; i < 5; ++i) {
        vec2 offset = direction * float(i);
        result += texture(uSource, vUv + offset).rgb * weights[i];
        result += texture(uSource, vUv - offset).rgb * weights[i];
    }
    fragColor = vec4(result, 1.0);
}
