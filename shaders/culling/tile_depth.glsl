#version 450

// tile-depth: one 16x16 thread group per screen tile. Reduces the tile's
// depth to a (min, max) pair for tile_light_cull.glsl.
// Skeleton only -- the reduction is yours (see the TODO).

layout(local_size_x = 16, local_size_y = 16) in;

#include "common/camera.glsl"      // set 0 b0: near / far for linearizeDepth
#include "common/math.glsl"
#include "culling/tile_common.glsl"

// set 1, private to this pass.
layout(set = 1, binding = 0) uniform sampler2D uDepth;
layout(set = 1, binding = 1, std430) buffer TileDepthBounds { vec2 bounds[]; } tileDepthBounds;

void main() {
    uvec2 pixel      = gl_GlobalInvocationID.xy;
    uvec2 screenSize = uvec2(textureSize(uDepth, 0));
    uint  tile       = tileIndexOf(gl_WorkGroupID.xy, gl_NumWorkGroups.xy);

    // Edge tiles have threads outside the screen. They must stay out of the
    // reduction: their fake 1.0 would push the tile's max to the far plane and
    // make its culling needlessly loose.
    bool onScreen = pixel.x < screenSize.x && pixel.y < screenSize.y;

    float depth = onScreen ? texelFetch(uDepth, ivec2(pixel), 0).r : 1.0;

    // TODO(you): reduce `depth` over the on-screen threads of this group
    //   (shared memory + barriers) and store the LINEAR view-space depth:
    //       tileDepthBounds.bounds[tile] = vec2(minDepth, maxDepth);
    if (gl_LocalInvocationIndex == 0u) {
        tileDepthBounds.bounds[tile] = vec2(0.0);
    }
}
