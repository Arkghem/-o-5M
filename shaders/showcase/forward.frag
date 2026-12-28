#version 450
#define O5M_LTC_SET 3

// Showcase Forward+ opaque fragment shader: shades each pixel straight from
// the material table + textures, consuming the tile light / area light lists
// built by the culling compute passes (set 3 b4..b7) and the LTC LUTs (b8/b9).
// Lighting matches the deferred pipeline: sun (shadowed) + split-sum IBL +
// emissive + the same point / area light accumulation functions.
//
// set 0: frame globals (camera b0, lights b1, shadow b2, IBL b3..b5)
// set 1: material params UBO     set 2: material textures
// set 3: b0 depth prepass, b4..b7 tile lists, b8/b9 LTC LUTs

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUV;

layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"
#include "common/light.glsl"
#include "common/math.glsl"
#include "common/model.glsl"
#include "common/material.glsl"
#include "pbr/pbr.glsl"
#include "culling/tile_common.glsl"
#include "showcase/shading_common.glsl"
#include "showcase/material_decode.glsl"
#include "pbr/ltc.glsl"
#include "pbr/area_light.glsl"

layout(set = 3, binding = 0) uniform sampler2D uDepth;
layout(set = 3, binding = 4, std430) readonly buffer TileLightCount { uint counts[]; } tileLightCount;
layout(set = 3, binding = 5, std430) readonly buffer TileLightList  { uint indices[]; } tileLightList;
layout(set = 3, binding = 6, std430) readonly buffer TileAreaLightCount { uint counts[]; } tileAreaLightCount;
layout(set = 3, binding = 7, std430) readonly buffer TileAreaLightList  { uint indices[]; } tileAreaLightList;

void main() {
    uvec2 screenSize = uvec2(textureSize(uDepth, 0));
    float prepassDepth = texture(uDepth, gl_FragCoord.xy / vec2(screenSize)).r;
    if (gl_FragCoord.z > prepassDepth + 1e-6)
        discard;

    vec3 worldPos = vWorldPos;
    vec3 viewDir = normalize(camera.camPos.xyz - worldPos);
    Surface s;
    vec3 emissive;
    if (!decodeShowcaseMaterial(pc.materialIndex, vUV, worldPos, vNormal, viewDir, s, emissive))
        discard;

    vec3 Lo = emissive;

    vec3 toSun = -normalize(lights.sun.direct.xyz);
    if (dot(s.normal, toSun) > 0.0) {
        float shadow = shadowFactor(worldPos, s.normal, toSun);
        accumulateDirect(Lo, s, toSun,
                         lights.sun.color_intensity.rgb * lights.sun.color_intensity.a * shadow);
    }

    Lo += evaluateIBL(s);

    uvec2 grid = (screenSize + kTileSize - 1u) / kTileSize;
    uint tile = tileIndexOf(uvec2(gl_FragCoord.xy) / kTileSize, grid);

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

    outColor = vec4(Lo, 1.0);
}
