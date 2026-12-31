// Placeholder look for early previews: a ground colour from height, steepness and climate, and
// a helper that finds a forested spot to point a camera at.
//
// This is stand-in art. It exists so the terrain can be judged before real materials and
// vegetation are in; nothing in the finished game should depend on it.
#pragma once

#include "PlanetScatter.h"
#include "PlanetTerrain.h"
#include "PlanetTypes.h"

namespace planet {

// Display (sRGB) colour, each channel 0..1. Heights at or below zero are coloured as water.
PLANET_API Vec3d previewSurfaceColor(const TerrainModel& terrain, const Vec3d& unitDir, double heightM,
                                     double slopeDeg);

// How much of each ground type covers a point, 0..1 each. Grass is whatever is left over, so the
// four weights never sum to more than 1. Used to blend ground textures and to tint distant forest.
struct GroundMix {
    double forestFloor = 0.0;
    double rock = 0.0;
    double sand = 0.0;
    double snow = 0.0;
    double dryness = 0.0; // 0 lush .. 1 parched, for tinting the grass
    double forest = 0.0;  // tree cover, 0..1
};

// fineM: how far apart the asker's points lie, where that is wide (0: exact). The plains' drainage is a net worked out tile by tile: a patch
// of 60 km that asked for its finest lines at every vertex had to lay a new tile each time, two seconds for one patch.
PLANET_API GroundMix groundMixAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample,
                                 double slopeDeg, double fineM = 0.0);
// Its forest alone, the same number at about half the cost: for the ground whose own pictures say everything else.
PLANET_API double forestShareAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample,
                                double slopeDeg, double fineM = 0.0);

// Detail maps carry rock under the snow and snow coverage (dryness on bare
// worlds). Leave the stored rock premultiplied, as in GroundMix. Forest
// cover is purely a vertex channel and cannot influence these outputs.
struct GroundDetail {
    double rock;
    double snow;
    double dryness;
};
PLANET_API GroundDetail groundDetailAt(const TerrainModel& terrain, const Vec3d& unitDir,
                                        const TerrainSample& sample, double slopeDeg, double shade = 0.0, double fineM = 0.0); // (see wildSnow)

// A good place to start: temperate lowland with woods and open ground mixed, a river a short
// walk away and hills about, away from the poles. Falls back to +X if none is found.
PLANET_API Vec3d findScenicSite(const TerrainModel& terrain);

} // namespace planet
