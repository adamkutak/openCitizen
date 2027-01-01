// The colour of natural ground, worked out once for every distance.
//
// What a world looks like from orbit has to be the sum of what lies on it, so one function answers
// for both: rock by its kind and its layers, gravel and silt where water left them, sand, soil and
// plants by rain and warmth. Patches of the planet store it as a picture of their own fineness; the
// ground material shades far ground from it and draws near ground towards it.
#pragma once

#include <cstdint>
#include <vector>

#include "PlanetQuadtree.h"
#include "PlanetTerrain.h"
#include "PlanetTypes.h"

namespace planet {

struct SurfaceColour {
    Vec3d albedo;      // linear, as seen from straight above, snow left out
    Vec3d ground;      // the same without the trees: what a walker under them stands on
    double canopy = 0; // how much of the ground the trees hide from above
    double tone = 0;   // 0 conifers .. 0.5 broadleaf .. 1 rain forest
    double rock = 0, stones = 0, sand = 0, plants = 0; // shares of the ground; what is left over is bare soil
    double share = 0;  // 0: built country, shaped by the older rules .. 1: open country
};

// fineM: the smallest thing the asker can show, as for the terrain's minWavelengthM.
PLANET_API SurfaceColour surfaceColourAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample,
                                         double slopeDeg, double fineM);

// Where the wind of a place mostly blows to, along the ground: with the weather's own mean wind, wandering over tens of kilometres.
// How near the heart of a field of stones a place of the open desert is: below .4 none, from .7 the thick of it. Gravel, stones
// and boulders all ask this, so that they lie together.
PLANET_API double stoneHerdAt(const Vec3d& positionM, uint32_t seed);

PLANET_API Vec3d prevailingWind(const Vec3d& unitDir, double radiusM, uint32_t seed);

// What grows in the open country where no tree shades it, as shares of the ground; the rest is bare. One answer for the
// colour from the air and for the plants that a walker meets.
struct Flora {
    double turf = 0, straw = 0, heath = 0, bracken = 0, sedge = 0, scrub = 0; // short grass, tall dry grass, dwarf shrubs, fern, rushes and wet grass, grey bushes of dry country
    double scuff = 0;  // soil laid bare inside them
    double grass() const { return turf + straw + 0.75 * sedge + 0.30 * heath + 0.18 * bracken; }
    double tall() const { return straw + sedge; }
    double rise = 0.0; // -1 where water stands between the swells and old beds of a plain .. 1 on their dry backs
};
// How much of a lava sheet has caught soil enough for roots, 0..1 of the rock's own share: its cracks and hollows, where it is neither dry nor frozen.
// How steep the ground is on each of four equal shares of a texel fineM wide that shows the slope seen (rise over run), in land this rugged. A narrow texel knows its slope and parts it a little; from a
// kilometre on it knows nothing, and the land's own ruggedness says it all. (Fitted on 60,000 places of Arden at eight widths; the same for hills and for torn country.)
PLANET_API void slopesInside(double seen, double rugged, double fineM, double (&slope)[4]);
PLANET_API double lavaSoil(const TerrainModel& terrain, const Landform& form, const Climate& climate);
PLANET_API Flora wildFlora(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg,
                           const Climate& climate, double flow, double fineM);

// The trees from above, by their tone (above) and by how open the stand is, 0..1.
// How much of a texel wideM across a river covers, at its true width; nought in the sea, and where running water is ice.
PLANET_API double riverShare(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample, double wideM);
// Which band of kinds a stand draws its trees from, 0..1.
PLANET_API double standDrawAt(const TerrainModel& terrain, const Vec3d& unitDir);
// How much more or less a wood hides here than one of full-grown trees; from afar, where a stand is less than a texel, their mean.
PLANET_API double standCoverAt(const TerrainModel& terrain, const Vec3d& unitDir, double warmC, double moisture, double fineM);
PLANET_API double standRoof(const TerrainModel& terrain, const Vec3d& unitDir, double warmC, double moisture, double cover);
PLANET_API double canopyToneAt(const TerrainModel& terrain, const Vec3d& unitDir, double heightM, double fineM = 0.0);
PLANET_API Vec3d canopyColour(double tone, double stand);
// How much of what one sees is crowns, over a wood of this cover (0..1): the trees really planted, 52 a hectare where it is closed, each
// hiding some 90 square metres from above with its shadow, and more the flatter one looks (aslant: metres across for each metre down).
// Used for colour from the air and, in the same words, by country_ground.hlsl.
PLANET_API double woodRoof(double cover, double aslant);
// How far the wood of a place is one of needles, 0..1: by its warmth, and in patches of 300 to 900 m, so that kinds stand together. The planting asks
// the same as the colour seen from afar.
// What the lie of the land does to its woods (NatureParams::woodCountry; nought without): how much of them stands open, 0..1, and by how much conifers prevail, -1..1.
struct WoodCountry { double open = 0.0, needles = 0.0; };
PLANET_API WoodCountry woodCountryAt(const TerrainModel& terrain, const Vec3d& unitDir, double fineM = 0.0);
PLANET_API double needleShare(const TerrainModel& terrain, const Vec3d& unitDir, double warmC, double fineM = 0.0);
// The floor under trees: fern, bilberry and moss over most of the ground's own colour. beds: -.5 .. .5, where they stand thinner or thicker.
PLANET_API Vec3d woodFloor(const Vec3d& ground, double trees, double beds);

// A picture of one patch's ground: first and last texels lie on its edges, so neighbours agree there.
struct ChunkCountry {
    int size = 0;                // 0: this world has no such picture
    std::vector<uint8_t> colour; // square roots of the ground's colour, then the canopy's share
    std::vector<uint8_t> layers; // rock, stones, sand, plants
};
struct ChunkMesh;
struct ChunkDetail;
PLANET_API void buildChunkCountry(const TerrainModel& terrain, const NodeId& node, int size, ChunkCountry& out, const ChunkMesh* drawn = nullptr, // (drawn: see buildChunkDetail)
                                  const ChunkDetail* known = nullptr); // (known: this patch's finer picture, if it kept its ground)

} // namespace planet
