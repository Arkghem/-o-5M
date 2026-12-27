#version 450

layout(local_size_x = 64) in;

#include "common/camera.glsl"      // set 0 b0: proj, for the tile frustum
#include "common/light.glsl"       // set 0 b1 counts, b6 pointLights, b7 areaLights
#include "culling/tile_common.glsl"

// set 1, private to this pass.
layout(set = 1, binding = 0, std430) readonly buffer TileDepthBounds { vec2 bounds[]; } tileDepthBounds;
layout(set = 1, binding = 1, std430) buffer TileLightCount { uint counts[]; } tileLightCount;
layout(set = 1, binding = 2, std430) buffer TileLightList  { uint indices[]; } tileLightList;
layout(set = 1, binding = 3) uniform sampler2D uDepth; // screen size only
layout(set = 1, binding = 4, std430) buffer TileAreaLightCount { uint counts[]; } tileAreaLightCount;
layout(set = 1, binding = 5, std430) buffer TileAreaLightList  { uint indices[]; } tileAreaLightList;

shared uint sPointLightCount;
shared uint sAreaLightCount;

vec4 projRow(int index) {
    return vec4(camera.proj[0][index], camera.proj[1][index],
                camera.proj[2][index], camera.proj[3][index]);
}

void main() {
    uint tile  = tileIndexOf(gl_WorkGroupID.xy, gl_NumWorkGroups.xy);
    uint pointCount = uint(max(lights.pointCount, 0));
    uint areaCount = uint(max(lights.areaCount, 0));

    if (gl_LocalInvocationIndex == 0u) {
        sPointLightCount = 0u;
        sAreaLightCount = 0u;
    }

    vec2 bounds = tileDepthBounds.bounds[tile];
    float minDepth = bounds.x;
    float maxDepth = max(bounds.y, minDepth + 1e-3);

    uvec2 screenSize = uvec2(textureSize(uDepth, 0));
    vec2 tileMinPx = vec2(gl_WorkGroupID.xy * kTileSize);
    vec2 tileMaxPx = min(tileMinPx + vec2(kTileSize), vec2(screenSize));
    vec2 ndcMin = tileMinPx / vec2(screenSize) * 2.0 - 1.0;
    vec2 ndcMax = tileMaxPx / vec2(screenSize) * 2.0 - 1.0;

    vec4 r0 = projRow(0);
    vec4 r1 = projRow(1);
    vec4 r3 = projRow(3);

    vec4 planes[6] = {
        r0 - ndcMin.x * r3,
        ndcMax.x * r3 - r0,
        r1 - ndcMin.y * r3,
        ndcMax.y * r3 - r1,
        vec4(0.0, 0.0, -1.0, -minDepth), // -z >= minDepth
        vec4(0.0, 0.0,  1.0,  maxDepth), // z + maxDepth >= 0
    };

    mat4 viewT = transpose(camera.view);
    for (int p = 0; p < 6; ++p) {
        planes[p] = viewT * planes[p];
        planes[p] /= length(planes[p].xyz);
    }

    barrier();

    for (uint i = gl_LocalInvocationIndex; i < pointCount; i += gl_WorkGroupSize.x) {
        PointLight light = pointLights.p[i];
        vec3 center = light.position_radius.xyz;
        float radius = light.cull_params.x;

        bool intersects = true;
        for (int p = 0; p < 6; ++p) {
            if (dot(planes[p].xyz, center) + planes[p].w < -radius) {
                intersects = false;
                break;
            }
        }

        if (intersects) {
            uint slot = atomicAdd(sPointLightCount, 1u);
            if (slot < kMaxLightsPerTile) {
                tileLightList.indices[tileListBase(tile) + slot] = i;
            }
        }
    }

    for (uint i = gl_LocalInvocationIndex; i < areaCount; i += gl_WorkGroupSize.x) {
        AreaLight light = areaLights.p[i];
        vec3 center = light.position_radius.xyz;
        // A conservative sphere around the rectangle; the shader falls back to
        // the half-extent sum if the host left radius unset.
        float radius = light.position_radius.w;
        if (radius <= 0.0) {
            radius = length(light.half_extent_x.xyz) +
                     length(light.half_extent_y.xyz);
        }

        bool intersects = true;
        for (int p = 0; p < 6; ++p) {
            if (dot(planes[p].xyz, center) + planes[p].w < -radius) {
                intersects = false;
                break;
            }
        }

        if (intersects) {
            uint slot = atomicAdd(sAreaLightCount, 1u);
            if (slot < kMaxLightsPerTile) {
                tileAreaLightList.indices[tileListBase(tile) + slot] = i;
            }
        }
    }

    barrier();

    if (gl_LocalInvocationIndex == 0u) {
        tileLightCount.counts[tile] = min(sPointLightCount, kMaxLightsPerTile);
        tileAreaLightCount.counts[tile] = min(sAreaLightCount, kMaxLightsPerTile);
    }
}
