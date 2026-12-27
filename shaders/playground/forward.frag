#version 450

// Placeholder Forward+ fragment shader for O5MForwardPlusRenderer's
// forward-opaque pass. Same varyings as playground/gbuffer.vert, same
// bindings as the G-buffer pass (set 1 params, set 2 textures, push
// materialIndex) plus set 3, this pass's inputs:
//   b0  depth of the depth prepass
//   b4  tileLightCount      b5  tileLightList
//   b6  tileAreaLightCount  b7  tileAreaLightList
// It writes albedo and leaves the lighting to you: that is the Forward+
// exercise (per-pixel, read this pixel's tile lists, shade with the material
// table in hand -- no G-buffer round trip). Replace with pbr/pbr_forward.frag.

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUV;

layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"     // set 0 b0
#include "common/light.glsl"      // set 0 b6 pointLights, b7 areaLights
#include "common/model.glsl"
#include "common/material.glsl"
#include "culling/tile_common.glsl"

layout(set = 3, binding = 0) uniform sampler2D uDepth;
layout(set = 3, binding = 4, std430) readonly buffer TileLightCount { uint counts[]; } tileLightCount;
layout(set = 3, binding = 5, std430) readonly buffer TileLightList  { uint indices[]; } tileLightList;
layout(set = 3, binding = 6, std430) readonly buffer TileAreaLightCount { uint counts[]; } tileAreaLightCount;
layout(set = 3, binding = 7, std430) readonly buffer TileAreaLightList  { uint indices[]; } tileAreaLightList;

void main() {
    // Depth test against the prepass, in the shader: this pass binds no depth
    // attachment (see O5MForwardPlusRenderer). gl_FragCoord.z is this
    // fragment's own depth value; the texel under the pixel centre is the
    // prepass depth of whatever is in front.
    uvec2 screenSize = uvec2(textureSize(uDepth, 0));
    float prepassDepth = texture(uDepth, gl_FragCoord.xy / vec2(screenSize)).r;
    if (gl_FragCoord.z > prepassDepth + 1e-6)
        discard;

    MaterialParams material = materials.items[pc.materialIndex];
    vec3 albedo = (material.albedoFactor * texture(uBaseColorMap, vUV)).rgb;
    vec3 N = normalize(vNormal);

    // gl_FragCoord is the pixel centre (x + 0.5), so this floors to the pixel
    // index, as in pbr_point_lights.frag.
    uvec2 grid = (screenSize + kTileSize - 1u) / kTileSize;
    uint  tile = tileIndexOf(uvec2(gl_FragCoord.xy) / kTileSize, grid);

    vec3 Lo = vec3(0.0);

    // TODO(you): the punctual lights of this tile. L = light.positionRadius.xyz
    // - worldPos, attenuation over light.cull_params.x, accumulateDirect() with
    // the BRDF of this surface (metallic / roughness from material.mrFactor and
    // the metallicRoughness map -- the same decode as object.frag).
    uint count = min(tileLightCount.counts[tile], kMaxLightsPerTile);
    for (uint i = 0u; i < count; ++i) {
        PointLight light = pointLights.p[tileLightList.indices[tileListBase(tile) + i]];
    }

    // TODO(you): the area lights of this tile, accumulateAreaLight() with the
    // LTC LUTs (set 1 b8/b9 of lighting-points; bind them here the same way).
    uint areaCount = min(tileAreaLightCount.counts[tile], kMaxLightsPerTile);
    for (uint i = 0u; i < areaCount; ++i) {
        AreaLight light = areaLights.p[tileAreaLightList.indices[tileListBase(tile) + i]];
    }

    // TODO(you): the sun (lights.sun) and IBL, so that Forward+ matches the
    // deferred pipeline's lighting-global.
    outColor = vec4(albedo + Lo, 1.0);
}
