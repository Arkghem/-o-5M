#version 450

// Placeholder G-buffer fragment shader: fills the standard G-buffer table of
// O5MDeferredRenderer (channel i = output location i) from the material table
// and the material's texture set. Same bindings as geometry/object.frag
// (set 1 params, set 2 textures, push.materialIndex), minus normal mapping and
// the occlusion strength. Replace with geometry/object.frag when it is done.

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUV;

layout(location = 0) out vec4 gAlbedo;
layout(location = 1) out vec4 gNormal;
layout(location = 2) out vec4 gMaterial;
layout(location = 3) out vec4 gEmissive;

#include "common/model.glsl"
#include "common/material.glsl"

void main() {
    MaterialParams material = materials.items[pc.materialIndex];

    // A missing base-color texture binds a 1x1 white dummy, so the product is
    // just the factor.
    gAlbedo = material.albedoFactor * texture(uBaseColorMap, vUV);

    // gbuffer_read.glsl decodes [0, 1] back to [-1, 1].
    gNormal = vec4(normalize(vNormal) * 0.5 + 0.5, 1.0);

    // glTF packs metallic in B and roughness in G. A missing map binds the
    // white dummy, so the factors pass through unchanged.
    vec4 mr = texture(uMetallicRoughnessMap, vUV);
    gMaterial = vec4(material.mrFactor.x * mr.b, material.mrFactor.y * mr.g, 1.0, 0.0);

    gEmissive = vec4(material.emissiveFactor.rgb * texture(uEmissiveMap, vUV).rgb *
                     material.emissiveFactor.w, 1.0);
}
