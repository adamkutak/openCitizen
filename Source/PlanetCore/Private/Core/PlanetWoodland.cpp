#include "PlanetWoodland.h"

#include "PlanetStands.h"
#include "PlanetSurface.h"
#include "PlanetChunkMesh.h"
#include "PlanetBiomes.h"
#include "PlanetCubeSphere.h"
#include "PlanetNoise.h"

#include <algorithm>
#include <array>
#include <memory>
#include <mutex>

namespace planet {
namespace {

struct ForestDraw {
    uint64_t next;
    double get() {
        next += 0x9e3779b97f4a7c15ull;
        return hashToUnit(mix64(next));
    }
};

constexpr int side = ChunkMeshParams{}.resolution;

double colonyAt(const Vec3d& surfaceM, uint32_t seed) {
    return gradientNoise3(surfaceM*(1./7.9),seed+7151u);
}

double pocketAt(double colony, double shade) {
    return smoothstep(-.24,.21,colony+.25*shade-.06);
}

// The normal from the height field is too smooth for fallen leaves. Sample
// the three vertices *as tessellated*, including the minimum wavelength,
// and use the same 00–11 diagonal as buildChunkMesh. Caching grid points
// avoids re-evaluating terrain under adjacent groups.
struct WoodlandTile {
    const TerrainModel& terrain;
    NodeId cell;
    NodeBounds bounds;
    double spacing;
    double minWave;
    std::array<Vec3d, (side+1)*(side+1)> cache{};

    explicit WoodlandTile(const TerrainModel& land, const NodeId& node)
        : terrain(land), cell(node), bounds(nodeBounds(node)), spacing(bounds.size/side),
          minWave(chunkMinWavelengthM(node,land.radiusM(),side)) {}

    Vec3d direction(double u, double v) const {
        return faceUvToDirection(cell.face, bounds.u0 + spacing*u, bounds.v0 + spacing*v);
    }

    Vec3d point(int i, int j) {
        auto& p = cache[static_cast<size_t>(i + j*(side+1))];
        if (dot(p,p) == 0.) {
            const auto up = direction(i,j);
            p = up * (terrain.radiusM()+terrain.sampleAt(up,minWave).heightM);
        }
        return p;
    }
};


// Conditional means of the actual groundGrowthAt and shelterForestFloor.
// 131072 independent surface points on Arden per cell (seed 42, R=640 km).
// Height/spread weighted by projected area. Forest knots from 1/8 through 7/8 at step 1/16.
// Interpolate in seep rather than unfiltered flowMask.
struct MeadowMean { double density, aspect; };
MeadowMean meanMeadow(double forest, double flow, bool shelter) {
    struct Pair { double dryDensity, wetDensity, dryAspect, wetAspect; };
    static constexpr Pair WithoutShelter[] = {
        {0.696795, 0.797768, 0.955436, 0.999060},
        {0.690731, 0.790721, 0.954756, 0.998256},
        {0.656835, 0.751342, 0.950890, 0.993675},
        {0.600512, 0.685933, 0.944238, 0.985733},
        {0.530626, 0.604823, 0.935626, 0.975311},
        {0.455417, 0.517612, 0.926069, 0.963480},
        {0.381710, 0.432236, 0.916849, 0.951598},
        {0.314543, 0.354534, 0.909521, 0.941349},
        {0.257163, 0.288252, 0.905744, 0.934597},
        {0.211309, 0.235366, 0.906753, 0.932877},
        {0.177688, 0.196649, 0.912336, 0.936317},
        {0.156576, 0.172368, 0.919691, 0.942361},
        {0.148499, 0.163086, 0.923693, 0.945899},
    };
    static constexpr Pair Sheltered[] = {
        {0.696795, 0.797768, 0.955436, 0.999060},
        {0.690358, 0.790294, 0.954685, 0.998182},
        {0.627894, 0.718245, 0.945083, 0.987557},
        {0.512656, 0.585794, 0.924287, 0.964685},
        {0.377530, 0.431021, 0.893912, 0.931231},
        {0.251513, 0.287124, 0.855961, 0.889246},
        {0.153173, 0.174851, 0.813230, 0.841831},
        {0.087353, 0.099640, 0.770720, 0.794491},
        {0.048775, 0.055603, 0.736025, 0.755454},
        {0.028794, 0.032814, 0.715485, 0.731620},
        {0.020171, 0.022945, 0.708062, 0.722495},
        {0.017300, 0.019609, 0.706483, 0.720558},
        {0.016296, 0.018444, 0.706099, 0.720090},
    };
    const auto* table = shelter ? Sheltered : WithoutShelter;
    const double index = std::clamp(16.*forest-2.,0.,12.);
    const int i = std::min(static_cast<int>(index),11);
    const double f = index - i;
    const double wet = smoothstep(.12,.74,flow);
    const auto& a = table[i];
    const auto& b = table[i+1];
    return {
        lerpd(lerpd(a.dryDensity,a.wetDensity,wet), lerpd(b.dryDensity,b.wetDensity,wet), f),
        lerpd(lerpd(a.dryAspect,a.wetAspect,wet), lerpd(b.dryAspect,b.wetAspect,wet), f)
    };
}

// Number of candidate roots in the real rounded scatter grids per
// nominal square metre, relative to one periodic projected sample.
double gridCorrection(double radius) {
    double roots = 0.;
    for (int i=0; i!=3; ++i) {
        const int level = levelForEdgeLength(radius, 8. * (1<<i));
        const double edge = (kPi*.5*radius) / double(1ull << level);
        const double cellsPerEdge = std::max(1.,std::round(edge / meadowLayer(10u+i).spacingM));
        roots += (cellsPerEdge*cellsPerEdge)/(edge*edge);
    }
    return roots * (28.8*28.8/13964.);
}

} // namespace

double meadowSiteCorrection(const Vec3d& unitDir, double radius, double height) {
    // A uniform face-angle grid covers less area at the sides of a cube
    // face. This is the reciprocal Jacobian of faceUvToDirection relative
    // to the face centre, symmetric so there is no preferred seam.
    const double x=unitDir.x*unitDir.x, y=unitDir.y*unitDir.y, z=unitDir.z*unitDir.z;
    const double m=std::max({x,y,z});
    const double angular=2.*m*std::sqrt(m)/((m+x)*(m+y)*(m+z));
    const double radial=radius/(radius+height);
    static const double nominal = gridCorrection(kArdenRadiusM);
    return angular * radial * radial * (radius == kArdenRadiusM ? nominal : gridCorrection(radius));
}

ScatterLayer meadowLayer(uint32_t layerId) {
    // IDs also seed the scatter and must survive a change of cell size.
    ScatterLayer layer;
    layer.layerId = layerId;
    layer.spacingM = layerId == 10 ? .30 : layerId == 11 ? .48 : .85;
    layer.minAltitudeM = layerId == 10 ? .75 : layerId == 11 ? .95 : 1.25;
    layer.minTempC = 1.;
    layer.maxTempC = 45.;
    layer.minMoisture = .12;
    layer.clusterWavelengthM = 0.;
    layer.scaleMin = layerId == 10 ? .78f : layerId == 11 ? .72f : .75f;
    layer.scaleMax = layerId == 10 ? 1.18f : layerId == 11 ? 1.12f : 1.15f;
    layer.snowSensitive = true;
    return layer;
}

// A meadow is a mosaic: tall stands of five to forty metres with soft sides, most of them in the hollows, along the seeps and by the rivers, and short turf
// with its flowers between them, most of it on the dry backs of the swells. (Short turf alone left moss between the tufts; tall grass alone, 25 Dec, was one
// field of straw from edge to edge.) tallMeadow is the share of tall grass in a middling meadow. The dry steppe keeps the grass it has.
static double mosaicTall(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& s, double rise, double was, double moisture, double fineM) {
    const double most = terrain.nature()->tallMeadow, fresh = most > 0. ? smoothstep(.20,.34,moisture) : 0.;
    if (fresh <= 0.) return was;
    const Vec3d at = unitDir*terrain.radiusM();
    const uint32_t seed = terrain.params().seed;
    const double close = 1.-smoothstep(6.,26.,fineM); // (a wide grid takes the mean, not a point of the pattern)
    const double wet = saturate(.55*std::max(0.,-rise) + .6*smoothstep(.12,.5,double(s.flowMask)) + .7*(1.-smoothstep(12.,90.,s.bankM())));
    const double lean = .44*(most-.5) + .20*wet - .15*std::max(0.,rise) + .14*(was-.5);
    const double frayed = saturate(terrain.nature()->thickTurf-1.); // (the seam between the two: a few metres wide and torn, not a mown edge)
    double noise = close > 0. ? gradientNoise3(at*(1./27.),seed+7031u)+.45*gradientNoise3(at*(1./9.),seed+7032u) : 0.;
    if (frayed > 0. && close > 0.) noise += frayed*.34*gradientNoise3(at*(1./3.6),seed+7035u);
    const double soft = lerpd(.50,lerpd(.15,.24,frayed),close);
    return lerpd(was, smoothstep(-soft,soft,close*noise+lean), fresh);
}

MeadowSite meadowSiteAt(const TerrainModel& terrain, const BiomeRegistry* biomes,
        const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg, double fineM) {
    static const ScatterLayer low = meadowLayer(10), middle = meadowLayer(11), high = meadowLayer(12);
    // Turf holds on the flank of a hummock and on a bank as steep as earth will lie: by the slope of the open meadow, which thins it from 23 degrees and
    // ends it at 38, the painted grass of every little mound stood without a blade.
    const double wild = terrain.nature() && terrain.params().living ? terrain.lifeAt(unitDir) : 0.;
    const bool banks = wild > 0. && terrain.nature()->bumps > 0.;
    const double steepDeg = slopeDeg, holds = banks ? lerpd(1., 38. / 54., wild) : 1.;
    slopeDeg *= holds;
    double suitable = scatterDensityAt(terrain, low, unitDir, sample, slopeDeg);
    if (suitable <= 0.) return {};
    // The only difference between strata in scatterDensityAt is the
    // saltwater exclusion. Inside its transition count each root once.
    if (sample.waterHeightM <= 0. && heightAboveWaterM(sample) < high.minAltitudeM+3.) {
        const double a = 1./(low.spacingM*low.spacingM), b = 1./(middle.spacingM*middle.spacingM);
        const double c = 1./(high.spacingM*high.spacingM);
        suitable = (suitable*a + b*scatterDensityAt(terrain,middle,unitDir,sample,slopeDeg)
                             + c*scatterDensityAt(terrain,high,unitDir,sample,slopeDeg)) / (a+b+c);
    }
    double tall = 0.;
    // The open country has its own plants (PlanetSurface.h); the table of biomes is for the older, built one.
    double wildGrass = 0., wildTall = 0., fresh = 0.;
    if (wild > 0.) {
        const Climate air = terrain.climateAt(unitDir, sample.heightM);
        const Flora f = wildFlora(terrain, unitDir, sample, steepDeg, air, terrain.flowAt(unitDir, sample), fineM);
        wildGrass = f.grass() * (1. - smoothstep(banks ? .80 : .55, banks ? 1.35 : .95, std::tan(std::min(steepDeg, 60.) * kPi / 180.)));
        wildTall = f.grass() > 0. ? saturate(f.tall() / f.grass()) : 0.;
        if (terrain.nature()->tallMeadow > 0. && f.grass() > 0.) wildTall = mosaicTall(terrain, unitDir, sample, f.rise, wildTall, air.moisture, fineM);
        // Heather and bracken do not close the ground by themselves: a slope of theirs was sand with a fern here and there. Turf fills what they leave, low between
        // the heather, tall and light under the fern (the short kind is the darkest leaf of the three where it rains); not in a wood, whose floor is its own.
        const double shrubs = terrain.nature()->heathTurf * (.50*f.heath + .67*f.bracken);
        if (shrubs > 0.) {
            static const ScatterLayer wood = forestLayer();
            const double more = shrubs * (1.-smoothstep(.10,.45,scatterDensityAt(terrain, wood, unitDir, sample, steepDeg)));
            const double sum = f.grass() + more, fern = f.bracken / (f.heath + f.bracken);
            if (more > 0.) { wildTall = (wildTall*f.grass() + more*(.10+.70*fern)) / sum; wildGrass *= sum / f.grass(); }
        }
        if (terrain.nature()->freshGrass > 0.) {
            fresh = terrain.nature()->freshGrass * smoothstep(.06,.30,f.bracken+.8*f.sedge) * smoothstep(.40,.56,air.moisture) * (1.-smoothstep(.25,.75,f.straw));
        }
        // Grass was given by the slope alone, and tufts stood in even rows over smooth slabs. On bare rock it stands where soil can lie: in pockets and seams of one to
        // three metres; the faces between them stay clean. (The rock is the one the ground is painted with, asked only where it is steep enough for any.)
        if (const double keeps = terrain.nature()->rockTufts; keeps < 1. && wildGrass > 0. && fineM < 12. && steepDeg > 14.) {
            const double rock = smoothstep(.15,.70,surfaceColourAt(terrain, unitDir, sample, steepDeg, std::max(fineM, .25)).rock);
            if (rock > 0.) {
                const Vec3d at = unitDir*terrain.radiusM();
                const double pocket = gradientNoise3(at*(1./2.9),terrain.params().seed+7041u)+.55*gradientNoise3(at*(1./1.2),terrain.params().seed+7042u)+.5*(double(sample.flowMask)-double(sample.wearMask));
                wildGrass *= lerpd(1., std::max(keeps, smoothstep(.22,.48,pocket)), rock);
                wildTall *= 1.-.8*rock; // (what lives in a crack is short)
            }
        }
        if (wild >= 1.) { return {suitable*wildGrass*meadowSiteCorrection(unitDir,terrain.radiusM(),sample.heightM),wildTall,fresh}; }
    }
    if (biomes) {
        const ResolvedBiome biome = biomes->resolveAt(terrain,unitDir,sample,steepDeg);
        double enabled = 0.;
        auto contribute = [&](ERuntimeBiomeId id, double weight) {
            if (weight <= 0.) return;
            const auto* def = biomes->findBiome(id);
            if (def && !def->slot(EBiomeScatterSlot::Grass).enabled) return;
            enabled += weight;
            if (id == ERuntimeBiomeId::Arden_FoothillFarmland) tall += weight;
        };
        contribute(biome.primary,biome.primaryWeight);
        contribute(biome.secondary,1.-biome.primaryWeight);
        if (enabled <= 0. && wild <= 0.) return {};
        suitable *= lerpd(enabled, wildGrass, wild);
        tall = lerpd(enabled > 0. ? tall / enabled : wildTall, wildTall, wild);
    }
    return {suitable*meadowSiteCorrection(unitDir,terrain.radiusM(),sample.heightM),tall,fresh*wild};
}

MeadowFootprint meadowFootprintAt(const TerrainModel& terrain, const BiomeRegistry* biomes,
        const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg, double forest, double gridM, bool shelter) {
    const auto sites = meadowSiteAt(terrain,biomes,unitDir,sample,slopeDeg,gridM > 4. ? gridM : 0.);
    return meadowFootprintForSite(terrain,sites,unitDir,sample,forest,gridM,shelter);
}

MeadowFootprint meadowFootprintForSite(const TerrainModel& terrain, const MeadowSite& sites,
        const Vec3d& unitDir, const TerrainSample& sample, double forest, double gridM, bool shelter) {
    if (sites.density <= 0.) return {};
    // A distant vertex represents an area. Stop undersampling the 3.4 m
    // growth noise, keeping the conditional mean at this flow and cover.
    const double broad = smoothstep(1.2,7.5,gridM);
    auto field = meanMeadow(forest,sample.flowMask,shelter);
    if (broad < 1.) {
        const Vec3d point = unitDir*terrain.radiusM();
        auto growth = groundGrowthAt(point,terrain.params().seed,forest,sample.flowMask);
        if (shelter) shelterForestFloor(growth,point,terrain.params().seed,forest);
        const double local = growth.grassChance*growth.grassSpread*growth.grassSpread;
        const double aspect = growth.grassHeight/growth.grassSpread;
        // The projected leaf area sets the weight of the corresponding
        // height. Interpolating the aspect directly overweights gaps.
        const double density = lerpd(local,field.density,broad);
        field.aspect = lerpd(local*aspect,field.density*field.aspect,broad) / std::max(1.e-8,density);
        field.density = density;
    }
    return {sites.density*field.density,sites.pasture,field.aspect};
}

void shelterForestFloor(GroundGrowth& growth, const Vec3d& surfaceM, uint32_t seed, double cover) {
    if (cover <= .18) return;
    const double canopy = smoothstep(.18,.76,cover);
    const double drift = pocketAt(colonyAt(surfaceM,seed),growth.shade);
    // Short wood sedge survives under the mat of needles. Retain tall
    // clumps at breaks in the canopy and on the edges of sunny glades.
    const double bed = canopy * saturate(.38 + .44*drift + .33*growth.litter + .12*growth.shade);
    growth.grassChance *= 1. - .903*bed;
    growth.grassHeight *= 1. - .694*bed;
    growth.grassSpread *= 1. - .444*bed;
}

namespace {
// The crowns over a node and close by, and what they drop.
struct Crown { Vec3d at; double reachM; bool needles; double crownM; double stemM; };
double grownOld(const TerrainModel& terrain) { return terrain.nature() ? terrain.nature()->oldWoods : 0.0; }

// A whole stand is worked out for each tile of leaves and ferns under it, dozens of times over. The last ones asked for are kept, for all
// workers together. They are the same whoever asks first.
std::shared_ptr<const std::vector<StandTree>> standOf(const TerrainModel& terrain, const NodeId& node) {
    struct Kept { uint64_t serial = 0, node = 0, used = 0; std::shared_ptr<const std::vector<StandTree>> trees; };
    static std::mutex lock;
    static std::array<Kept, 96> kept;
    static uint64_t clock = 0;
    const uint64_t serial = terrain.landSerial(), id = packNodeId(node);
    {
        const std::lock_guard<std::mutex> hold(lock);
        for (Kept& k : kept) { if (k.trees && k.serial == serial && k.node == id) { k.used = ++clock; return k.trees; } }
    }
    auto trees = std::make_shared<std::vector<StandTree>>();
    scatterStands(terrain, node, *trees);
    const std::lock_guard<std::mutex> hold(lock);
    Kept& oldest = *std::min_element(kept.begin(), kept.end(), [](const Kept& a, const Kept& b) { return a.used < b.used; });
    oldest = {serial, id, ++clock, trees};
    return trees;
}

// Those of the trees that stand there (kStandNodeM), whatever the size of the node that asks: leaves lie under trees that are to be seen.
std::vector<Crown> crownsOver(const TerrainModel& terrain, const NodeId& node) {
    std::vector<Crown> all;
    std::vector<uint64_t> asked;
    const double r = terrain.radiusM(), edge = nodeEdgeLengthM(node, r), aroundM = grownOld(terrain) > 0.0 ? 20.0 : 14.0;
    const int level = levelForEdgeLength(r, kStandNodeM), steps = std::max(1, static_cast<int>(std::ceil((edge + 2.0 * aroundM) / (0.6 * kStandNodeM))));
    const NodeBounds box = nodeBounds(node);
    const double rim = aroundM / edge * box.size, wide = box.size + 2.0 * rim;
    const Vec3d middle = nodeCenterDirection(node);
    const double nearM = 0.75 * edge + aroundM + 12.0;
    for (int j = 0; j <= steps; ++j) { for (int i = 0; i <= steps; ++i) {
        // (By direction, so that it holds across the edges of the cube's faces too.)
        const NodeId next = nodeContaining(faceUvToDirection(node.face, box.u0 - rim + wide * i / steps, box.v0 - rim + wide * j / steps), level);
        if (std::find(asked.begin(), asked.end(), packNodeId(next)) != asked.end()) { continue; }
        asked.push_back(packNodeId(next));
        const auto trees = standOf(terrain, next);
        for (const StandTree& t : *trees) {
            const Vec3d d = normalized(t.at.position) - middle;
            if (std::sqrt(dot(d, d)) * r > nearM) { continue; }
            // Leaves drift further than needles; a dead tree has dropped its own long ago, and bark and twigs lie in their place.
            const bool needles = t.wood == Wood::Spruce || t.wood == Wood::Juniper;
            const double crown = std::max(0.6, grownOld(terrain) > 0.0 ? static_cast<double>(t.crownM) : habitOf(t.wood).crownShare * t.heightM);
            all.push_back({t.at.position, crown * (needles ? 1.25 : 1.7), needles, t.dead ? 0.0 : crown, t.fallen || t.wood == Wood::Hazel || t.wood == Wood::Juniper || t.heightM < 5.0f ? 0.0 : stemM(t)});
        }
    } }
    // (In an order of their own: sums over them then come out the same whichever node asks.)
    std::sort(all.begin(), all.end(), [](const Crown& a, const Crown& b) { return a.at.x != b.at.x ? a.at.x < b.at.x : a.at.y != b.at.y ? a.at.y < b.at.y : a.at.z < b.at.z; });
    return all;
}
} // namespace

const WoodPlantHabit& habitOf(WoodPlant plant) {
    static constexpr WoodPlantHabit habits[] = {
        {"wood_fern", 0.95, 64.0, 170.0, 0.03, 0.45f, 1.05f},
        {"wood_tuft", 0.55, 32.0, 95.0, 0.02, 0.22f, 0.52f},
        {"wood_herb", 0.50, 32.0, 70.0, 0.01, 0.12f, 0.32f},
        {"wood_shrub", 2.80, 64.0, 420.0, 0.05, 0.70f, 1.90f},
        {"wood_young", 3.70, 64.0, 420.0, 0.05, 0.45f, 3.20f},
        {"wood_litter", 0.80, 32.0, 60.0, 0.10, 0.064f, 0.115f},
        {"wood_moss", 0.95, 16.0, 38.0, 0.04, 0.045f, 0.085f},
        {"wood_twigs", 1.45, 32.0, 45.0, 0.00, 0.035f, 0.075f},
        {"wood_foot", 5.00, 64.0, 130.0, 0.00, 0.20f, 3.60f},
    };
    return habits[std::min<size_t>(static_cast<size_t>(plant), static_cast<size_t>(WoodPlant::Count) - 1)];
}

namespace {
FloorLight lightUnder(const std::vector<Crown>& crowns, const Vec3d& p, double closed) {
    const Vec3d up = normalized(p);
    double open = 1.0, sky = 1.0, wood = 0.0, trunkM = 1.0e9, needled = 0.004, leaved = 0.02; // (far from any crown the wind has brought leaves, not needles)
    for (const Crown& c : crowns) {
        // (On the map, not up the slope: then the light is known before the ground is.)
        const Vec3d d = c.at - p;
        const double rise = dot(d, up), away = std::sqrt(std::max(0.0, dot(d, d) - rise * rise));
        trunkM = std::min(trunkM, away);
        if (c.crownM <= 0.0) { continue; }
        (c.needles ? needled : leaved) += 1.0 - smoothstep(0.5, 1.4, away / c.crownM);
        open *= 1.0 - 0.88 * (1.0 - smoothstep(0.55, 1.15, away / c.crownM));
        sky *= 1.0 - 0.60 * (1.0 - smoothstep(0.35, 1.0, away / (c.crownM + 7.0)));
        wood = std::max(wood, 1.0 - smoothstep(0.7 * c.crownM + 1.0, 1.1 * c.crownM + 8.0, away));
    }
    // (Light falls in from the side as well: what counts is the roof right above and the wood round about.)
    return {0.35 * open + 0.65 * sky, wood, trunkM, needled / (needled + leaved), closed};
}
} // namespace

FloorLight floorLightAt(const TerrainModel& terrain, const Vec3d& unitDir) {
    const NodeId node = nodeContaining(unitDir, levelForEdgeLength(terrain.radiusM(), 32.0));
    return lightUnder(crownsOver(terrain, node), unitDir * (terrain.radiusM() + terrain.heightAt(unitDir, 1.0)), grownOld(terrain));
}

FloorRoof::FloorRoof(const TerrainModel& terrain, const NodeId& node) : Crowns(std::make_shared<const std::vector<Crown>>(crownsOver(terrain, node))), R(terrain.radiusM()), Closed(grownOld(terrain)) {}
FloorLight FloorRoof::under(const Vec3d& unitDir) const { return lightUnder(*static_cast<const std::vector<Crown>*>(Crowns.get()), unitDir * R, Closed); }

double coverOnGrass(double cover, const FloorLight& light) { return lerpd(cover, std::min(cover, 0.10), smoothstep(0.40, 0.70, light.light)); }

double woodPlantShare(WoodPlant plant, const FloorLight& light, const Climate& air, double flow, const Vec3d& surfaceM, uint32_t seed) {
    if (light.wood <= 0.0) { return 0.0; }
    const uint32_t own = seed + 9420u + 11u * static_cast<uint32_t>(plant);
    // Each kind keeps together: clumps of a few metres, and drifts of them that leave whole stretches to the leaves.
    const double close = gradientNoise3(surfaceM * (1.0 / 6.5), own), drift = gradientNoise3(surfaceM * (1.0 / 24.0), own + 1u);
    const double clump = smoothstep(-0.20, 0.20, close + 0.7 * drift);
    const double damp = smoothstep(0.32, 0.60, air.moisture + 0.12 * flow), warm = smoothstep(-2.0, 5.0, air.temperatureC);
    // (Under a closed roof those that live there make do with a third of the light. Without this a grown wood had a bare brown floor.)
    const bool green = plant != WoodPlant::Litter && plant != WoodPlant::Moss && plant != WoodPlant::Twigs;
    const double full = light.full;
    const double l = green ? lerpd(light.light, std::pow(saturate(light.light), 0.55), light.closed) : light.light;
    double share = 0.0;
    switch (plant) {
    case WoodPlant::Fern: share = (0.04 + 0.07 * full + 0.74 * clump) * damp * (0.09 + 0.91 * smoothstep(0.16, 0.48, l)) * (1.0 - 0.65 * smoothstep(0.72, 0.98, l)); break;
    case WoodPlant::Tuft: share = (0.14 + 0.08 * full + 0.72 * clump) * (0.05 + 0.95 * smoothstep(0.20, 0.62, l)) * (0.35 + 0.65 * damp); break;
    case WoodPlant::Herb: share = (0.05 + 0.40 * full + (0.60 - 0.10 * full) * clump) * (0.30 + 0.70 * damp) * (0.16 + 0.30 * full + (0.84 - 0.30 * full) * smoothstep(0.14, 0.55, l)); break;
    case WoodPlant::Shrub: share = (0.04 + 0.62 * clump) * smoothstep(0.34, 0.62, l) * (0.45 + 0.55 * damp); break;
    case WoodPlant::Litter: return saturate((1.02 - (0.80 - 0.50 * full) * smoothstep(0.42, 0.95, l) * (0.55 + 0.45 * clump) + 0.5 * (1.0 - smoothstep(1.0, 3.0, light.trunkM))) * light.wood);
    case WoodPlant::Moss: share = damp * (0.62 * (1.0 - smoothstep(0.7, 2.2, light.trunkM)) + (0.30 * clump + 0.32 * full * smoothstep(-0.12, 0.20, close)) * (1.0 - smoothstep(0.55 + 0.2 * full, 0.90 + 0.2 * full, l))); break;
    case WoodPlant::Twigs: share = 0.10 + 0.32 * (1.0 - smoothstep(0.45, 0.95, l)) + 0.15 * clump; break;
    default: share = (0.08 + 0.50 * clump) * (0.15 + 0.85 * smoothstep(0.22, 0.55, l)); break;
    }
    return saturate(share * warm * light.wood);
}

// Which way the ground faces under something that lies on it, over its own width: a bed laid level bridges every hollow, and the wood's floor looks planed.
static Vec3f lieOf(const TerrainModel& terrain, const Vec3d& dir, double halfM) {
    const Vec3d east = normalized(cross(std::fabs(dir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), dir)), north = cross(dir, east);
    const double a = halfM / terrain.radiusM();
    const auto rise = [&](const Vec3d& way) { return clampd((terrain.heightAt(normalized(dir + way * a), 0.5) - terrain.heightAt(normalized(dir - way * a), 0.5)) / (2.0 * halfM), -1.0, 1.0); };
    return toFloat(normalized(dir - east * rise(east) - north * rise(north)));
}

void scatterWoodFloor(const TerrainModel& terrain, const NodeId& node, WoodPlant plant, std::vector<ScatterInstance>& out) {
    if (!terrain.nature() || terrain.params().terrainKind != EPlanetTerrainKind::Earthlike) { return; }
    const std::vector<Crown> crowns = crownsOver(terrain, node);
    if (crowns.empty()) { return; }
    const WoodPlantHabit& habit = habitOf(plant);
    if (plant == WoodPlant::Foot) {
        if (grownOld(terrain) <= 0.0) { return; }
        for (const Crown& c : crowns) {
            const Vec3d dir = normalized(c.at);
            if (c.stemM < 0.12 || packNodeId(nodeContaining(dir, node.level)) != packNodeId(node)) { continue; }
            const uint64_t own = mix64(static_cast<uint64_t>(static_cast<int64_t>(std::floor(c.at.x * 8.0))) ^ mix64(static_cast<uint64_t>(static_cast<int64_t>(std::floor(c.at.y * 8.0)))));
            ScatterInstance one;
            one.position = c.at;
            one.up = lieOf(terrain, dir, 0.9);
            one.yawRad = static_cast<float>(hashToUnit(own) * 2.0 * kPi);
            one.scale = static_cast<float>(kFootOfM * c.stemM * (0.92 + 0.25 * hashToUnit(mix64(own + 1u))));
            one.variant = (c.needles ? 2048u : 0u) + static_cast<uint32_t>(own >> 40) % 2048u;
            out.push_back(one);
        }
        return;
    }
    ScatterLayer rules;
    rules.layerId = 84u + static_cast<uint32_t>(plant);
    rules.spacingM = habit.spacingM;
    rules.maxSlopeDeg = terrain.nature() && terrain.nature()->bumps > 0.0 ? 54.0 : 38.0; // (the floor of a mountain wood is as full as that of a level one)
    rules.minAltitudeM = 1.5;
    rules.minTempC = -2.0;
    rules.maxTempC = 40.0;
    rules.minMoisture = 0.12;
    rules.clusterWavelengthM = 0.0;
    rules.densityScale = 1.0;
    rules.snowSensitive = true;
    const double r = terrain.radiusM(), edge = nodeEdgeLengthM(node, r);
    const NodeBounds box = nodeBounds(node);
    const int cells = std::max(1, static_cast<int>(std::lround(edge / habit.spacingM)));
    const Vec3d middle = nodeCenterDirection(node);
    const double middleM = terrain.heightAt(middle, 4.0);
    const Climate air = terrain.climateAt(middle, middleM);
    const uint64_t seed = mix64(packNodeId(node) ^ mix64((static_cast<uint64_t>(terrain.params().seed) << 32) | rules.layerId));
    // Light and company decide first, for they are known without the ground; only what grows asks for its height, slope and water.
    for (int cy = 0; cy < cells; ++cy) {
        for (int cx = 0; cx < cells; ++cx) {
            ForestDraw dice{seed + static_cast<uint64_t>(cy * cells + cx) * 0x9E3779B97F4A7C15ull};
            const double x = cx + 0.06 + 0.88 * dice.get(), y = cy + 0.06 + 0.88 * dice.get(), keep = dice.get(), yaw = dice.get(), size = dice.get(), mesh = dice.get();
            const Vec3d dir = faceUvToDirection(node.face, box.u0 + box.size * x / cells, box.v0 + box.size * y / cells);
            FloorLight light = lightUnder(crowns, dir * (r + middleM), grownOld(terrain));
            light.full = terrain.nature()->fullFloor;
            if (light.wood <= 0.0 || light.trunkM < (isLying(plant) ? 0.25 : 0.55) || keep >= woodPlantShare(plant, light, air, 0.0, dir * r, terrain.params().seed)) { continue; }
            const TerrainSample s = terrain.sampleAt(dir);
            if (s.underWater() || heightAboveWaterM(s) < 0.35 || terrain.lifeAt(dir) < 1.0 || scatterDensityAt(terrain, rules, dir, s, terrain.slopeDegAt(dir, 2.0)) <= 0.0) { continue; }
            // Its scale is its height in metres: many small ones, few tall, and none reaches its full height in the dark.
            const double grown = std::pow(size, plant == WoodPlant::Young ? 2.2 : 1.3) * lerpd(0.55, 1.0, smoothstep(0.10, 0.60, light.light));
            ScatterInstance one;
            one.position = dir * (r + s.heightM);
            one.up = isLying(plant) && grownOld(terrain) > 0.0 ? lieOf(terrain, dir, plant == WoodPlant::Litter ? 0.7 : 0.4) : toFloat(dir);
            one.yawRad = static_cast<float>(yaw * 2.0 * kPi);
            one.scale = static_cast<float>(lerpd(habit.lowM, habit.highM, grown));
            // (What falls is needles or leaves, by the trees above: the first half of the meshes are leaves. Of the young, the first half are seedlings.)
            double pick = mesh;
            if (plant == WoodPlant::Litter) { pick = 0.5 * mesh + (std::fmod(mesh * 37.0, 1.0) < smoothstep(0.30, 0.70, light.needles) ? 0.5 : 0.0); }
            if (plant == WoodPlant::Young) { pick = 0.5 * mesh + (one.scale < 0.75f ? 0.0 : 0.5); }
            one.variant = std::min(4095u, static_cast<uint32_t>(pick * 4096.0));
            out.push_back(one);
        }
    }
}

void scatterForestFloor(const TerrainModel& terrain, const NodeId& node, bool conifers,
                        std::vector<ForestFloorItem>& out, bool stands) {
    if (terrain.params().terrainKind != EPlanetTerrainKind::Earthlike) return;
    const double r = terrain.radiusM();
    const bool fallen = stands && terrain.lifeAt(nodeCenterDirection(node)) >= 1.0;
    const std::vector<Crown> crowns = fallen ? crownsOver(terrain,node) : std::vector<Crown>{};
    if (fallen && crowns.empty()) return;
    const uint32_t seed = terrain.params().seed;
    const uint64_t root = mix64(packNodeId(node) ^ mix64(seed ^ 0x178ab642u));
    WoodlandTile tile(terrain,node);
    constexpr int group = 4;
    static_assert(side%group==0 && side*side*2<=65536);
    for (int j=0;j<side;j+=group) {
        for (int i=0;i<side;i+=group) {
            const Vec3d up = tile.direction(i+.5*group,j+.5*group);
            const auto at = terrain.sampleAt(up,tile.minWave);
            if (heightAboveWaterM(at)<.5 || at.heightM<2. || terrain.siteAt(up)>.3) continue;
            const double cover = fallen ? 1. : forestCoverAt(terrain,up,at,0.);
            if (cover < .145) continue;
            const auto climate = terrain.climateAt(up,at.heightM);
            const auto growth = groundGrowthAt(up*r,seed,cover,at.flowMask);
            const double moist = smoothstep(.39,.79,climate.moisture);
            const double canopy = smoothstep(.14,.70,cover);
            const double colony = colonyAt(up*r,seed);
            const double pocket = pocketAt(colony,growth.shade);
            const double chance = canopy*(.18+.39*growth.litter+.29*pocket+.14*growth.fronds);
            double needled = 0., leaved = 0.;
            if (fallen) {
                for (const Crown& c : crowns) {
                    const Vec3d d = c.at-up*(r+at.heightM);
                    const double near = 1.-smoothstep(.45,1.,std::sqrt(dot(d,d))/c.reachM);
                    (c.needles ? needled : leaved) += near;
                }
                if (needled+leaved < .02) continue;
            }
            const double lying = fallen ? saturate(needled+leaved)*(.55+.45*pocket) : chance;
            // Sweep dry leaves together into drifts, with a few strays in the gaps.
            const double prevailing = 7.*gradientNoise3(up*(r/25.),seed+7152u);
            for (int y=j;y<j+group;++y) {
                for (int x=i;x<i+group;++x) {
                    ForestDraw dice{mix64(root+static_cast<uint64_t>(x+y*side))};
                    if (dice.get() >= lying) continue;
                    const double u = .09+.82*dice.get();
                    const double v = .09+.82*dice.get();
                    const bool lower = u>=v;
                    const Vec3d a = tile.point(x,y);
                    const Vec3d b = tile.point(x+1,y+1);
                    const Vec3d c = lower ? tile.point(x+1,y) : tile.point(x,y+1);
                    const Vec3d p = a+(b-a)*std::min(u,v)+(c-a)*std::abs(u-v);
                    const Vec3d normal = normalized(lower ? cross(c-a,b-a) : cross(b-a,c-a));
                    const double level = dot(normal,up);
                    if (level < .934 || length(p)-r < at.waterHeightM+.12 || level < .989-.055*dice.get()) continue;
                    const double draw = dice.get();
                    const bool needle = dice.get() < (fallen ? needled/(needled+leaved) : conifers ? .81 : .16);
                    FloorSpecies species;
                    if (draw < (.042+.34*growth.fronds)*moist) species = Sorrel;
                    else if (needle) species = dice.get() < .114 ? FallenCone : Needles;
                    else species = dice.get() < .69 ? OakLeaves : MapleLeaves;
                    const double age = saturate(.29*growth.senescence+.23*pocket+.76*dice.get());
                    const double scale = species==Sorrel ? .7+.75*dice.get() : .71+.52*dice.get();
                    const double spread = dice.get()<.41 ? 2.*kPi : 1.8;
                    const double yaw = (dice.get()-.5)*spread + prevailing;
                    ForestFloorItem f{};
                    f.form.position = p;
                    f.form.up = toFloat(normal);
                    f.form.yawRad = static_cast<float>(yaw);
                    f.form.scale = static_cast<float>(scale);
                    f.form.variant = static_cast<uint32_t>(species);
                    f.facet = static_cast<uint16_t>(2*(y*side+x)+(lower ? 0 : 1));
                    f.dryness = static_cast<float>(saturate(1.-.69*moist-.19*growth.shade+.21*(dice.get()-.5)));
                    f.shade = static_cast<float>(growth.shade);
                    f.phase = static_cast<float>(growth.phase+.27*(dice.get()-.5));
                    f.age = static_cast<float>(age);
                    out.push_back(f);
                }
            }
        }
    }
}

void scatterSaplings(const TerrainModel& terrain, const NodeId& node, bool conifers,
                     std::vector<ScatterInstance>& out) {
    if (terrain.params().terrainKind!=EPlanetTerrainKind::Earthlike) return;
    auto layer = forestLayer();
    layer.layerId = 0x6702u;
    layer.spacingM = 4.1;
    layer.variantCount = 3;
    layer.scaleMin = .45f;
    layer.scaleMax = 1.42f;
    std::vector<ScatterInstance> candidates;
    scatterNode(terrain,node,layer,candidates);
    for (auto young : candidates) {
        const auto dir = normalized(young.position);
        if (terrain.siteAt(dir)>.095) continue;
        const Vec3d p = dir*terrain.radiusM();
        const uint32_t seed = terrain.params().seed+7298u;
        const double gap = gradientNoise3(p*(1./17.),seed);
        const double group = gradientNoise3(p*(1./5.7),seed+1u);
        const double stand = smoothstep(-.047,.296,.71*gap+.43*group);
        const double survival = (.06+.79*stand)*(conifers ? 1. : .17);
        const double chance = hashToUnit(mix64(static_cast<uint64_t>(young.yawRad*1.e7) ^ seed));
        if (chance>survival) continue;
        young.scale = static_cast<float>((.53+1.38*stand)*young.scale);
        out.push_back(young);
    }
}

} // namespace planet
