#version 450

// tile-cull: one thread group per screen tile. Tests every punctual light
// against the tile's frustum and appends the ones that can contribute to the
// tile's list, which lighting-points (pbr_point_lights.frag) then consumes.
// Skeleton only -- the frustum / sphere test is yours (see the TODOs).

layout(local_size_x = 64) in;

#include "common/camera.glsl"      // set 0 b0: proj, for the tile frustum
#include "common/light.glsl"       // set 0 b1 lights.pointCount, b6 pointLights
#include "culling/tile_common.glsl"

// set 1, private to this pass.
layout(set = 1, binding = 0, std430) readonly buffer TileDepthBounds { vec2 bounds[]; } tileDepthBounds;
layout(set = 1, binding = 1, std430) buffer TileLightCount { uint counts[]; } tileLightCount;
layout(set = 1, binding = 2, std430) buffer TileLightList  { uint indices[]; } tileLightList;

void main() {
    uint tile  = tileIndexOf(gl_WorkGroupID.xy, gl_NumWorkGroups.xy);
    uint count = uint(max(lights.pointCount, 0));

    // The loop shape only: 64 threads stride over the light list.
    for (uint i = gl_LocalInvocationIndex; i < count; i += gl_WorkGroupSize.x) {
        PointLight light = pointLights.p[i];

        // TODO(you): does the sphere (position_radius.xyz, cull_params.x) of
        //   this light intersect the tile frustum (bounds[tile] + camera.proj)?
        //   If so, append `i` to this tile's list. The list is fixed-size:
        //   kMaxLightsPerTile slots per tile, starting at tileListBase(tile).
        //   A per-tile counter in shared memory keeps the appends apart.
    }

    // TODO(you): store the real number of lights in the list, clamped to
    //   kMaxLightsPerTile.
    if (gl_LocalInvocationIndex == 0u) {
        tileLightCount.counts[tile] = 0u;
    }
}
