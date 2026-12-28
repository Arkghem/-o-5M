#version 450

// Deferred lighting-points pass of the showcase: adds the tile-culled punctual
// lights (inverse-square + smooth range window) and rectangular LTC area
// lights on top of lighting-global's result.
//
// set 0: frame globals (camera, lights, point/area SSBOs)
// set 1: b0 albedo, b1 normal, b2 depth, b3 hdrColor,
//        b4..b7 tile lists, b8/b9 LTC LUTs, b10 material (metallic, roughness, ao)

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"
#include "common/light.glsl"
#include "common/math.glsl"
#include "pbr/pbr.glsl"
#include "showcase/shading_common.glsl"
#include "culling/tile_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 3) uniform sampler2D uHdrColor;
layout(set = 1, binding = 4, std430) readonly buffer TileLightCount { uint counts[]; } tileLightCount;
layout(set = 1, binding = 5, std430) readonly buffer TileLightList  { uint indices[]; } tileLightList;
layout(set = 1, binding = 6, std430) readonly buffer TileAreaLightCount { uint counts[]; } tileAreaLightCount;
layout(set = 1, binding = 7, std430) readonly buffer TileAreaLightList  { uint indices[]; } tileAreaLightList;
layout(set = 1, binding = 10) uniform sampler2D uMaterial;

#include "pbr/ltc.glsl"
#include "pbr/area_light.glsl"

void main() {
    vec3 hdr = texture(uHdrColor, vUV).rgb;
    float depth = texture(uDepth, vUV).r;
    if (depth >= 1.0) {
        outColor = vec4(hdr, 1.0);
        return;
    }

    uvec2 screenSize = uvec2(textureSize(uDepth, 0));
    uvec2 grid = (screenSize + kTileSize - 1u) / kTileSize;
    uint tile = tileIndexOf(uvec2(gl_FragCoord.xy) / kTileSize, grid);

    vec3 worldPos = reconstructWorldPosition(vUV, depth);
    Surface s;
    s.albedo = texture(uAlbedo, vUV).rgb;
    s.normal = decodeGBufferNormal(texture(uNormal, vUV).rgb);
    vec3 material = texture(uMaterial, vUV).rgb;
    s.metallic = material.x;
    s.roughness = material.y;
    s.ao = material.z;
    s.view = normalize(camera.camPos.xyz - worldPos);

    vec3 Lo = vec3(0.0);

    uint count = min(tileLightCount.counts[tile], kMaxLightsPerTile);
    for (uint i = 0u; i < count; ++i) {
        PointLight light = pointLights.p[tileLightList.indices[tileListBase(tile) + i]];
        accumulatePointLight(Lo, s, worldPos, light);
    }

    uint areaCount = min(tileAreaLightCount.counts[tile], kMaxLightsPerTile);
    for (uint i = 0u; i < areaCount; ++i) {
        AreaLight light = areaLights.p[tileAreaLightList.indices[tileListBase(tile) + i]];
        accumulateAreaLight(Lo, s, worldPos, light);
    }

    outColor = vec4(hdr + Lo, 1.0);
}
