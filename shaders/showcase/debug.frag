#version 450

// Showcase debug view shader. Contract of O5MPresentation's debug pass:
//   set 0: frame globals (camera: near/far)
//   set 1: b0 albedo, b1 normal, b2 material, b3 emissive,
//          b4 tileLightCount, b6 tileAreaLightCount, b8 depth
//   push { uint mode; } = O5MDebugView
// Showcase G-buffer encoding: normal is 16F xyz*0.5+0.5, material is 16F
// (metallic, roughness, ao, 0).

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
        float z = linearizeDepth(texture(uDepth, vUV).r, camera.params.z, camera.params.w);
        float t = 1.0 - clamp(z / 45.0, 0.0, 1.0);
        outColor = vec4(vec3(pow(t, 1.6)), 1.0);
    } else if (pc.mode == kModeNormal) {
        outColor = vec4(texture(uNormal, vUV).rgb, 1.0);
    } else if (pc.mode == kModeAlbedo) {
        outColor = vec4(texture(uAlbedo, vUV).rgb, 1.0);
    } else if (pc.mode == kModeMaterial) {
        // metallic (R), roughness (G), ambient occlusion (B)
        vec3 mra = texture(uMaterial, vUV).rgb;
        outColor = vec4(mra, 1.0);
    } else if (pc.mode == kModeEmissive) {
        vec3 e = texture(uEmissive, vUV).rgb;
        outColor = vec4(1.0 - exp(-e), 1.0);
    } else if (pc.mode == kModeTileLights) {
        uvec2 screenSize = uvec2(textureSize(uDepth, 0));
        uvec2 grid = (screenSize + kTileSize - 1u) / kTileSize;
        uvec2 pixel = uvec2(gl_FragCoord.xy);
        uint tile = tileIndexOf(pixel / kTileSize, grid);
        uint lights = tileLightCount.counts[tile] + tileAreaLightCount.counts[tile];
        float heat = clamp(float(lights) / float(kMaxLightsPerTile), 0.0, 1.0);
        vec3 cold = vec3(0.015, 0.055, 0.32);
        vec3 mid = vec3(0.95, 0.55, 0.04);
        vec3 hot = vec3(1.0, 0.08, 0.02);
        vec3 color = heat < 0.5 ? mix(cold, mid, heat * 2.0) : mix(mid, hot, heat * 2.0 - 1.0);
        // Subtle tile grid so individual 16x16 tiles are readable.
        if ((pixel.x % kTileSize) == 0u || (pixel.y % kTileSize) == 0u)
            color *= 0.55;
        outColor = vec4(color, 1.0);
    } else {
        outColor = vec4(1.0, 0.0, 1.0, 1.0);
    }
}
