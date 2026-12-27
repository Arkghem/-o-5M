#version 450

// Placeholder G-buffer vertex shader for the deferred renderer, written
// against the framework's vertex contract (O5MMeshVertexInput):
//   location 0 aPos, 1 aNormal, 2 aTangent (vec4 attribute, vec3 read), 3 aUV.
// and the push block of common/model.glsl. No normal mapping: it hands the
// interpolated vertex normal to the fragment stage. Replace with
// geometry/object.vert once that one compiles.

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aTangent;
layout(location = 3) in vec2 aUV;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec2 vUV;

#include "common/camera.glsl"
#include "common/model.glsl"

void main() {
    vec4 world = pc.model * vec4(aPos, 1.0);
    // Non-uniform scale needs the inverse transpose; pc.model is per object.
    vNormal = mat3(transpose(inverse(pc.model))) * aNormal;
    vUV = aUV;
    gl_Position = camera.proj * camera.view * world;
}
