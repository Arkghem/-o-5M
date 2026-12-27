#version 450

// lighting-points: the lights that are culled per tile. A fullscreen triangle
// reads the tile light list built by tile_light_cull.glsl and adds the
// punctual lights on top of lighting-global's result:
//     hdrFinal = hdrColor + sum(punctual lights) + sum(area lights)
// The punctual-light loop is meant to be filled by you (see the TODO); the
// rectangular LTC area lights are evaluated below it.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"     // set 0 b0
#include "common/light.glsl"      // set 0 b6 pointLights
#include "common/math.glsl"
#include "pbr/pbr.glsl"           // Surface, evaluateBRDF, accumulateDirect
#include "pbr/gbuffer_read.glsl"  // set 1 b0..b2: G-buffer decode + world position
#include "culling/tile_common.glsl"
#include "pbr/ltc.glsl"           // set 1 b8..b9: LTC LUTs + polygon integration
#include "pbr/area_light.glsl"    // accumulateAreaLight()

// set 1 b3..b5, private to this pass.
layout(set = 1, binding = 3) uniform sampler2D uHdrColor;  // lighting-global output
layout(set = 1, binding = 4, std430) readonly buffer TileLightCount { uint counts[]; } tileLightCount;
layout(set = 1, binding = 5, std430) readonly buffer TileLightList  { uint indices[]; } tileLightList;
layout(set = 1, binding = 6, std430) readonly buffer TileAreaLightCount { uint counts[]; } tileAreaLightCount;
layout(set = 1, binding = 7, std430) readonly buffer TileAreaLightList  { uint indices[]; } tileAreaLightList;

void main() {
    vec3  hdr   = texture(uHdrColor, vUV).rgb;
    float depth = texture(uDepth, vUV).r;

    // Sky: nothing is lit here, pass the global result through unchanged.
    if (depth >= 1.0) {
        outColor = vec4(hdr, 1.0);
        return;
    }

    // gl_FragCoord is the pixel centre (x + 0.5), so this floors to the pixel
    // index. The grid is derived the same way the host derived the dispatch.
    uvec2 grid = (uvec2(textureSize(uDepth, 0)) + kTileSize - 1u) / kTileSize;
    uint  tile = tileIndexOf(uvec2(gl_FragCoord.xy) / kTileSize, grid);

    vec3    worldPos = reconstructWorldPos(vUV, depth);
    Surface s        = loadSurface(vUV, worldPos);

    vec3 Lo    = vec3(0.0);
    uint count = min(tileLightCount.counts[tile], kMaxLightsPerTile);
    for (uint i = 0u; i < count; ++i) {
        PointLight light = pointLights.p[tileLightList.indices[tileListBase(tile) + i]];

        // TODO(you): L, attenuation over light.cull_params.x, accumulateDirect().
    }

    uint areaCount = min(tileAreaLightCount.counts[tile], kMaxLightsPerTile);
    for (uint i = 0u; i < areaCount; ++i) {
        AreaLight light =
            areaLights.p[tileAreaLightList.indices[tileListBase(tile) + i]];
        accumulateAreaLight(Lo, s, worldPos, light);
    }

    outColor = vec4(hdr + Lo, 1.0);
}
