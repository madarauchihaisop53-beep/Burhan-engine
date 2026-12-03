#version 300 es
// BURHAN ENGINE - PBR vertex stage.
// Attribute locations must match rendering/mesh.hpp (position=0, normal=1, uv=2, tangent=3).
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec3 aTangent;

uniform mat4 uViewProj;

// Per-object constants: model matrix plus the normal matrix stored in the upper 3x3 of a mat4.
// std140 pads mat3 to mat4, so the CPU uploads exactly two mat4s per draw.
layout(std140) uniform ObjectBlock {
    mat4 uModel;
    mat4 uNormalMatrix;
};

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUv;
out vec3 vTangent;

void main() {
    vec4 worldPos = uModel * vec4(aPosition, 1.0);
    vWorldPos = worldPos.xyz;
    vNormal = normalize(mat3(uNormalMatrix) * aNormal);
    vTangent = normalize(mat3(uNormalMatrix) * aTangent);
    vUv = aUv;
    gl_Position = uViewProj * worldPos;
}
