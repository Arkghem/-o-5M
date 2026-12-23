#version 450

layout(local_size_x = 16, local_size_y = 16) in;

#include "common/camera.glsl"      // set 0 b0: near / far for linearizeDepth
#include "common/math.glsl"
#include "culling/tile_common.glsl"

// set 1, private to this pass.
layout(set = 1, binding = 0) uniform sampler2D uDepth;
layout(set = 1, binding = 1, std430) buffer TileDepthBounds { vec2 bounds[]; } tileDepthBounds;

shared float sMinDepth[kTileSize * kTileSize];
shared float sMaxDepth[kTileSize * kTileSize];

void main() {
    uvec2 pixel      = gl_GlobalInvocationID.xy;
    uvec2 screenSize = uvec2(textureSize(uDepth, 0));
    uint  tile       = tileIndexOf(gl_WorkGroupID.xy, gl_NumWorkGroups.xy);
    uint  local      = gl_LocalInvocationIndex;

    bool onScreen = pixel.x < screenSize.x && pixel.y < screenSize.y;
    float linearDepth = 0.0;
    if (onScreen) {
        float rawDepth = texelFetch(uDepth, ivec2(pixel), 0).r;
        linearDepth = linearizeDepth(rawDepth, camera.params.z, camera.params.w);
    }

    const float kInf = 3.402823466e+38;

    sMinDepth[local] = onScreen ? linearDepth : kInf;
    sMaxDepth[local] = onScreen ? linearDepth : -kInf;
    barrier();

    for (uint stride = (kTileSize * kTileSize) / 2u; stride > 0u; stride >>= 1u) {
        if (local < stride) {
            sMinDepth[local] = min(sMinDepth[local], sMinDepth[local + stride]);
            sMaxDepth[local] = max(sMaxDepth[local], sMaxDepth[local + stride]);
        }
        barrier();
    }

    if (local == 0u) {
        tileDepthBounds.bounds[tile] = vec2(sMinDepth[0], sMaxDepth[0]);
    }
}
