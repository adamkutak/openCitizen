// Rivers and lakes for one planet.
//
// Water has to run downhill all the way to the sea, which no formula evaluated at a single
// point can promise. So the planet's broad shape is sampled once onto a coarse grid over the
// six cube faces (cells a couple of kilometres across) and the drainage is worked out there:
//
//   1. Flood inward from the ocean, always expanding from the lowest shore reached so far.
//      Every land cell learns which neighbour it drains to. Hollows with no way out are
//      levelled up to their lowest rim: on real land water and silt do the same, and such
//      basins end up as plains. (Lakes are not made yet; every basin drains.)
//   2. Rain falls on every cell and is passed down the drainage tree. A cell that carries
//      enough of it is river.
//   3. Each river cell is joined to the one it drains into by a segment whose water level
//      falls monotonically toward the sea.
//
// At run time riverAt() answers, for any point, how far it is from the nearest river and what
// that river's width and water level are there, and fillAt() how much the ground there was
// raised to level a basin. The terrain function uses both, so the detailed ground always
// agrees with the coarse network. The query point is bent by noise first, which turns
// straight cell-to-cell segments into winding rivers.
#pragma once

#include <vector>

#include "PlanetTypes.h"

namespace planet {

// Water level reported where there is no water.
constexpr double kNoWaterM = -1.0e9;

struct HydrologyParams {
    double radiusM = 50000.0;
    uint32_t seed = 1;
    int cellsPerFace = 64;
    // Drainage (square kilometres of well-watered land) at which a river is full size for its
    // head; streams begin at 40% of this and grow from nothing.
    double riverHeadKm2 = 110.0;
    double headWidthM = 7.0; // width of a river at exactly riverHeadKm2

    // Bend long, shallow drainage routes between foothills. A surveyed
    // catchment can retain its existing reaches (zero direction = none).
    bool meanders = false;
    Vec3d surveyedCatchment;
    double preserveM = 0.;
    double blendM = 0.;

    // Above 0: the rivers of a baked map with cells this wide, bent exactly as the map is.
    bool squareCourse = false; // baked rivers with the corners their map gave them
    double naturalCellM = 0.;
    double loops = 0.;         // 0..1: how far baked rivers swing from side to side where the land lets them (needs rounded courses)
};

// One stretch of a baked river, ends as unit directions.
struct RiverReach {
    float a[3], b[3];
    float waterA, waterB, halfWidthA, halfWidthB;
};

// The wander through which a baked map and its rivers are read, so that neither shows its grid.
PLANET_API Vec3d natureBend(const Vec3d& unitDir, double radiusM, double cellM, uint32_t seed, double minWavelengthM = 0.0);

// What the place itself says of gorges, asked before the rivers are.
// How much of a river a mesh can hold whose finest wave is this long: 1 all of it .. 0 none, and the ground's picture draws it.
PLANET_API double riverCarried(double halfWidthM, double minWavelengthM);

struct GorgeSite {
    double waveM = 0.0;   // the finest wave of the mesh that asks
    double cut = 0.0;   // 0..1
    double liftM = 0.0; // how deep they are here beyond what the river's own size makes them
    double swayM = 0.0, jointsM = 0.0; // of the wall, to and fro
    double groundM = 0.0; // the land before any of this
    double floors = 0.0;  // 0..1: rivers lie in broad floors
    double broad = 1.0, fanM = 0.0, stepM = 0.0, wall = 0.0; // how broad they are here; a fan before a side valley, an older floor along the foot
};

struct RiverSample {
    bool found = false;       // false: no river within reach of this point
    double distanceM = 0.0;   // to the river's centre line
    double halfWidthM = 0.0;
    double widen = 1.0;       // baked rivers run wider and narrower by turns: this times halfWidthM is what is drawn  // of the water
    double waterHeightM = 0.0; // of the river's surface, above sea level
    double depthM = 0.0;      // of the channel at its middle
    double inner = 0.0;       // on the inside of a loop, where sand is laid down, up to 1; outside, where the bank is eaten, down to -1
    double corridorM = 0.0;   // distance out to which the river shapes the land
    // Of every river near, not the nearest alone, so that nothing built on them has a step where one river's ground meets another's:
    double benchAt = 1.0e9;    // how many steps of the plain up from the water (terraces)
    double benchShare = 0.0;   // 0..1 how much of them shows here
    double rimM = -1.0e9;      // the old floor a gorge is sawn into
    double slot = 1.0;         // 0 in the gorge's bottom .. 1 on its rim
    double gorge = 0.0;        // 0..1 how much of a gorge this is
    // The river to cut into a mesh too coarse for brooks: the nearest it can hold. (A brook that is only painted there must not end the broad river's cut.)
    double cutDistanceM = 1.0e30, cutHalfM = 0.0, cutWaterM = 0.0;
    double room = 1.0;        // clear, where nothing was found: the nearest water may be a brook that no longer reaches while a broad river beyond it still does
    double clear = 1.0;       // 0 at the bank of any river near .. 1 where the last of them no longer reaches: room for hills (baked rivers)
    double floorM = -1.0e9;   // of the valley round this and every other river near: no land beside one lies lower (baked rivers)
    double bankM = -1.0e9;    // only its bank, as steep as gravel stands: what a river may raise where the land lies far below it
    double openM = 0.0;       // what goes of the land beside a river, so that it has a floor as broad as it is big, and a foot of the slope behind (0 or less; baked rivers)
    double layM = 0.0;        // and how much the floor may raise beyond that, less and less toward the end of the river's reach
};

// The true free surface is level. Its signed reach is independent of
// the buried water table used for soil moisture beyond the shore.
struct LakeSample {
    double levelM = kNoWaterM;
    double insideM = kNoWaterM;
    double groundWaterM = kNoWaterM;
};

class PLANET_API Hydrology {
public:
    // Lays out the grid. After this cellCount(), cellCenter() and cellIndex() work, which is
    // what the caller needs to sample the heights that build() takes.
    void configure(const HydrologyParams& params);

    // heightsM and rain hold one value per cell, in cellIndex() order: the broad height of the
    // land (negative under the sea) and the rainfall there (0 arid .. 1 wet).
    void build(const std::vector<float>& heightsM, const std::vector<float>& rain);

    // Rivers worked out beforehand, in place of build().
    void restore(const std::vector<RiverReach>& reaches);

    bool laidFor(double radiusM, uint32_t seed, bool square, double loops) const { return Params.radiusM == radiusM && Params.seed == seed && Params.squareCourse == square && Params.loops == loops; }
    bool isBuilt() const { return !FillM.empty() || !Segments.empty(); }
    int cellsPerFace() const { return Params.cellsPerFace; }
    int cellCount() const { return 6 * Params.cellsPerFace * Params.cellsPerFace; }
    double cellSizeM() const { return CellSizeM; }

    // The direction at the middle of a cell, for sampling heights to pass to build().
    Vec3d cellCenter(int cell) const;
    int cellIndex(const Vec3d& unitDir) const;

    // The nearest river to a point, if one is within reach of it.
    // Optionally evaluate the surface drift (metres/second) along the
    // meandering channel and the normal to its free surface. Supplying
    // neither skips the additional bend derivatives.
    RiverSample riverAt(const Vec3d& unitDir, Vec3d* driftMps = nullptr, Vec3d* surfaceNormal = nullptr) const;
    // The same with the bend already worked out (baked rivers share the map's).
    RiverSample riverAtBent(const Vec3d& unitDir, const Vec3d& bent, Vec3d* driftMps = nullptr, Vec3d* surfaceNormal = nullptr, const GorgeSite* gorges = nullptr) const;

    // From the nearest bank of any river or lake, withinM at most (less than a cell of this net): smooth from the water outward, where riverAt ends with the river's own ground.
    // Baked rivers: how high ground may lie that rises evenly (metres up for each metre away) from the beds of all rivers near; far above everything where none is. outAwayM: how far the lowest of them is.
    double riseFrom(const Vec3d& bent, double rise, double bluffM, double& outAwayM, double mattersBelowM = 1.0e9) const; // (mattersBelowM: a level above it is not asked for, and may come out too high) // (bluffM: a wall of that height at their edge)
    bool anyListedAt(const Vec3d& bent) const; // is there a river riverAtBent would look at?
    double bankWithinM(const Vec3d& unitDir, double withinM, double* lakeLevelM = nullptr, double groundM = -1.0e9) const; // (groundM: the ground there; well above a lake's level it counts as far from it, in some places)

    // How far the land at a point is raised to level the basin it lies in; 0 on most land.
    double fillAt(const Vec3d& unitDir) const;

    // Elevation of a lake basin. The terrain sampler forms its banks
    // and distinguishes dry slopes from water inside this envelope.
    LakeSample lakeAt(const Vec3d& unitDir) const;
    double lakeWaterAt(const Vec3d& unitDir) const;

    // Counts and the raw network, for tests and tuning.
    int riverSegmentCount() const { return static_cast<int>(Segments.size()); }
    // One stretch of river: water levels at its upstream and downstream ends.
    void riverSegment(int index, double& outWaterUpM, double& outWaterDownM, double& outLengthM) const;
    int filledCellCount() const { return FilledCells; }
    int lakeCellCount() const { return LakeCells; }
    int lakeBasinCount() const { return LakeBasins; }

    // The largest corridor any river has; no point further than this from a river is affected.
    static constexpr double kMaxCorridorM = 1400.0;

private:
    struct Segment {
        Vec3d a; // upstream end, as a point on the sea-level sphere
        Vec3d b; // downstream end
        float waterA = 0.0f;
        float waterB = 0.0f;
        float halfWidthA = 0.0f;
        float halfWidthB = 0.0f;
        int32_t swing = -1; // into Swings
    };
    // A river in flat country does not keep to the middle of its valley: it swings from side to side, some eleven widths from loop to loop. Laid out in
    // pieces that would be millions; so a stretch keeps how far along it is, how far it swings, and how its side leans toward the common normal at the
    // joint with the next (or the line would break there), and its curve is worked out where somebody asks.
    // Inside or outside of a bend: the mean of all the pieces of river near, the nearest by far the most, so that nothing jumps where another becomes the nearest.
    struct Side { double weight = 0.0, inner = 0.0; void add(double d2, double at) { const double q = 1.0 / (d2 + 9.0), q4 = q * q * q * q; weight += q4; inner += q4 * at; } };
    struct Swing { float phaseA = 0.0f, phaseB = 0.0f, ampA = 0.0f, ampB = 0.0f, leanA = 0.0f, leanB = 0.0f; };
    void swingRivers(const std::vector<RiverReach>& reaches, const std::vector<uint64_t>& ends);
    double distanceToCourseM(const Vec3d& p, const Segment& segment, double& outT, Vec3d* outWay = nullptr, Side* side = nullptr) const;
    std::vector<Swing> Swings;

    void binSegments(const std::vector<int>& segmentCell);
    int neighbor(int cell, int di, int dj) const;
    Vec3d bendForRivers(const Vec3d& unitDir) const;

    HydrologyParams Params;
    double CellSizeM = 0.0;
    int FilledCells = 0;
    int LakeCells = 0;
    int LakeBasins = 0;
    std::vector<float> FillM;        // per cell: how far the land is raised to level a basin
    std::vector<uint8_t> FillNear;   // per cell: whether it or any cell next to it is raised
    struct LakeAnchor {
        Vec3d centre, east, north;
        double levelM = 0.;
    };
    std::vector<LakeAnchor> LakeAnchors;
    std::vector<uint32_t> LakeFirst, CellLakes;
    std::vector<Segment> Segments;
    std::vector<uint32_t> CellFirst; // per cell: where its nearby segments start in CellSegments
    std::vector<uint32_t> CellSegments;
};

} // namespace planet
