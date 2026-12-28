#version 450

// Showcase geometry vertex shader: shared by the deferred G-buffer pass, the
// Forward+ depth prepass and the Forward+ opaque pass. Matches the framework
// vertex contract (O5MMeshVertexInput): loc0 pos, loc1 normal, loc2 tangent,
// loc3 uv. The tangent attribute is deliberately unused: the fragment shaders
// derive the tangent frame from screen-space derivatives of world position and
// UV, so meshes without exported tangents normal-map just as well.

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aTangent;
layout(location = 3) in vec2 aUV;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vUV;

#include "common/camera.glsl"
#include "common/model.glsl"

void main() {
    vec4 world = pc.model * vec4(aPos, 1.0);
    vWorldPos = world.xyz;
    vNormal = mat3(transpose(inverse(pc.model))) * aNormal;
    vUV = aUV;
    gl_Position = camera.proj * camera.view * world;
}
