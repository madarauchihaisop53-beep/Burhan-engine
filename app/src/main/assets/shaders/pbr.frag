#version 300 es
// BURHAN ENGINE - metallic/roughness PBR fragment stage.
// Cook-Torrance GGX specular + Lambert diffuse, hemisphere ambient, one directional
// light with PCF shadowing and up to 8 point lights. Writes linear HDR; the post pass
// owns exposure, the ACES fit and the sRGB encode.
precision highp float;
precision highp sampler2DShadow;

// Compile-time feature masks (one program per combination the material set uses).
#ifndef HAS_BASE_COLOR_TEX
#define HAS_BASE_COLOR_TEX 0
#endif
#ifndef HAS_NORMAL_TEX
#define HAS_NORMAL_TEX 0
#endif
#ifndef HAS_METAL_ROUGH_TEX
#define HAS_METAL_ROUGH_TEX 0
#endif
#ifndef HAS_EMISSIVE_TEX
#define HAS_EMISSIVE_TEX 0
#endif

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUv;
in vec3 vTangent;

out vec4 fragColor;

// Frame constants in one std140 block: 7 vec4 = 112 bytes, one update per frame instead of
// ~28 individual uploads. vec4 packing keeps the CPU and GPU layouts identical.
layout(std140) uniform FrameBlock {
    vec4 uCameraPos;        // xyz
    vec4 uCameraForward;    // xyz
    vec4 uLightDir;         // xyz
    vec4 uLightColor;       // rgb = colour, a = intensity
    vec4 uSkyColor;         // rgb
    vec4 uGroundColor;      // rgb
    vec4 uAmbientExposure;  // x = ambient, y = exposure, z = hdr flag
};
// Per-material constants. One 48-byte block per draw replaces five scalar/vector uploads.
layout(std140) uniform MaterialBlock {
    vec4 uBaseColorFactor;   // rgb
    vec4 uEmissiveFactor;    // rgb
    vec4 uMaterialParams;    // x = metallic, y = roughness, z = opacity
};

uniform sampler2D uBaseColorTex;
uniform sampler2D uNormalTex;
uniform sampler2D uMetalRoughTex;
uniform sampler2D uEmissiveTex;
// SSAO (P1.10): full-scene-resolution filtered AO in r. Bound on unit 8 when the AO pass ran this
// frame; uAoEnabled is 0 otherwise, in which case the multiply is skipped entirely.
uniform sampler2D uAoTex;
uniform int uAoEnabled;
uniform int uHasBaseColorTex;
uniform int uHasNormalTex;
uniform int uHasMetalRoughTex;
uniform int uHasEmissiveTex;

// Up to four cascades. uShadowTex/uShadowTexFar are kept as the first two cascades for
// compatibility with the original 2-cascade path; the full arrays drive 3/4-cascade modes.
uniform sampler2DShadow uShadowTex;
uniform sampler2DShadow uShadowTexFar;
uniform sampler2DShadow uShadowTex2;
uniform sampler2DShadow uShadowTex3;
uniform mat4 uShadowMatrix;
uniform mat4 uShadowMatrixFar;
uniform mat4 uShadowMatrix2;
uniform mat4 uShadowMatrix3;
uniform int uShadowEnabled;
uniform int uShadowCascadeCount;
uniform float uShadowTexelSize;
uniform float uShadowSplit;   // near cascade end / cascade 1 start
uniform float uShadowSplit1;  // cascade 1 end / cascade 2 start
uniform float uShadowSplit2;  // cascade 2 end / cascade 3 start

uniform int uPointLightCount;
uniform vec4 uPointLightPos[8];        // xyz = position, w = range
uniform vec4 uPointLightColor[8];      // rgb = colour, a = intensity
uniform vec4 uPointLightSpotDir[8];    // xyz = spot direction
uniform vec4 uPointLightSpotAngle[8];  // x = cos(inner/2), y = cos(outer/2)

const float PI = 3.14159265359;

float distributionGGX(vec3 n, vec3 h, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float nDotH = max(dot(n, h), 0.0);
    float d = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-6);
}

float geometrySchlickGGX(float nDotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return nDotV / (nDotV * (1.0 - k) + k);
}

float geometrySmith(vec3 n, vec3 v, vec3 l, float roughness) {
    return geometrySchlickGGX(max(dot(n, v), 0.0), roughness) *
           geometrySchlickGGX(max(dot(n, l), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 acesFilm(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

float shadowTap(sampler2DShadow shadowMap, mat4 lightMatrix, vec3 normal, vec3 lightDir, vec3 worldPos) {
    vec4 lightSpace = lightMatrix * vec4(worldPos + normal * 0.015, 1.0);
    vec3 proj = lightSpace.xyz / lightSpace.w;
    proj = proj * 0.5 + 0.5;
    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0) {
        return 1.0;
    }
    float bias = max(0.006 * (1.0 - dot(normal, lightDir)), 0.0012);
    float sum = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 offset = vec2(float(x), float(y)) * uShadowTexelSize;
            sum += texture(shadowMap, vec3(proj.xy + offset, proj.z - bias));
        }
    }
    return sum / 9.0;
}

float shadowVisibility(vec3 normal, vec3 lightDir, float viewDepth) {
    if (uShadowEnabled == 0) {
        return 1.0;
    }
    // Each cascade owns a view-depth interval [split[i], split[i+1]). The near cascade carries
    // contact detail; the last cascade is the safety net for the horizon. The 2-cascade path keeps
    // the original single-split comparison so its image is unchanged.
    if (uShadowCascadeCount <= 1) {
        return shadowTap(uShadowTex, uShadowMatrix, normal, lightDir, vWorldPos);
    }
    if (viewDepth < uShadowSplit) {
        return shadowTap(uShadowTex, uShadowMatrix, normal, lightDir, vWorldPos);
    }
    if (uShadowCascadeCount == 2) {
        return shadowTap(uShadowTexFar, uShadowMatrixFar, normal, lightDir, vWorldPos);
    }
    if (viewDepth < uShadowSplit1) {
        return shadowTap(uShadowTexFar, uShadowMatrixFar, normal, lightDir, vWorldPos);
    }
    if (uShadowCascadeCount == 3 || viewDepth < uShadowSplit2) {
        return shadowTap(uShadowTex2, uShadowMatrix2, normal, lightDir, vWorldPos);
    }
    return shadowTap(uShadowTex3, uShadowMatrix3, normal, lightDir, vWorldPos);
}

// Analytic approximation of the split-sum environment BRDF (Karis, "Physically Based Shading
// on Mobile"). There is no reflection probe or prefiltered IBL chain yet, so the hemisphere
// term below is the only environment radiance available. Without this term a metal gets no
// ambient specular at all: its diffuse colour is multiplied by (1 - metallic), so a metallic
// material lit by ambient only came out near black. This approximates the missing GGX
// integral rather than inventing a light.
vec2 envBRDFApprox(float roughness, float nDotV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * nDotV)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}

vec3 shade(vec3 n, vec3 v, vec3 l, vec3 radiance, vec3 albedo, float metallic, float roughness, vec3 f0) {
    vec3 h = normalize(v + l);
    float nDotL = max(dot(n, l), 0.0);
    if (nDotL <= 0.0) {
        return vec3(0.0);
    }
    float d = distributionGGX(n, h, roughness);
    float g = geometrySmith(n, v, l, roughness);
    vec3 f = fresnelSchlick(max(dot(h, v), 0.0), f0);
    vec3 specular = (d * g * f) / max(4.0 * max(dot(n, v), 0.0) * nDotL, 1e-4);
    vec3 kd = (vec3(1.0) - f) * (1.0 - metallic);
    vec3 diffuse = kd * albedo / PI;
    return (diffuse + specular) * radiance * nDotL;
}

void main() {
    vec3 albedo = uBaseColorFactor.rgb;
#if HAS_BASE_COLOR_TEX
    albedo *= texture(uBaseColorTex, vUv).rgb;
#endif

    float metallic = clamp(uMaterialParams.x, 0.0, 1.0);
    float roughness = clamp(uMaterialParams.y, 0.04, 1.0);
#if HAS_METAL_ROUGH_TEX
    vec4 mr = texture(uMetalRoughTex, vUv);
    roughness *= mr.g;
    metallic *= mr.b;
    roughness = clamp(roughness, 0.04, 1.0);
    metallic = clamp(metallic, 0.0, 1.0);
#endif
    roughness = clamp(roughness, 0.045, 1.0);
    metallic = clamp(metallic, 0.0, 1.0);

    vec3 n = normalize(vNormal);
#if HAS_NORMAL_TEX
        vec3 tangentNormal = texture(uNormalTex, vUv).xyz * 2.0 - 1.0;
        vec3 t = normalize(vTangent - n * dot(n, vTangent));
        vec3 b = cross(n, t);
        n = normalize(mat3(t, b, n) * tangentNormal);
#endif

    vec3 v = normalize(uCameraPos.xyz - vWorldPos);
    float viewDepth = dot(vWorldPos - uCameraPos.xyz, uCameraForward.xyz);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    vec3 outgoing = vec3(0.0);

    // Directional light
    vec3 l = normalize(-uLightDir.xyz);
    float visibility = shadowVisibility(n, l, viewDepth);
    outgoing += shade(n, v, l, uLightColor.rgb * uLightColor.a * visibility, albedo, metallic, roughness, f0);

    // Point lights
    for (int i = 0; i < 8; ++i) {
        if (i >= uPointLightCount) {
            break;
        }
        vec4 lightPos = uPointLightPos[i];
        vec3 toLight = lightPos.xyz - vWorldPos;
        float dist = length(toLight);
        if (dist > lightPos.w) {
            continue;
        }
        vec3 plDir = toLight / max(dist, 1e-4);
        // Smooth windowed inverse-square falloff: keeps light radius predictable.
        float window = clamp(1.0 - pow(dist / max(lightPos.w, 0.001), 4.0), 0.0, 1.0);
        float attenuation = window * window / (1.0 + dist * dist);
        // Spot cone: 1 inside the inner cone, smooth to 0 at the outer cone. A point light
        // has cos(outer) = -1, so the cone factor is 1 everywhere.
        vec2 cone = uPointLightSpotAngle[i].xy;
        float coneDot = dot(-plDir, normalize(uPointLightSpotDir[i].xyz));
        float coneFactor = clamp((coneDot - cone.y) / max(cone.x - cone.y, 1e-4), 0.0, 1.0);
        attenuation *= coneFactor * coneFactor;
        vec3 radiance = uPointLightColor[i].rgb * uPointLightColor[i].a * attenuation;
        outgoing += shade(n, v, plDir, radiance, albedo, metallic, roughness, f0);
    }

    // Hemispherical ambient approximation of image based lighting: diffuse from the surface
    // facing the sky, specular from the split-sum approximation above.
    vec3 envRadiance = mix(uGroundColor.rgb, uSkyColor.rgb, 0.5 + 0.5 * n.y) * uAmbientExposure.x;
    float nDotV = max(dot(n, v), 0.0);
    vec2 envBrdf = envBRDFApprox(roughness, nDotV);
    vec3 ambientDiffuse = envRadiance * albedo * (1.0 - metallic);
    vec3 ambientSpecular = envRadiance * (f0 * envBrdf.x + envBrdf.y);
    vec3 ambient = ambientDiffuse + ambientSpecular;
    if (uAoEnabled == 1) {
        // Occlusion modulates ambient only: direct and emissive light are unaffected.
        ambient *= texture(uAoTex, vUv).r;
    }
    vec3 emissive = uEmissiveFactor.rgb;
#if HAS_EMISSIVE_TEX
    emissive *= texture(uEmissiveTex, vUv).rgb;
#endif

    vec3 color = ambient + outgoing + emissive;
    if (uAmbientExposure.z < 0.5) {
        color *= uAmbientExposure.y;
        color = acesFilm(color);
        color = pow(color, vec3(1.0 / 2.2));
    }
    // HDR: linear output; post owns exposure, tone map and the display encode.
    fragColor = vec4(color, uMaterialParams.z);
}
