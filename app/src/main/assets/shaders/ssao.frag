#version 300 es
// BURHAN ENGINE - SSAO generation from the resolved scene depth.
// Reconstructs view-space position from the depth texture, derives a view-space normal from
// screen-space derivatives, and evaluates a cosine-weighted hemisphere kernel rotated per pixel.
// Runs at half scene resolution; the AO field is bilateral-upsampled by ssao_blur.frag.
// Writes linear AO in r (1 = unoccluded, 0 = fully occluded). Never touches scene colour.
precision highp float;
precision highp sampler2D;

uniform sampler2D uSceneDepth;  // resolved scene depth, [0,1] (no compare mode)
uniform mat4 uInvProjection;
uniform mat4 uProjection;
uniform vec2 uResolution;       // AO target resolution in pixels, for the per-texel rotation hash
uniform vec4 uKernel[32];       // xyz = tangent-space hemisphere direction (z >= 0)
uniform int uSampleCount;       // active kernel taps: 8 / 16 / 32
uniform float uRadius;          // sampling radius in view-space units
uniform float uBias;            // depth bias in view-space units
uniform float uStrength;        // 0 = no occlusion, 1 = full

in vec2 vUv;
out vec4 fragColor;

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 viewPosition(vec2 uv, float depth) {
    // GL depth stores [0,1]; the clip-space NDC z is [-1,1] under GL conventions.
    vec4 ndc = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 view = uInvProjection * ndc;
    return view.xyz / view.w;
}

void main() {
    float centerDepth = texture(uSceneDepth, vUv).r;
    if (centerDepth >= 0.99999) {
        // Clear depth (the background): nothing to occlude.
        fragColor = vec4(1.0, 1.0, 1.0, 1.0);
        return;
    }
    vec3 viewPos = viewPosition(vUv, centerDepth);
    // View-space normal from derivatives. dFdx/dFdy are quad-wide, which matches the
    // half-resolution target: each 2x2 fragment quad covers one AO texel.
    vec3 tangent = dFdx(viewPos);
    vec3 bitangent = dFdy(viewPos);
    vec3 normal = cross(tangent, bitangent);
    float normalLength = length(normal);
    if (normalLength < 1e-8) {
        fragColor = vec4(1.0, 1.0, 1.0, 1.0);
        return;
    }
    normal /= normalLength;
    // Sample the hemisphere around the surface normal, facing the viewer.
    if (dot(normal, -viewPos) < 0.0) {
        normal = -normal;
    }

    // Deterministic per-texel rotation: no frame-to-frame swimming, and the blur pass removes the
    // remaining banding. Coordinates are in AO-texel units so adjacent pixels rotate independently.
    vec2 cell = floor(vUv * uResolution);
    vec2 random2d = vec2(hash12(cell + vec2(19.19, 73.73)), hash12(cell + vec2(47.91, 11.17)));
    vec3 randomVec = normalize(vec3(random2d * 2.0 - 1.0, 0.0));
    vec3 tangentSample = randomVec - normal * dot(randomVec, normal);
    if (length(tangentSample) < 1e-4) {
        // Normal faced the camera almost exactly; pick any axis perpendicular to it.
        vec3 axis = abs(normal.z) < 0.99 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
        tangentSample = normalize(cross(axis, normal));
    } else {
        tangentSample = normalize(tangentSample);
    }
    vec3 bitangentSample = cross(normal, tangentSample);
    mat3 tbn = mat3(tangentSample, bitangentSample, normal);

    float occlusion = 0.0;
    for (int i = 0; i < 32; ++i) {
        if (i >= uSampleCount) {
            break;
        }
        vec3 sampleDir = tbn * uKernel[i].xyz;
        vec3 samplePos = viewPos + sampleDir * uRadius;
        // Reproject the sample to screen space and compare against stored depth.
        vec4 offset = uProjection * vec4(samplePos, 1.0);
        vec2 sampleUv = (offset.xy / offset.w) * 0.5 + 0.5;
        if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 || sampleUv.y > 1.0) {
            continue;
        }
        float sampleDepth = texture(uSceneDepth, sampleUv).r;
        vec3 neighborPos = viewPosition(sampleUv, sampleDepth);
        float rangeCheck = smoothstep(0.0, 1.0, uRadius / max(abs(viewPos.z - neighborPos.z), 1e-4));
        // Closer-to-viewer geometry at the sample's direction means the sample is occluded.
        if (neighborPos.z > samplePos.z + uBias) {
            occlusion += rangeCheck;
        }
    }
    float ao = 1.0 - (occlusion / float(max(uSampleCount, 1))) * uStrength;
    fragColor = vec4(clamp(ao, 0.0, 1.0), 1.0, 1.0, 1.0);
}
