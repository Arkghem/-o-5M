#version 450

// Placeholder debug-view shader of O5MPresentation, written against its
// contract (O5MPresentation.h):
//   set 0  frame globals (common/camera.glsl)
//   set 1  b0 uAlbedo, b1 uNormal, b2 uMaterial, b3 uEmissive (sampler2D)
//          b4 tileLightCount, b5 tileLightList,
//          b6 tileAreaLightCount, b7 tileAreaLightList (the tile strategy's
//          list bindings, same numbers as lighting-points)
//          b8 uDepth (depth-only view of the depth / stencil target)
//   push constant { uint mode; } = O5MDebugView: 1 depth, 2 normal, 3 albedo,
//          4 material, 5 emissive, 6 lights per tile.
// A renderer without a G-buffer (Forward+) binds another of its views in
// b0..b3; those modes are never selected for it. The output goes to the
// backbuffer as is (sRGB), no tonemap. Replace with fullscreen/pbr_debug.frag
// and add whatever views you need (the enum in Renderer/O5MDebugView.h).

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"
#include "common/math.glsl"
#include "culling/tile_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uMaterial;
layout(set = 1, binding = 3) uniform sampler2D uEmissive;
layout(set = 1, binding = 4, std430) readonly buffer TileLightCount { uint counts[]; } tileLightCount;
layout(set = 1, binding = 6, std430) readonly buffer TileAreaLightCount { uint counts[]; } tileAreaLightCount;
layout(set = 1, binding = 8) uniform sampler2D uDepth;

layout(push_constant) uniform Push {
    uint mode;
} pc;

const uint kModeDepth = 1u;
const uint kModeNormal = 2u;
const uint kModeAlbedo = 3u;
const uint kModeMaterial = 4u;
const uint kModeEmissive = 5u;
const uint kModeTileLights = 6u;

void main() {
    if (pc.mode == kModeDepth) {
        // Distance along the view axis, 0 (near) white .. 50 units black.
        float z = linearizeDepth(texture(uDepth, vUV).r, camera.params.z, camera.params.w);
        outColor = vec4(vec3(1.0 - clamp(z / 50.0, 0.0, 1.0)), 1.0);
    } else if (pc.mode == kModeNormal) {
        // Stored [0, 1]; shown as is: +Z lavender, +X red-ish, +Y green-ish.
        outColor = vec4(texture(uNormal, vUV).rgb, 1.0);
    } else if (pc.mode == kModeAlbedo) {
        outColor = vec4(texture(uAlbedo, vUV).rgb, 1.0);
    } else if (pc.mode == kModeMaterial) {
        // (metallic, roughness, ao) straight from the channel.
        outColor = vec4(texture(uMaterial, vUV).rgb, 1.0);
    } else if (pc.mode == kModeEmissive) {
        outColor = vec4(texture(uEmissive, vUV).rgb, 1.0);
    } else if (pc.mode == kModeTileLights) {
        // Everything the culling kept for this pixel's tile, punctual +
        // area, over kMaxLightsPerTile: blue (empty) -> red (full).
        uvec2 screenSize = uvec2(textureSize(uDepth, 0));
        uvec2 grid = (screenSize + kTileSize - 1u) / kTileSize;
        uint tile = tileIndexOf(uvec2(gl_FragCoord.xy) / kTileSize, grid);
        uint lights = min(tileLightCount.counts[tile] + tileAreaLightCount.counts[tile],
                          kMaxLightsPerTile);
        float heat = float(lights) / float(kMaxLightsPerTile);
        outColor = vec4(heat, heat * 0.25, 1.0 - heat, 1.0);
    } else {
        outColor = vec4(1.0, 0.0, 1.0, 1.0);   // unknown mode
    }
}
