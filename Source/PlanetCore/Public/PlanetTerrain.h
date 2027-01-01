// Procedural terrain height, water and climate for one planet.
//
// Height is a function of a unit direction from the planet centre, so rendering, collision and
// foliage placement all agree without storing a height map. Sea level is height 0.
//
// The land is built in layers, largest first:
//   continents     broad noise with bent coastlines; land rises gently inland, with flat shores
//   mountain belts ridged ranges where a low-frequency mask allows, rough on the crests and
//                  smooth in the valleys
//   hills          rolling ground whose strength itself varies, so there are plains and uplands
//   rivers         from PlanetHydrology: basins with no outlet are levelled into plains, and each
//                  river cuts a channel and a valley down to the sea
//   fine detail    bumps of a few metres and less, added last so river beds stay smooth
//
// Feature sizes are given as wavelengths in metres. Passing minWavelengthM > 0 fades out
// detail finer than that, which lets distant, coarse chunks skip octaves they cannot show.
#pragma once

#include "PlanetHydrology.h"
#include "PlanetDunes.h"
#include "PlanetNature.h"
#include "PlanetBank.h"
#include "PlanetRim.h"
#include "PlanetYards.h"
#include "PlanetStamps.h"
#include <functional>
#include <memory>
#include <vector>

#include "PlanetSizes.h"
#include "PlanetQuadtree.h"
#include "PlanetTypes.h"

namespace planet {

// How far a mesh whose finest wave is minWavelengthM (two of its cells) can carry the bed and the water of a river: all of it where
// a cell is narrower than half the river, nothing from one and a half times that on (riverCarried).
// How much of it the picture draws. (All of it before the mesh lets go: its water sinks out of sight with the first twentieth, and a river with neither was a dry bed.)
inline double riverPainted(double halfWidthM, double minWavelengthM) { return 1.0 - smoothstep(0.978, 1.0, riverCarried(halfWidthM, minWavelengthM)); }

// Kinds of trees stand together: across a stand some hundred metres wide only a narrow band of them is drawn from (standDrawAt), and some bands
// are of young or small ones. hides: by kind (leaves, needles, dry country) and band, beside a full-grown tree.
struct StandCover { static constexpr int kKinds = 3, kBands = 64; float hides[kKinds][kBands] = {}; float mean[kKinds] = {}; };

enum class EPlanetTerrainKind : uint8_t {
    Earthlike = 0,
    Moon = 1,
    Volcanic = 2,
    IceMoon = 3,
    Desert = 4,
    Alpine = 5,
    Ocean = 6,
    Toxic = 7,
};

struct TerrainParams {
    uint32_t seed = 1;
    double radiusM = kArdenRadiusM;
    EPlanetTerrainKind terrainKind = EPlanetTerrainKind::Earthlike;

    // Continents and oceans.
    double continentWavelengthM = 800000.0;
    double seaBias = 0.05;      // > 0 gives more land, < 0 more ocean
    double landScaleM = 520.0;  // inland plateau height
    double oceanScaleM = 3000.0;

    // Mountain ranges (ridged), gated by a low-frequency mask so they form belts.
    double mountainMaskWavelengthM = 300000.0;
    double mountainWavelengthM = 26000.0;
    double mountainAmplitudeM = 4200.0;
    // Gullies cut into mountain flanks: the first size of channel pattern, its depth as a share
    // of the mountain's height, and how many halvings of that follow. A depth of 0 turns them off.
    double gullyWavelengthM = 3600.0;
    double gullyDepth = 0.075;
    int gullyOctaves = 6;
    double gullyCrowding = 1.5;      // channels per pattern cell on the steepest ground
    double gullyGentleSlope = 0.10;  // the rise over run at which half that many form
    double gullyGain = 0.5;         // each finer size of channel is this deep, relative to the last

    // Hills: between the two amplitudes depending on how rough the region is.
    double hillWavelengthM = 5200.0;
    double hillAmplitudeMinM = 50.0;
    double hillAmplitudeMaxM = 320.0;
    double roughnessWavelengthM = 70000.0;

    double moundWavelengthM = 620.0;
    double moundAmplitudeM = 22.0;
    double detailWavelengthM = 38.0;
    double detailAmplitudeM = 2.2;
    double microWavelengthM = 4.5;
    double microAmplitudeM = 0.16;

    // Archetype terrain shaping features (0 disables each term for backwards compatibility).
    double duneAmplitudeM = 0.0;        // wind-aligned anisotropic dune ridges (Desert)
    double duneWavelengthM = 260.0;
    double mesaStrength = 0.0;          // 0..1 terraced sandstone plateaus/buttes (Desert, Volcanic, Toxic)
    double mesaStepM = 95.0;
    double canyonDepthM = 0.0;          // eroded dry canyons, volcanic fissures, or glacial/ice crevasses
    double canyonWavelengthM = 18000.0;
    double fractureAmplitudeM = 0.0;    // tectonic ice ridges and double-lipped fractures (IceMoon)
    double fractureWavelengthM = 7500.0;
    double calderaDepthM = 0.0;         // volcanic caldera basins and raised rims (Volcanic)
    double calderaWavelengthM = 16000.0;
    double spireAmplitudeM = 0.0;       // stark jagged spires (Toxic)
    double spireWavelengthM = 2200.0;

    // Meso-scale dramatic valley-and-ridge framing, stratified cliff escarpments, coastal cliffs & rilles.
    double mesoRidgeWavelengthM = 0.0;  // closer sharp ridge belts (3.5..9 km) framing open valleys
    double mesoRidgeAmplitudeM = 0.0;   // vertical rise of meso-ridges above adjacent valley floors
    double escarpmentStrength = 0.0;    // 0..1 stratified rocky cliff benches & steep flanks
    double escarpmentStepM = 115.0;     // vertical spacing of geological rock strata steps
    double coastalCliffStrength = 0.0;  // 0..1 headland sea cliffs vs sheltered sandy bay beaches
    double rilleDepthM = 0.0;           // sinuous lunar rilles / volcanic lava channels
    double rilleWavelengthM = 8500.0;

    // Rivers. Off gives the bare land, which is also much quicker to set up.
    bool rivers = true;
    double riverCellM = 2000.0; // size of the cells the drainage is worked out on
    // Only round the settlements of a world that has grown (TerrainModel::carried): the baked country brings its own.
    bool riversOnlyWhereBuilt = false;
    double finestTileM = 19.0;        // about how wide the finest tile of the ground is, 32 squares across: what is drawn at one's feet and what stands on it

    // Climate. The rotation axis is +Z.
    double equatorTempC = 30.0;
    double poleTempC = -15.0;
    double lapseRateCPerKm = 6.5;
    double moistureBias = 0.0; // added to baseline moisture before saturation

    // An airless, cratered world. A density above 0 cuts craters of several sizes into the
    // ground (the biggest of the given radius, each smaller size a third of the last), from 0
    // (none) to 1 (as many as there is room for).
    double craterDensity = 0.0;
    double craterLargestM = 20000.0;
    int craterSizes = 5;
    // Added to every height. A world with no sea has its lowest ground lifted clear of the
    // datum (height 0), below which this model takes ground to be under the sea.
    double baseLiftM = 0.0;

    // Whether anything grows and any water stands: false for a bare world.
    bool living = true;

    // Optional real-Lidar spherical terrain stamps (read-only shared bank; nullptr = procedural only).
    std::shared_ptr<const StampBank> stampBank;
    StampPlacementParams stampParams;
    bool enableLidarStamps = true;
    bool regionalRelief = true;
};

// Surveyed before changing watershed generation. This is the reference for the
// flight system, initial approach, Valehaven and Port Meridian. Other seeds,
// unstamped worlds and custom radii continue to choose a valley procedurally.
constexpr Vec3d kArdenValley(0.878127888489217, 0.07035735322302682, -0.4732243171107328);
constexpr double kCatchmentRadiusM = 11500.;
constexpr double kCatchmentBlendM = 13100.;
inline bool isArdenSurvey(const TerrainParams& p) {
    return p.terrainKind == EPlanetTerrainKind::Earthlike && p.seed == 42 && (p.radiusM == 640000. || p.radiusM == kArdenRadiusM);
}

// Sensible defaults for a green, Earth-like planet of the given radius.
PLANET_API TerrainParams makeEarthlikeParams(double radiusM, uint32_t seed);

// An airless moon of the given radius: all land, no sea and no rivers, rolling highlands and
// flat plains, cratered all over.
PLANET_API TerrainParams makeMoonParams(double radiusM, uint32_t seed);

// A scorched inner volcanic world: dark basalt plateaus, caldera ridges, lava fissures/basins
// near low elevation, and crisp local volcanic rock relief.
PLANET_API TerrainParams makeCinderParams(double radiusM, uint32_t seed);

// A tectonic ice moon: double-lipped fracture ridges, deep crevasses, craters and crisp icy micro-relief.
PLANET_API TerrainParams makeIceMoonParams(double radiusM, uint32_t seed);

// An arid desert world: wind-aligned dune ridges, terraced red sandstone mesas/buttes, eroded canyons,
// and fine sand ripples.
PLANET_API TerrainParams makeDesertParams(double radiusM, uint32_t seed);

// A dramatic cold alpine world: razor-backed snow-capped ranges, deep glacial fjords and valleys,
// and cool climate dominated by conifers and snow.
PLANET_API TerrainParams makeAlpineParams(double radiusM, uint32_t seed);

// An oceanic archipelago world: deep oceans, volcanic island chains and wide shallow coastal shelves.
PLANET_API TerrainParams makeOceanParams(double radiusM, uint32_t seed);

// A hostile sulfur/toxic world: cratered sulfur basins, terraced acid flats, and stark jagged spires.
PLANET_API TerrainParams makeToxicParams(double radiusM, uint32_t seed);

// The radius a world had when its places were built, and the world as it was then. One that has not grown is
// as it was.
PLANET_API double builtRadiusM(const TerrainParams& p);
PLANET_API TerrainParams asBuilt(const TerrainParams& now);

struct TerrainSample {
    double heightM = 0.0;
    double landness = 0.0; // 0 open ocean .. 1 well inland
    double mountain = 0.0; // 0 none .. 1 full-height range
    // Surface of the water standing or running here (sea or river), above sea level, or
    // kNoWaterM. The point is under water when heightM is below it. Beside a river this is the
    // river's level even where the bank is dry, so a water surface built from it stays flat
    // across the channel.
    double waterHeightM = kNoWaterM;
    double riverDistanceM = 1.0e9; // to the nearest river's bank; 0 in the river
    // Open country only: the nearest river's middle and half width, also where it is too narrow to be shaped.
    double riverMiddleM = 1.0e9, riverHalfM = 0.0, riverPlainHalfM = 0.0; // (plain: without its small wideness and narrowness, by which mesh and picture share the water)
    double riverBar = 0.0; // 0..1: the inside of a river's loop, where it lays down its sand
    double bankShare = 0.0; // 0..1: the laid bank under a city's quay walls (PlanetBank.h); 0 everywhere else
    // How far the nearest bank is, also where the river's own ground has ended (riverDistanceM stops there at once).
    double bankM() const { return riverHalfM > 0.0 && riverMiddleM - riverHalfM < riverDistanceM ? (riverMiddleM > riverHalfM ? riverMiddleM - riverHalfM : 0.0) : riverDistanceM; }

    // Real-Lidar geomorphological erosion masks [0..1] (all 0 when no stamp bank is active).
    float flowMask = 0.0f;    // hydraulic flow accumulation / moist creek & gully beds
    float talusMask = 0.0f;   // talus scree / alluvial soil deposition aprons
    float wearMask = 0.0f;    // convex exposed bedrock / wind-scoured ridges
    float strataMask = 0.0f;  // geological rock bedding bands on steep cliffs
    float stampWeight = 0.0f; // net Lidar stamp blend weight at this point

    bool underWater() const { return heightM < waterHeightM; }
};

struct Climate {
    double temperatureC = 0.0;
    double moisture = 0.0; // 0 arid .. 1 wet
};

enum class EPlanetBiome : uint8_t {
    Ocean = 0,
    CoastalBeach = 1,
    CoastalCliff = 2,
    GrasslandValley = 3,
    TemperateForest = 4,
    BorealForest = 5,
    SavannaSteppe = 6,
    RockyHighland = 7,
    AlpineTundra = 8,
    SnowPeak = 9,
    FreshwaterShore = 10,
    DesertDunes = 11,
    DesertMesa = 12,
    VolcanicBasalt = 13,
    GlacialIce = 14,
    ToxicFlats = 15,
};

struct BiomeSample {
    EPlanetBiome primary = EPlanetBiome::GrasslandValley;
    double meadow = 0.0;       // 0..1 open rolling grassland valley / meadow province
    double woodland = 0.0;     // 0..1 cohesive temperate/boreal forest province
    double highlandRock = 0.0; // 0..1 mountain massif / rocky escarpment prominence
    double coastalCliff = 0.0; // 0..1 sheer sea cliff vs sheltered sandy beach
    double aridity = 0.0;      // 0..1 upland steppe / parched turf bias
};

enum class ESiteGradeMode : uint8_t {
    LegacyFlatDisc = 0,
    PerFootprintMicroGrade = 1,
    TerracedCityField = 2,
};

// What single landforms make a place of (PlanetLandforms.inl), each 0..1.
struct Landform {
    double flanked = 0.0, calmSlope = 0.0; // in: see TerrainModel::Land, and how steep the ground is as a whole
    double lava = 0.0, fresh = 0.0; // a lava sheet, and how young it (or the cone) is
    double hue = 0.0;               // how young its colour is, the border between ages drawn wide (NatureParams::lavaTone)
    double pocket = 0.5;            // on a lava sheet: 0 on the backs of its humps and slabs .. 1 in the cracks and hollows between them, where dust and water gather
    double cone = 0.0;
    double crater = 0.0;            // ground thrown out by a young crater
    double yardang = 0.0, tor = 0.0;
    double mesa = 0.0;              // on what is left of an old tableland, its wall and the upper rubble (NatureParams::outliers)
    double cinders = 0.0;           // of the cone's share, what is still loose and bare: scrub climbs old cones from the foot
    double wash = 0.0;              // the bed of a dry storm track across a plain
    double mound = 0.0;             // small heaps of blown sand and soil that dry scrub has caught about its feet
    double rise = 0.0;              // on a plain: -1 a hollow between its swells .. 1 on top of one
    // On level country (NatureParams::plains), for its colour and its plants: a line that rain runs along down the fall and the sand in the middle of
    // it; -1 stony backs .. 1 clay; a pan of dried mud, and the ring about it.
    double swale = 0.0, bed = 0.0, soil = 0.0, pan = 0.0, rim = 0.0;
    double brook = 0.0, cut = 0.0;  // beside a small stream's bed (drawsAt), and in the bed between its banks
    double scar = 0.0;              // turf broken to bare soil: at the edges of flanks, on mole heaps and trodden steps
    double hump = 0.0;              // how far up one of the great humps of a meadow (bumpsAt; about 0.6 on their crest)
    double iron = 0.0; // -1 lime and pale silt .. 1 rust
    double canyon = 0.0, floor = 0.0; // within a great canyon's rim, and on its flat floor
    double aside = 0.0;             // how much of the sand that belongs here is kept off by lava and cones: it thins out toward them
};

class PLANET_API TerrainModel {
public:
    using ESiteGradeMode = planet::ESiteGradeMode;

    // The runtime may schedule the independent terrain samples on its
    // worker pool. The supplied executor must visit each batch exactly
    // once and join them all before returning. Flow routing stays serial.
    using SurveyBatches = void (*)(int, const std::function<void(int)>&);
    explicit TerrainModel(const TerrainParams& inParams, SurveyBatches survey = nullptr);

    const TerrainParams& params() const { return Params; }
    double radiusM() const { return Params.radiusM; }
    double openWaterAt(const Vec3d& dir) const; // how much of the sea's swell comes in here: 1 on an open coast, 0 in an inlet with land all round
    double shelterAt(const Vec3d& dir) const; // how far a shore is closed in by land, 0 to 1
    const Hydrology& hydrology() const { return Water; }

    // Where a place found on the world before it grew stands now: as many metres from the middle of its group of
    // settlements, whose ground came along with it. The same direction where the world has not grown.
    Vec3d carried(const Vec3d& builtDir) const;
    // Those groups: the older ground is whole within nearM of the middle and gone beyond farM.
    struct ChartArea { Vec3d dir; double nearM, farM; };
    std::vector<ChartArea> chartAreas() const;
    // What runs or lies here, whichever land it belongs to.
    RiverSample riverAt(const Vec3d& unitDir, Vec3d* driftMps = nullptr, Vec3d* surfaceNormal = nullptr) const;
    LakeSample lakeAt(const Vec3d& unitDir) const;
    bool hasWaterways(const Vec3d& unitDir) const;

    // Lays the baked country (PlanetNature.h) over the planet, everywhere but round the sites added
    // so far, whose ground stays exactly as it is. Like adding a site: before others start asking.
    // (rivers: laid ahead of time by layRivers, on any thread; without them, or if they are another world's, they are laid here, which takes seconds.)
    void setNature(std::shared_ptr<const NatureMap> map, const NatureParams& params, std::shared_ptr<const Hydrology> rivers = nullptr);
    static std::shared_ptr<const Hydrology> layRivers(const NatureMap& map, double radiusM, uint32_t seed, bool priorRivers, double loops = 0.0);
    // What the trees that are really planted hide of the ground, stand by stand (PlanetSurface.h). Set by whoever knows their meshes, before others
    // start asking; without it every tree counts as a full-grown one.
    std::shared_ptr<const StandCover> standCover;
    bool paintedAges = false; // the ground's vertices carry the age of the wood on them, for the crowns painted there (-ClosedWoods)
    // How far a point belongs to that country: 0 near sites and without a map .. 1.
    double wildAt(const Vec3d& unitDir) const;
    // The same for what grows there and how the ground is painted: with NatureParams::lifeToTowns it goes on over the older land. The shape of the land asks wildAt.
    double lifeAt(const Vec3d& unitDir) const;
    // Hills on the older land round settlements (NatureParams::nearHills): exactly 0 at everything built and at the water.
    double nearHillsAt(const Vec3d& unitDir, const TerrainSample& older) const;
    // Gullies, crags, joints and hummocks on that older land (NatureParams::nearRelief), laid on `ground` with its marks: exactly 0 at everything built and at the water.
    void nearReliefAt(const Vec3d& unitDir, double minWavelengthM, bool evenGullies, TerrainSample& ground) const;
    Vec3d nearRiseAt(const Vec3d& unitDir) const; // which way the older land rises, over some two hundred metres, and how steeply
    double hillWoodAt(const Vec3d& unitDir, double& ragged) const; // the share of wood that the carved hills ask for; ragged: 1 where copses have torn edges, 0 on built land and without the hills
    double carvedAt(const Vec3d& unitDir) const; // metres the carved hills add here, before they give way to water and to what is built
    void hillGround(const Vec3d& unitDir, float& heightM, float& waterM, float& homeM, float& bankM, float& room) const; // for Tools/terrain/carve_start_hills.cpp
    double nearHillsRoom(const Vec3d& unitDir) const; // 0 by the sea and up a mountain, seen broadly
    double flowAt(const Vec3d& unitDir, const TerrainSample& sample) const; // water that gathers there, by the land that really lies there
    // Round its own ground a settlement keeps the wood away: 0 within a strip of 25 to 60 metres, by its size, 1 from twice that on.
    double woodsClearOfTownAt(const Vec3d& unitDir) const;
    // Chance of a single tree or a hedge in the open fields round an outpost (NatureParams::townFields); 0 anywhere else.
    double fieldTreesAt(const Vec3d& unitDir) const;
    NatureMap::Crest crestAt(const Vec3d& unitDir) const; // the edge of the ridge at a place (measuring only)
    NatureSample natureAt(const Vec3d& unitDir, double minWavelengthM = 0.0) const;
    const NatureMap* natureMap() const; // null without a baked country
    bool lacksDunes() const; // its country asks for the simulated dunes, and their file was not there
    DuneLie dunesLieAt(const Vec3d& unitDir, double sandM, double minWavelengthM) const; // (nothing where dunes are not of the simulated kind)
    // How much of what may grow at a place of the desert finds hold there: 1 firm ground .. 0 moving sand (NatureParams::duneLife). In a sand sea the plants keep to its hollows, where
    // the slopes round them shed what rain falls, in companies with bare sand between.
    double duneRoomAt(const Vec3d& unitDir, double sandM, double slopeDeg) const;
    // A small wood on an open plain, at the place of its neighbourhood where water gathers and drawn out along it: 0 .. 1 in its heart (NatureParams::groves).
    double groveAt(const Vec3d& unitDir) const;
    double woodedAt(const Vec3d& unitDir, const NatureSample& map) const; // 0..1: trees stand here, by their greater shapes (the ground's own guess)
    Landform landformAt(const Vec3d& unitDir, double minWavelengthM = 0.0) const;
    // The river here, whichever land it belongs to, with its current (m/s) and the slope of its surface.
    RiverSample currentAt(const Vec3d& unitDir, Vec3d& driftMps, Vec3d& surfaceNormal) const;
    const NatureParams* nature() const;
    uint64_t landSerial() const; // a number of its own for every land that was ever laid, for what remembers answers about it; 0 without one

    TerrainSample sampleAt(const Vec3d& unitDir, double minWavelengthM = 0.0) const;
    double heightAt(const Vec3d& unitDir, double minWavelengthM = 0.0) const;
    // The same for a mesh and its picture. (With NatureParams::wholeBluffs a coarse one keeps high ground that sampleAt leaves out at long waves. Rivers, plants and camps were laid by what
    // sampleAt says there, so that must not change.)
    TerrainSample sampleDrawn(const Vec3d& unitDir, double minWavelengthM) const;
    double heightDrawn(const Vec3d& unitDir, double minWavelengthM) const { return sampleDrawn(unitDir, minWavelengthM).heightM; }

    // How much of a planned river is really there: 1 on open land, falling to 0 inside
    // mountain belts, where rivers are not cut (they rise in the foothills).
    double riverPresenceAt(const Vec3d& unitDir) const;

    // Planet-local position of the terrain surface along unitDir.
    Vec3d surfacePoint(const Vec3d& unitDir, double minWavelengthM = 0.0) const;

    // Steepness in degrees, measured over stepM of ground distance.
    double slopeDegAt(const Vec3d& unitDir, double stepM = 2.0) const;

    Climate climateAt(const Vec3d& unitDir, double heightM) const;
    double temperatureAt(const Vec3d& unitDir, double heightM) const; // its first half alone

    // Coherent multi-scale regional biome & geological province query (fast, consistent across
    // ground shading, foliage scatter, and detail textures even when sample.mountain is omitted).
    BiomeSample biomeAt(const Vec3d& unitDir, double heightM, double slopeDeg, double mountainHint = -1.0) const;
    // Use a climate already sampled at this exact direction and height.
    BiomeSample biomeAt(const Vec3d& unitDir, double heightM, double slopeDeg, double mountainHint,
                        const Climate& climate) const;

    // 0 in sheltered sandy bays .. 1 on exposed headlands and mountain sea cliffs.
    double coastalCliffMaskAt(const Vec3d& unitDir, double mountainHint = 0.0) const;

    // 0 in rocky mesa/canyon provinces .. 1 in sweeping erg sand-dune seas (Desert worlds).
    double duneProvinceAt(const Vec3d& unitDir) const;

    // A site: ground made level for something built on it. Within radiusM of the point the
    // ground is a plane (as near as a ball allows) at the height the land had at its middle,
    // easing back into the natural lie of the land over blendM more; nothing grows on it.
    // Sites must be added before anything else starts asking the model questions (it is
    // read from many threads, and this is the one thing that changes it).
    // One oriented footprint patch for PerFootprintMicroGrade sites: grades terrain locally around
    // a single building, landing pad, or courtyard OBB in the site's (east, north) tangent plane
    // while leaving surrounding natural dunes, hills, and slopes untouched.
    struct SitePadPatch {
        double centerEastM = 0.0;
        double centerNorthM = 0.0;
        double halfX = 8.0;
        double halfY = 8.0;
        double cosYaw = 1.0;
        double sinYaw = 0.0;
        double floorRelM = 0.0;
        double blendM = 12.0;
        bool bInteriorCutGuard = true;
    };

    // Multi-elevation heightfield grid for ESiteGradeMode::TerracedCityField cities.
    // Heights are stored in site-local meters on a regular (east, north) tangent grid:
    //   east  = originEastM  + col * gridResM   (col in [0..gridW-1])
    //   north = originNorthM + row * gridResM   (row in [0..gridH-1])
    // Bilinearly interpolated inside the grid and blended smoothly into natural planetary terrain
    // across blendM outside the city footprint mask.
    struct SiteTerraceField {
        int32_t gridW = 0;
        int32_t gridH = 0;
        double originEastM = 0.0;
        double originNorthM = 0.0;
        double gridResM = 20.0;
        double innerRadiusM = 500.0;
        double blendM = 320.0;
        double datumZM = 0.0;
        std::vector<float> heightsM;   // gridW * gridH site-local terrain heights (m)
        std::vector<uint8_t> weights;  // optional gridW * gridH blend weights [0..255]; empty => radial falloff
        std::shared_ptr<const YardGrading> yards;
        std::shared_ptr<const RimStrip> rim; // the land along its outermost floors
        std::shared_ptr<const BankStrip> bank; // the river bank under its quay walls
    };

    struct Site {
        Vec3d dir;
        Vec3d east;
        Vec3d north;
        double radiusM = 100.0;
        double blendM = 150.0;
        double heightM = 0.0;
        // Optional open-pit excavation bowl (square Chebyshev funnel in site East/North tangent axes).
        double pitOuterHalfM = 0.0;
        double pitInnerHalfM = 0.0;
        double pitDepthM = 0.0;
        ESiteGradeMode gradeMode = ESiteGradeMode::LegacyFlatDisc;
        std::vector<SitePadPatch> padPatches;
        SiteTerraceField terraceField;
        double terraceMaxReachM = 0.0;
    };
    const Site& addSite(const Vec3d& unitDir, double radiusM, double blendM,
                        double pitOuterHalfM = 0.0, double pitInnerHalfM = 0.0, double pitDepthM = 0.0);
    const Site& addMicroGradedSite(const Vec3d& unitDir, const Vec3d& unitNorth, double outerBoundRadiusM,
                                   const std::vector<SitePadPatch>& patches);
    const Site& addTerracedCitySite(const Vec3d& unitDir, const Vec3d& unitNorth,
                                    const SiteTerraceField& field,
                                    const std::vector<SitePadPatch>& padPatches = {});
    static bool sampleTerraceFieldAt(const SiteTerraceField& field, double eastM, double northM,
                                     double& outHeightM, double& outMaskWeight);
    const std::vector<Site>& sites() const { return Sites; }
    // Where the ground of a terraced city falls steeply into the sea: for LodParams::quays.
    const SteepShores& steepShores() const { return Quays; }
    // How much of a point is a site: 1 on the level part, falling to 0 across its margin.
    double siteAt(const Vec3d& unitDir) const;
    // Broader earthworks footprint mask (1 across the level compound, fading smoothly down the cut-and-fill embankment).
    double siteBlendAt(const Vec3d& unitDir) const;
    // Organic non-circular site compound mask (warped by multi-octave directional noise so treelines & gravel aprons
    // never form a sterile circular ring around settlements).
    double organicSiteAt(const Vec3d& unitDir, double innerFrac = 0.66, double outerFrac = 1.06) const;

    // Conservative bounds on heightAt(), for culling and bounding volumes.
    double minHeightM() const { return MinHeightM; }
    double maxHeightM() const { return MaxHeightM; }

    // True when a Lidar stamp bank is loaded on this terrain and both per-planet and global toggles allow it.
    bool hasActiveStamps() const {
        return Params.enableLidarStamps && Params.stampBank && Params.stampBank->isLoaded() && isLidarStampsEnabled();
    }

private:
    struct Land {
        double heightM = 0.0;
        double landness = 0.0;
        double mountain = 0.0;
        double range = 0.0; // 0 outside mountain belts .. 1 deep inside one; smooth, unlike mountain
        double roughness = 0.0;
        double within6 = -1.0; // how rugged the map is over 6 km, where it was asked
        double sheer = 0.0;   // walls of the high country, kept from that
        double flanked = 0.0; // hill country whose slopes rise from its valleys' beds
        double strand = 0.0; // ground that the tide has smoothed
        float flowMask = 0.0f;
        float talusMask = 0.0f;
        float wearMask = 0.0f;
        float strataMask = 0.0f;
        float stampWeight = 0.0f;
    };

    struct Wild;
    std::shared_ptr<const Wild> Nature;
    Land wildLandAt(const Vec3d& unitDir, double minWavelengthM, NatureSample& map, Vec3d& bent, bool evenGullies = false, bool evenCrests = false) const;
    TerrainSample sampleWild(const Vec3d& unitDir, double minWavelengthM, bool evenGullies = false, bool evenCrests = false) const;
    // Low ground at the open sea, given a beach; `slope` is the broad ground's rise over run there, `quiet` what is left of the fine relief.
    double shoreForm(const Vec3d& unitDir, double heightM, double slope, double open, double minWavelengthM, double& quiet) const;
    double canyonRegion(const Vec3d& dir, const NatureSample& m) const;
    double landformsAt(const Vec3d& unitDir, const NatureSample& map, double minWavelengthM, Landform& what) const;
    // groundM: the same point in metres, as the land it stands on reads its noise.
    void gradeSites(const Vec3d& unitDir, const Vec3d& groundM, double& heightM, double& siteKeep, bool& inPit, double& bankShare) const;
    TerrainSample sampleWhole(const Vec3d& unitDir, double minWavelengthM, bool drawn) const;
    TerrainSample sampleBuilt(const Vec3d& unitDir, double minWavelengthM, bool drawn = false) const;
    // The land of this globe before any country was baked, with the sites of `graded` levelled into it at `gradeDir`.
    TerrainSample sampleOlder(const Vec3d& unitDir, double minWavelengthM, const TerrainModel& graded, const Vec3d& gradeDir, bool drawn = false) const;
    static TerrainSample passOver(const TerrainSample& from, TerrainSample to, double share, bool sea);

    struct Charts;
    std::shared_ptr<const Charts> Built;
    void drawCharts(SurveyBatches survey);
    // How far a point belongs to the older globe (0 .. 1), and which point of that one it is.
    double chartAt(const Vec3d& unitDir, Vec3d& then) const;
    double chartNoise(const Vec3d& unitDir, const Vec3d& then, double share, double wavelengthM, uint32_t seed) const;

    // The land before rivers and fine detail.
    Land landAt(const Vec3d& unitDir, double minWavelengthM, bool wholeBluffs = false) const;
    // Metres that gullies take off a mountain flank here (never negative).
    double gulliesAt(const Vec3d& unitDir, double relief, double mountain, double minWavelengthM) const;

    TerrainParams Params;
    Hydrology Water;
    std::vector<Site> Sites;
    SteepShores Quays;
    void markSteepShores();
    double MinHeightM = 0.0;
    double MaxHeightM = 0.0;
};

} // namespace planet
