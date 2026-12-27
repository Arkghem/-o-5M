#ifndef O5M_DEBUG_VIEW_H
#define O5M_DEBUG_VIEW_H

#include <cstdint>
#include <optional>
#include <string_view>

// The debug views O5MPresentation can show instead of the tonemapped frame.
// The values are the push constant (`uint mode`) of the debug shader; the
// shader switches on them, so the order is part of the contract.
enum class O5MDebugView : uint32_t {
    Off = 0,
    Depth = 1,
    Normal = 2,
    Albedo = 3,
    Material = 4,
    Emissive = 5,
    TileLights = 6,   // lights per tile as a heat map (tileLightCount / tileAreaLightCount)
};

// "off" / "depth" / "normal" / "albedo" / "material" / "emissive" / "tile-lights"
[[nodiscard]] std::string_view O5MDebugViewName(O5MDebugView view);
// Case-insensitive; '-' and '_' are the same. nullopt for an unknown name.
[[nodiscard]] std::optional<O5MDebugView> O5MDebugViewFromName(std::string_view name);

#endif // !O5M_DEBUG_VIEW_H
