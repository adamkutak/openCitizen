#pragma once

#include "PlanetScatter.h"

#include <memory>
#include <string_view>
#include <vector>

// Woods of the open country as natural communities. What grows follows warmth, damp and rock; neighbours share an age, as
// after a storm or a fire; old stands open into gaps with young growth; and a tree under a bigger crown mostly dies.
// (Plants competing for a field of neighbourhood: Deussen et al. 1998, Berger & Hildenbrandt 2000; here in one pass from the
// tallest down, which gives the same answer whichever tile asks.)
namespace planet {

enum class Wood : uint8_t { Spruce, Oak, Hornbeam, Hazel, Juniper, Beech, Count }; // (without meshes of its own a beech is drawn as a hornbeam)

struct WoodHabit {
    double tallestM;     // on the best ground
    double crownShare;   // radius of the crown to height, grown among others
    double shade;        // 0..1 how well the young bear the shade of others
};

PLANET_API const WoodHabit& habitOf(Wood wood);

// How old the wood is at a place, 0 thicket .. 1 old stand; and the share of the trees that a gap in an old stand is short of, with what that is on average for its age.
PLANET_API double standAgeAt(const TerrainModel& terrain, const Vec3d& unitDir);
struct StandGap { double here = 0.0, usual = 0.0; };
// The share of the ground that the crowns planted here hide, seen from above: from the chance of a tree, the climate, the age of the stand and its glades. By the numbers of scatterGroves, without
// a tree being set. fineM: noise finer than that is not asked for, its mean counts.
PLANET_API double plantedRoofAt(const TerrainModel& terrain, const Vec3d& unitDir, double cover, double temperatureC, double moisture, double slopeDeg, double bankM, double needles, double fineM);

PLANET_API StandGap standGapAt(const TerrainModel& terrain, const Vec3d& unitDir, double age);

struct StandTree {
    ScatterInstance at;      // scale is 1: the height says how big it is
    Wood wood = Wood::Spruce;
    float heightM = 10.0f;
    float age = 0.5f;        // 0 seedling .. 1 veteran
    float crownM = 2.0f;     // radius: grown in company it is narrow and high, a veteran that once stood free spreads wide and low
    bool dead = false;       // without leaves, still standing
    bool fallen = false;     // and this one lies, from its foot towards fallTo
    Vec3f fallTo;
};

// Thickness of the trunk at breast height, in metres.
inline double stemM(const StandTree& tree) {
    constexpr double toHeight[] = {0.0165, 0.027, 0.027, 0.020, 0.050, 0.022};
    return toHeight[static_cast<int>(tree.wood) < 6 ? static_cast<int>(tree.wood) : 5] * static_cast<double>(tree.heightM) * (static_cast<double>(tree.crownM) > 0.33 * static_cast<double>(tree.heightM) && tree.wood != Wood::Juniper && tree.wood != Wood::Hazel ? 1.35 : 1.0);
}

// How well each kind does here, before chance; and how high its trees get, as a share of the tallest.
struct Habitat { double fit[static_cast<int>(Wood::Count)] = {}; double vigour = 1.0; };
PLANET_API Habitat habitatAt(double temperatureC, double moisture, double slopeDeg, double bankM);

// A tree's lot hangs on the size of the node that is asked for it: whoever wants to know the trees that really stand asks nodes of this edge.
constexpr double kStandNodeM = 200.0;

// The trees of one scatter node that stand in the open country (TerrainModel::wildAt), the same every time.
// What the ground offers is the dearer half of the work, and neighbours read each other's edge: a caller that wants all nodes of a block
// (those `shift` levels below it) judges it once and hands it on. The trees are the same either way.
struct StandSites;
// every: 2 asks the land at every second point of the net and reads the rest in between, for a third of the work. Nearly all trees are the same then, some at a wood's edge are not: for woods
// seen from half a mile and more, which are made anew before one comes near.
PLANET_API std::shared_ptr<const StandSites> standSites(const TerrainModel& terrain, const NodeId& block, int shift, int every = 1);
// (byNet: the same trees, their feet read from the net the place was judged on instead of asking the land once for every tree. Seen from half a mile that is the ground; near water and for
// trunks that lie the land itself is asked. Two thirds of the work of a dense wood falls away.)
PLANET_API void scatterStands(const TerrainModel& terrain, const NodeId& node, std::vector<StandTree>& out, const StandSites* sites = nullptr, bool byNet = false);

// The same woods from afar: squares of merged crowns (Tools/planet/make_far_woods.py) instead of single trees, `pieces` to an edge of the block, each
// judged at points + 1 places a side. Closed, open and empty squares are drawn so that together they cover as much ground as the trees do.
struct WoodClump {
    Vec3d position;
    Vec3f up, ahead;      // ahead: the way its +X points, downhill where the ground slopes
    uint8_t wood = 0;     // 0 leaves, 1 mixed, 2 needles
    uint8_t slope = 0;    // steps of 10 degrees
    uint8_t variant = 0;  // a lot, 0..255
    bool closed = false;
    float cover = 0.0f;   // the chance of a tree here, by which all this was drawn
};
PLANET_API void scatterWoodClumps(const TerrainModel& terrain, const NodeId& block, int pieces, int points, std::vector<WoodClump>& out);

// The same wood as patches of about forty metres, for places too far away to plant tree by tree: what the patch there ought to look like.
struct GrovePlace {
    Vec3d position;           // its middle on the ground, planet-relative
    Vec3f up, ahead;          // square on the land there; ahead along the patch's own edge
    float roof = 0.0f;        // share of the ground under crowns
    float tallM = 0.0f;       // height of the crowns, by the room they take
    float share[5] = {};      // spruce, oak, hornbeam and beech, hazel, juniper: of the roof
    float wide = 1.0f;        // the patch is so much longer than on the level
    uint32_t lot = 0;
};
PLANET_API void scatterGroves(const TerrainModel& terrain, const NodeId& block, int pieces, std::vector<GrovePlace>& out);

// Whether a tree of the older kind at this place gives way to the stands. Both sides draw the same lot.
PLANET_API bool standsRule(const TerrainModel& terrain, const Vec3d& unitDir);

// Which of the kinds a mesh name stands for (sm_tree_norway_spruce_01_a), or Count.
inline Wood woodForMesh(std::string_view name) {
    const auto has = [name](std::string_view part) { return name.find(part) != std::string_view::npos; };
    return has("spruce") ? Wood::Spruce : has("oak") ? Wood::Oak : has("hornbeam") ? Wood::Hornbeam : has("hazel") ? Wood::Hazel
         : has("juniper") ? Wood::Juniper : has("beech") ? Wood::Beech : Wood::Count;
}

} // namespace planet
