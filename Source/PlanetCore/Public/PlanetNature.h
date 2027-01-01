// The natural country of a planet: continents' ranges, valleys, basins, sand and rain worked out
// once by an erosion simulation (Tools/planet_lab/bake.cpp) and read here as a map.
//
// A formula evaluated at one point cannot know where water has run, so ranges made of noise never
// have valleys that lead anywhere. The bake raises land along the seams between plates, lets rain
// cut it down for a long time and stores what is left: height, how much water passes, loose sand
// and gravel, rain, and kind of rock. At run time the map is read smoothly and everything finer
// than its cells (gullies, ledges, dunes) is added by functions that follow it.
//
// One set of numbers (NatureParams) describes a world, for the bake and for the run time alike.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "PlanetHydrology.h"
#include "PlanetQuadtree.h"
#include "PlanetSizes.h"
#include "PlanetTypes.h"

namespace planet {

struct NatureParams {
    uint32_t seed = 1;
    double radiusM = kArdenRadiusM;
    int cells = 2048;       // along one edge of a cube face
    bool sea = true;        // height 0 is a sea; otherwise water ends in dry basins

    // What raises the land.
    int plates = 14;
    double beltM = 3400.0;       // summits along the seams where plates meet
    double beltWidthM = 62000.0; // from the seam to the foothills
    double riftM = 0.0;          // depth of the troughs where they part
    double swellM = 420.0;       // broad uplands between
    double swellWavelengthM = 420000.0;
    double coastM = 0.0;         // how far the sea's great bays and capes stray from the continents' plain outline
    double baseM = 0.0;          // height of the lowlands of a world with no sea

    // What wears it down.
    double wear = 1.0;           // how old the country looks: 0.5 young and sharp .. 2 worn
    double steepest = 0.62;      // rise over run a slope holds before it slides (at map scale)
    double deposit = 0.55;       // how readily rivers drop what they carry (fans, flat valley floors)

    // Flat-lying rock in layers, which weathers into mesas, benches and canyons.
    double strata = 0.0;         // 0 none .. 1 all of the lowland rock
    double strataStepM = 130.0;
    double strataBroken = 0.0;    // how much single beds run out along a slope, 0 (canyon country) .. 1
    double strataFinest = 2.5;    // steps nearer together than this many of the finest wavelengths of a grid are gone from it (0: drawn all the same, as torn dashes)
    double strataLowOnly = 0.0;   // 1: folded mountains keep no level beds, only the lower country does

    // Wind and rain.
    double rainfall = 1.0;
    double iceAgeC = 0.0;        // how much colder it was when glaciers last filled the valleys (0: never)
    double lakes = 0.0;          // 0 none .. 1 every other main valley holds one
    double riverKm2 = 80.0;      // well-watered land it takes to feed a river that never runs dry
    double brookKm2 = 12.0;      // and to feed the brooks it gathers from the valleys above
    double windTurns = 1.0;      // how strongly winds stray from their latitude's course

    // Sand seas.
    double sand = 0.0;           // 0 none .. 1 every basin full
    double draaWavelengthM = 1700.0; // the great dunes
    double draaM = 95.0;
    double duneWavelengthM = 190.0;  // those that ride on them
    double duneM = 13.0;
    bool tiledDunes = false;         // simulated dune fields (PlanetDunes.h) instead of the two waves above, if their file is there

    // Ground finer than the map.
    double gullyDepth = 0.16;    // of the wavelength, on steep ground
    double gullyWavelengthM = 980.0;
    double crestM = 0.0;         // how far to either side of a mountain's ridge its rounded top is made an edge
    double outcropM = 1.0;       // strength of the surveyed rock relief laid over the slopes
    double rollM = 26.0;         // rolling ground in the lowlands
    double washes = 0.0;         // how deep, in metres, storm water has cut its tracks into open plains
    double greatDunes = 1.0;     // 1: dunes with sharp crests and slip faces (Dunes/crests.pdune), in the basins only: mountainsides keep their rock; 0: the softer ones before them
    double rockWalls = 0.0;      // 1: steep ground is drawn as rock with beds, ledges, blocks and scree of its own (PlanetCliff.h); 0: as the height function has it, with rocks set into it
    double soilHidesStones = 1.0; // 1: on soil and under trees a stone is rare, half sunk, mossy and dark with age; 0: groups of clean ones on every plain
    double stoneHerds = 1.0;     // 1: desert stones lie together, gravel round stones round boulders, with bare lanes between; 0: each size by itself
    double hills = 0.0;          // in how much of the low country hills and low ridges stand (hillsAt); the rest stays plain
    double downs = 0.0;          // 1: those hills are higher, stand in most of the low country, and lie on broad downs four to six kilometres from crest to crest, as in Wales or Tuscany
    double nearHills = 0.0;      // the same hills on the older land that settlements keep round them, from a kilometre beyond the last thing built (nearHillsAt)
    double nearRelief = 0.0;     // 1: gullies, crags, broken rock and hummocks of the open country on that older land too, on the shape it has (nearReliefAt); 0: its slopes are smooth between 5 and 100 m
    double gladeGrass = 1.0;     // 1: grass in the light gaps of a wood, by the trees that stand; 0: by the mean cover of the wood
    double bumps = 0.0;          // 1: swells, hummocks, old channels, windthrow and tussocks by the kind of country (bumpsAt), as lively as surveyed ground; 0: one even waviness on plains
    double turf = 1.0;           // strength of the turf's own relief: hummocks, tussocks, torn edges, worn humps (-TurfRelief=)
    double draws = 0.0;          // small valleys with flanks, floors and old stream beds along the lines in which water gathers (drawsAt), 1: up to 24 m deep; 0: those lines are only coloured
    double hummocks = 0.0;       // swells and mounds of a stride to a hundred metres on the same plains, 1 as in a stony desert

    // What tells one region from another (PlanetLandforms.inl): the share of the world that shows each, 0 none .. 1 all.
    double regionM = 130000.0;
    double craters = 0.0, craterM = 9000.0; // the widest
    double lava = 0.0, cones = 0.0;         // lava fields; how thickly cinder cones stand in them
    double lavaGrowth = 0.0;     // 1: where it rains moss grows over a lava sheet, and heath and sedge fill its cracks and hollows, whatever its age; 0: young lava is bare
    double yardangs = 0.0;       // keels cut by the wind
    double outliers = 0.0;       // rests of an old tableland, flat-topped and in groups, in how much of the country; 0: none
    double tors = 0.0;           // rock piles on worn hilltops
    double riverLoops = 0.0;     // 0..1: how far rivers swing from side to side in flat valleys
    double seatSlabs = 0.0;      // 1: a slab whose cut border would stand clear of the wall is turned and sunk until it does not; 0: only its middle is set in
    double heathTurf = 0.0;      // 1: turf fills the ground that heather and bracken leave open outside the woods; 0: they get a third and a fifth of a meadow's grass, and soil shows
    double freshGrass = 0.0;     // 1: among lush fern and sedge the grass is green, not straw; 0: straw everywhere the tall kinds stand
    double rockTufts = 1.0;      // how much of its grass a steep face of bare rock keeps between its cracks: 1 all, by the slope alone; 0: only the pockets and seams of the rock hold tufts
    double thickTurf = 0.0;      // 1: short tufts stand .85 closer and spread by half, tall ones .35 and a fifth, so that the turf closes; 0: soil shows between them; 2: the lean patches of open turf are filled up too, and tall stands end in a ragged seam
    double evenGullies = 0.0;    // 1: a far tile of open country keeps the mean of the gullies it cannot show; 0: its valleys lie filled, by 8 m on average
    double evenSeabed = 0.0;     // 1: the sea floor below 1.5 m stays within the map's own depths; 0: along steep coasts it falls into a trench up to 25 m deeper
    double midGrid = 0.0;        // 1: a tile of 1.1 to 2.25 km in open country has points 24 m apart, not 48 m as the one twice its size; 0: from six kilometres to three the land gets no finer
    double wholeBorders = 0.0;   // 2: as 1, for small tiles too, and no apron stands out before a wall; 1: the border of a tile up to 6 km in open country lies in the same points for every size, 12 m apart, 3 m at a cliff, for no wall beside a finer tile; 0: straight pieces
    double wallBorders = 0.0;    // 1: tiles over 4.2 km share their borders (wholeBorders) in a country of carved walls too; 0: open joints between them from ten kilometres up
    double wideBorders = 0.0;    // 1: tiles of 12, 25 and 49 km share their borders as well; 0: beside a finer one they stood up to 230 m off, an open joint in the picture from ten kilometres up
    double evenCrests = 0.0;     // over how much of its finest wavelength a far tile rounds a mountain's edge; 0: over 1.5, and beyond some kilometres it has none, so that ridges lie 40 to 100 m too low
    double wholeBluffs = 0.0;    // 1: far tiles keep the high ground behind a sea cliff (72 to 116 m), as near ones do; 0: from ten kilometres off it lies that much too low
    double farShares = 0.0;      // 1: a texel wide enough to hide slopes, streams and tongues of lava shows the mean of what stands in it, not what lies under its middle
    double lavaTone = 0.0;       // 1: young lava dark grey-brown, not black, and no straight border between young and old (colour only, the ground keeps its shape)
    double wovenWoods = 0.0;     // 1: the edge of the woods wanders in every size from a hillside to a whole country, as rain, soil and old fires leave it; 0: only up to four kilometres, so that from orbit woods are spots of one size
    double duneLife = 0.0;       // 1: a dry world's sand is not empty: plants stand on the firm ground between single dunes, and in loose companies in the hollows of a sand sea (duneRoomAt)
    double shoreRocks = 0.0;     // 1: stretches of the sea shore are rocky: boulders and broken stone in companies from the shallows to above the swash, most where the land behind falls steeply
    double groves = 0.0;         // how many of the cells of 1.7 km on open plains have a small wood where their water gathers (TerrainModel::groveAt); none in frost or full desert
    double lifeToTowns = 0.0;    // 1: this country's plants and ground colours grow over the older land as well, up to where a settlement's own ground begins (TerrainModel::lifeAt); 0: only where the land is its own
    double woodCountry = 0.0;    // 1: the lie of the land decides how open a country is and which trees prevail: meadows on the flood plains of its larger rivers, heath on high backs, conifers on sour rock; 0: one wood, with clearings, from coast to coast
    double trueWoods = 0.0;      // 1: a wood near by is painted as closed as the trees planted there close it, stand by stand: young poles, glades and thin edges are open in the paint too (plantedRoofAt)
    double trueRoof = 0.0;       // 1: a wood is painted no closer than the trees planted there close it: thin where dry or cold country bears junipers and stunted oaks (standRoof)
    double flanks = 0.0;         // 1: hill country is made of its valleys: every slope rises from the bed below it and meets the next one in a ridge, rivers lie on broad floors; high mountains, plains, coasts and approved places keep their shape
    double townWoods = 0.0;      // on the older land round the settlements (needs lifeToTowns): how much of the wood that a dry climate takes there is kept, on hills and along rivers, never on the plain by the sea; 0: none
    double townFields = 0.0;     // metres of open fields and meadows round an outpost, with groves in them, before its woods begin (needs lifeToTowns); 0: the woods stand right behind the last house
    double tallMeadow = 0.0;     // share of tall grass in a middling meadow, in stands of 5 to 40 m with short flowery turf between them; 0: by the plant community alone
    double fullFloor = 0.0;      // 1: herbs, moss and fallen leaves fill the wood's floor between the clumps too; 0: bare brown soil shows there
    double oldWoods = 0.0;       // 1: closed old stands of beech with a few wide veterans, dead and fallen trees in the gaps; 0: one storey of like trees
    double greenLedges = 0.0;    // 1: heath and moss on the ledges of steep rock where it rains
    double gorgeLedges = 0.0;    // 1: a spur cut by a river's bend lies back by ledges above the slot's wall; 0: sheer to its top
    double levelPans = 0.0;      // 1: white clay and bare floor between dunes only where the land under them is level; 0: on its slopes too
    double snowfields = 0.0;     // 1: snow lies in the gullies and thins out over ribs and steep rock (wildSnow); 0: its edge follows a noise
    double woodEdges = 0.0;      // 1: single trees, thickets and young growth before the edge of a wood and beside outcrops
    double outcrops = 0.0;       // in how much of the country hard beds break through the ground, whole families along one band (outcropBandAt, scatterFieldRocks)
    bool evenSites = true;       // as many outcrops to a square kilometre whatever the size of the world; false: one lot to a tile, as wide as it happens to be
    double strand = 0.0;         // creeks, bars and beach ridges where a low coast meets the sea
    double shores = 0.0;         // 1: an open low coast has one clean waterline with a beach, a berm, dunes and a bar of sand before it (shoreForm); 0: fine relief and all, as it falls
    double stacks = 0.0;         // pillars off the headlands (not a share of the world but of the cliffs)
    double gorges = 0.0;         // stretches where a river has sawn a slot into its valley's floor
    double plains = 0.0;         // how much level country is marked by its drainage, its soils and its pans; 0: one tone, as before 24 December
    double flats = 0.0;          // in how much of the sand seas the pale hard floor lies bare between the dunes; 0: sand of one colour, as before 24 December
    bool priorRivers = false;    // rivers with cornered courses, and with gorges in level country too, as before 24 December
    double canyons = 0.0, canyonM = 640.0; // great dry canyons through the tablelands, and how deep they are
    double terraces = 0.0;       // old river levels stepping up from the plain's channel
};

PLANET_API NatureParams ardenNature();
PLANET_API NatureParams kharisNature();
// By name, for loaders and tools; false for a world that has none.
// The file its baked map is kept in, beside its stamps: a world of another size has another map.
inline std::string natureFile(const std::string& world) { return world + (SPACE_FULL_SIZE_WORLDS ? "_full.pnat" : ".pnat"); }
// Where a hard bed breaks through: line crosses 0 along its middle (about 1/300 a metre to either side), the answer is how much of it stands here, 0..1.
// The bands run with the hills' strike, so that one outcrop lies in line with the next.
PLANET_API double outcropBandAt(const NatureParams& nature, const Vec3d& unitDir, double& line);

PLANET_API bool natureOf(const std::string& world, NatureParams& out);

// A cell of the map with standing water in it or on its shore, and the level of that water.
struct LakeCell {
    uint32_t cell;
    float levelM;
};

struct NatureSample {
    double heightM = 0.0;    // of the ground, sand not included
    Vec3d uphill;            // rise over run, along the ground
    double flow = 0.0;       // 0 crest .. 1 great river; logarithm of the land drained
    double sandM = 0.0;      // loose sand lying on it
    double sandy = 1.0;      // of the map's sand, the share that has not been handed over to the rock of a mountainside
    double alluvium = 0.0;   // 0 bare .. 1 deep gravel and silt: valley floors, fans, plains
    double rain = 0.5;       // 0 desert .. 1 rain forest
    double rock = 0.5;       // which kind of rock, 0..1 in broad provinces
    double hard = 0.0;       // 0..1 layered cap rock
    double rugged = 0.0;     // how steep the ground is on the average, seen however coarsely
};

// The stored map. Read-only once loaded, so any thread may ask.
// Hills carved by running water round the first settlements (Tools/terrain/carve_start_hills.cpp): what to add to the older land, on a net of 48 m. The file start_hills.bin lies beside the planet's map.
class PLANET_API CarvedHills {
public:
    bool load(const std::string& path);
    double at(const Vec3d& unitDir, double radiusM) const; // metres, smooth, 0 beyond its edge
private:
    int Side = 0; double CellM = 0.0; Vec3d Mid, East, North; std::vector<uint16_t> Added; // (2 cm to a step)
};

class PLANET_API NatureMap {
    std::shared_ptr<const CarvedHills> Hills;
public:
    bool load(const std::string& path);
    static bool save(const std::string& path, const NatureParams& params, const std::vector<float>& heightM,
                     const std::vector<uint8_t>& marks, int marksPerFace, const std::vector<RiverReach>& reaches,
                     const std::vector<LakeCell>& lakes = {});

    bool isLoaded() const { return !Height.empty(); }
    double radiusM() const { return RadiusM; }
    // It holds directions and heights, so half a percent of the radius makes no difference to it.
    bool fits(double groundRadiusM) const { return isLoaded() && RadiusM > 0.995 * groundRadiusM && RadiusM < 1.005 * groundRadiusM; }
    double cellM() const { return CellM; }
    double lowestM() const { return LowM; }
    double highestM() const { return HighM; }
    size_t memoryBytes() const;
    const std::vector<RiverReach>& reaches() const { return Reaches; }

    // minWavelengthM as for the terrain: a coarse mesh reads a coarser copy of the map.
    NatureSample at(const Vec3d& unitDir, double minWavelengthM, bool evenSeabed = false) const;

    // Level of the lake that lies here or close by, or kNoWaterM. Its shore is where the ground comes up to it.
    // What turns the map's rounded ridges into edges, for its own cells cannot hold one: how much higher the ground is there than
    // the map says, how much steeper (uphill, turning round at the edge), how far away the edge is, and how surely it is a ridge.
    // reachM: how far to either side the round top is replaced.
    struct Crest { double liftM = 0.0, offM = 1.0e9, sure = 0.0; Vec3d uphill; };
    Crest crestAt(const Vec3d& unitDir, double reachM, double roundM = 0.0) const;
    // Height and slope alone, the very numbers of at(): the marks are the dearer half of it.
    NatureSample formAt(const Vec3d& unitDir, double minWavelengthM) const;
    // How rugged it is over two wide stretches (metres, both over two cells): the very numbers of at(), which reads eight other things besides.
    void ruggedAt(const Vec3d& unitDir, double wideM, double widerM, double& wide, double& wider) const;
    double lakeAt(const Vec3d& unitDir) const;
    // 0 in a cell that holds a lake .. 1 a whole cell away from any: room for hills, without a step where the lake's cells end.
    double clearOfLakes(const Vec3d& unitDir) const;
    const CarvedHills* hills() const { return Hills.get(); }
    const std::vector<LakeCell>& lakes() const { return Lakes; }
    const std::string& path() const { return Path; } // of the file it was read from
    const CoastMarks& coast() const { return Coast; }

    // Cube grid with cells of nearly even size: a in [-1, 1] across a face is an angle.
    static Vec3d cellDirection(int n, int face, double i, double j);
    static void locate(const Vec3d& unitDir, int& face, double& a, double& b);

private:
    struct Level { // with a border of two cells taken from the faces around
        int n = 0;
        std::vector<uint16_t> height;
        std::vector<uint8_t> marks; // four to a cell; empty where only the height is this fine
    };
    void finish(Level& level) const;
    std::vector<Level> Height; // finest first; marks begin at the level where their size matches
    std::vector<RiverReach> Reaches;
    std::vector<LakeCell> Lakes;     // sorted by cell
    std::string Path;
    CoastMarks Coast;
    std::vector<uint64_t> LakeBlocks; // a bit for every 8 by 8 cells: nearly all of the world has none
    template <bool Marks> NatureSample read(const Vec3d& unitDir, double minWavelengthM, bool evenSeabed) const;
    int FirstMarks = 0;
    double RadiusM = 0.0, CellM = 0.0, LowM = 0.0, HighM = 0.0;
    uint32_t Seed = 0;
};

} // namespace planet
