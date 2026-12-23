#ifndef O5M_TILE_COMMON_GLSL
#define O5M_TILE_COMMON_GLSL

const uint kTileSize         = 16u;
const uint kMaxLightsPerTile = 32u;

uint tileIndexOf(uvec2 tile, uvec2 grid) {
    return tile.y * grid.x + tile.x;
}

uint tileListBase(uint tileIndex) {
    return tileIndex * kMaxLightsPerTile;
}

#endif // !O5M_TILE_COMMON_GLSL
