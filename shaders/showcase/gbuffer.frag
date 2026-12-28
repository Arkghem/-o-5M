#version 450

// Showcase deferred G-buffer pass. Writes the showcase G-buffer table:
//   loc 0  gAlbedo    RGBA16F  rgb = linear base color
//   loc 1  gNormal    RGBA16F  world normal * 0.5 + 0.5
//   loc 2  gMaterial  RGBA16F  (metallic, roughness, ao, 0)
//   loc 3  gEmissive  RGBA16F  rgb = linear emissive radiance
// Alpha-masked materials (glTF alphaMode MASK) are cut with discard.

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUV;

layout(location = 0) out vec4 gAlbedo;
layout(location = 1) out vec4 gNormal;
layout(location = 2) out vec4 gMaterial;
layout(location = 3) out vec4 gEmissive;

#include "common/camera.glsl"
#include "common/model.glsl"
#include "common/material.glsl"
#include "pbr/pbr.glsl"
#include "showcase/material_decode.glsl"

void main() {
    vec3 viewDir = normalize(camera.camPos.xyz - vWorldPos);
    Surface s;
    vec3 emissive;
    if (!decodeShowcaseMaterial(pc.materialIndex, vUV, vWorldPos, vNormal, viewDir, s, emissive))
        discard;

    gAlbedo = vec4(s.albedo, 1.0);
    gNormal = vec4(s.normal * 0.5 + 0.5, 1.0);
    gMaterial = vec4(s.metallic, s.roughness, s.ao, 0.0);
    gEmissive = vec4(emissive, 1.0);
}
