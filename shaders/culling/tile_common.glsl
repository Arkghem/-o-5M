#ifndef O5M_TILE_COMMON_GLSL
#define O5M_TILE_COMMON_GLSL

// Shared by tile_depth.glsl (compute), tile_light_cull.glsl (compute) and
// pbr_point_lights.frag (fragment). The producer and the consumer of the tile
// lists must map a pixel to the same tile, so the mapping lives here only.

// Keep in sync with kTileSize / kMaxLightsPerTile in apps/pbr_verify.cpp.
const uint kTileSize         = 16u;
const uint kMaxLightsPerTile = 32u;

// grid = tiles per axis, i.e. what tile-depth and tile-cull were dispatched
// with (gl_NumWorkGroups in compute, ceil(screen / kTileSize) in a fragment).
uint tileIndexOf(uvec2 tile, uvec2 grid) {
    return tile.y * grid.x + tile.x;
}

// First list slot of a tile. The list holds light indices into pointLights.p
// and has kMaxLightsPerTile slots per tile.
uint tileListBase(uint tileIndex) {
    return tileIndex * kMaxLightsPerTile;
}

#endif // !O5M_TILE_COMMON_GLSL
