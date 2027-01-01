#pragma once

#include "PlanetScatter.h"

#include <vector>

// What grows and lies on dry stony ground, by the group, as in Namaqualand: a nurse shrub or a small tree, seedlings and low cushions in its lee where the
// soil it has caught stays moist, the wood it has shed, stones caught against its stems; and bare ground to the next. Every member is one scan at about its
// own size, so no leaf is ever drawn out. The groups stand close in the lines a storm fills, thinly on stony plains, not at all on moving sand.
namespace planet {

enum class DesertLayer : uint8_t { Tree, Shrub, Low, Dead, Boulder, Stone, Count }; // by how far off each is still seen, and what one can walk into (Boulder)

struct DesertLayerHabit {
    const char* layer; // name of its layer in the game
    double nodeEdgeM, rangeM;
};
inline constexpr uint32_t kDesertLayer = 130u; // the first layer number
PLANET_API const DesertLayerHabit& habitOf(DesertLayer layer);

struct DesertPiece {
    const char* mesh; // /Game/Planet/Desert/SM_<mesh>
    DesertLayer layer;
    float highM, wideM; // of the scan, from the ground up
};
PLANET_API const std::vector<DesertPiece>& desertPieces();
// The pieces of one layer in the order of its variants.
PLANET_API std::vector<int> desertPiecesOf(DesertLayer layer);

struct DesertGround {
    double open = 0.0;   // 0: moving sand, built land, water, bare cliffs
    double run = 0.0;    // a line that a storm fills
    double stony = 0.0;  // firm ground with stones at the surface
    double slope = 0.0;  // metres a metre
};
PLANET_API DesertGround desertGroundAt(const TerrainModel& terrain, const Vec3d& unitDir);

// Every member of the groups whose nurse stands in the node; a member may stand a few metres outside. scale 1 is the scan's own size, variant its place in
// desertPiecesOf(layer), up leans with the ground for what lies on it.
PLANET_API void scatterDesertGrowth(const TerrainModel& terrain, const NodeId& node, DesertLayer layer, std::vector<ScatterInstance>& out);

} // namespace planet
