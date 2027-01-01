#include "PlanetStands.h"

#include "PlanetCubeSphere.h"
#include "PlanetNature.h"
#include "PlanetNoise.h"
#include "PlanetSurface.h"

#include <algorithm>
#include <cmath>

namespace planet {
namespace {

constexpr int kWoods = static_cast<int>(Wood::Count);
constexpr double kStemM = 5.2, kDenseStemM = 4.2; // one chance for a tree in each square of this size; the second in woods that close their roof (oldWoods)
constexpr double kLatticeM = 11.0; // the site is judged on this grid and read in between
constexpr double kReachM = 18.0;  // no crown reaches farther into its neighbours

struct Site {
    float cover = 0.0f, wild = 0.0f, stand = 0.5f, gap = 0.0f, vigour = 1.0f;
    float loose = 0.0f, rock = 0.0f; // the chance of a tree outside the wood, before its edge or beside an outcrop; no room between the rocks themselves
    float fit[kWoods] = {};
    float heightM = 0.0f; // (of the ground; not read in between)
    bool wet = false, shore = false; // under water; or so near it that a tree's own ground must be asked
};

// What the light does for each kind: at the margin of a wood, under a closed roof.
double lightFor(Wood w, double margin, double closed, double ages) {
    return w == Wood::Hazel || w == Wood::Juniper ? 1.0 + 3.0 * margin : w == Wood::Oak ? 1.0 - 0.62 * closed : w == Wood::Beech ? ages * (0.40 + 1.5 * closed) : w == Wood::Hornbeam ? 1.0 + 0.6 * closed : 1.0;
}

Site between(const Site& a, const Site& b, float t) {
    Site s;
    const auto mix = [t](float x, float y) { return x + (y - x) * t; };
    s.cover = mix(a.cover, b.cover);
    s.wild = mix(a.wild, b.wild);
    s.stand = mix(a.stand, b.stand);
    s.gap = mix(a.gap, b.gap);
    s.vigour = mix(a.vigour, b.vigour);
    s.loose = mix(a.loose, b.loose);
    s.rock = mix(a.rock, b.rock);
    for (int k = 0; k < kWoods; ++k) { s.fit[k] = mix(a.fit[k], b.fit[k]); }
    return s;
}

// (seed: of the stands, 9100 past the world's)
double gapNoise(const Vec3d& d, double radius, uint32_t seed) { return smoothstep(0.16, 0.34, gradientNoise3(d * (radius / 46.0), seed + 3u) + 0.35 * gradientNoise3(d * (radius / 17.0), seed + 4u)); }

double lot(uint64_t& state) {
    state = mix64(state);
    return hashToUnit(state);
}

struct Seedling {
    double x = 0.0, y = 0.0, r = 0.0, rank = 0.0, heightM = 0.0, age = 0.0, yaw = 0.0;
    uint32_t variant = 0;
    Wood wood = Wood::Spruce;
    bool here = false, dead = false, bears = false, stands = false, fallen = false;
    double fallX = 0.0, fallY = 0.0; // where a fallen one points, on the node's grid
};

} // namespace

const WoodHabit& habitOf(Wood wood) {
    static constexpr WoodHabit kHabits[kWoods] = {
        {31.0, 0.130, 0.75}, // Norway spruce
        {20.0, 0.165, 0.20}, // English oak, forest grown
        {17.5, 0.270, 0.70}, // hornbeam
        {5.6, 0.500, 0.85},  // hazel
        {5.4, 0.580, 0.10},  // Utah juniper
        {29.0, 0.215, 0.90}, // European beech
    };
    return kHabits[std::min(static_cast<int>(wood), kWoods - 1)];
}

Habitat habitatAt(double warmC, double moisture, double slopeDeg, double bankM) {
    Habitat h;
    const double damp = saturate(moisture + 0.12 * (1.0 - smoothstep(6.0, 90.0, bankM)) - 0.10 * smoothstep(18.0, 34.0, slopeDeg));
    const double wet = smoothstep(0.30, 0.52, damp), rocky = smoothstep(16.0, 33.0, slopeDeg);
    h.fit[static_cast<int>(Wood::Spruce)] = wet * (1.0 - smoothstep(8.5, 14.0, warmC));
    h.fit[static_cast<int>(Wood::Oak)] = smoothstep(0.26, 0.42, damp) * smoothstep(6.5, 11.0, warmC) * (1.0 - 0.6 * rocky) * (1.0 - 0.45 * smoothstep(0.62, 0.82, damp));
    h.fit[static_cast<int>(Wood::Hornbeam)] = smoothstep(0.40, 0.62, damp) * smoothstep(8.0, 13.0, warmC) * (1.0 - 0.4 * rocky);
    h.fit[static_cast<int>(Wood::Hazel)] = 0.34 * smoothstep(0.34, 0.55, damp) * smoothstep(5.5, 9.5, warmC);
    h.fit[static_cast<int>(Wood::Juniper)] = 0.9 * (1.0 - smoothstep(0.26, 0.46, damp)) + 0.16 * rocky + 0.30 * (1.0 - smoothstep(0.5, 3.5, warmC));
    h.fit[static_cast<int>(Wood::Beech)] = smoothstep(0.42, 0.60, damp) * smoothstep(5.5, 9.5, warmC) * (1.0 - smoothstep(17.0, 22.0, warmC)) * (1.0 - 0.5 * rocky) * (1.0 - smoothstep(0.74, 0.90, damp));
    h.vigour = (0.30 + 0.70 * smoothstep(-0.5, 7.0, warmC)) * (0.62 + 0.38 * smoothstep(0.28, 0.60, damp)) * (1.0 - 0.38 * rocky);
    return h;
}

bool standsRule(const TerrainModel& terrain, const Vec3d& dir) {
    const double wild = terrain.lifeAt(dir);
    if (wild <= 0.0 || wild >= 1.0) { return wild > 0.0; }
    // (A lot that belongs to the place, so that whoever asks draws the same.)
    const double metres = terrain.radiusM() / 6.0;
    const Vec3d p = dir * metres;
    const uint64_t key = mix64(static_cast<uint64_t>(static_cast<int64_t>(std::floor(p.x))) * 0x9E3779B97F4A7C15ull
        ^ mix64(static_cast<uint64_t>(static_cast<int64_t>(std::floor(p.y))) ^ mix64(static_cast<uint64_t>(static_cast<int64_t>(std::floor(p.z))))));
    return hashToUnit(key) < wild;
}

// What grows where, on a grid whose points belong to the whole face, so that every node reads the same ones: `wide` points a side from the point (x0, y0) on.
struct StandSites {
    NodeId block;
    int shift = 0, across = 0, wide = 0, every = 1; // (every: so many points of the net from one of these to the next)
    int64_t x0 = 0, y0 = 0;
    std::vector<Site> all;
};

namespace {
constexpr int kRim = 2;
int latticeAcross(double edgeM) { return std::max(2, static_cast<int>(std::lround(edgeM / kLatticeM))); }

void judgeSites(const TerrainModel& terrain, int level, StandSites& land) {
    const double radius = terrain.radiusM(), step = 2.0 / static_cast<double>(1ull << level) / land.across * land.every;
    NodeId one = land.block; one.level = static_cast<uint8_t>(level); one.x <<= land.shift; one.y <<= land.shift;
    const double stepM = nodeEdgeLengthM(one, radius) / land.across * land.every;
    const int wide = land.wide;
    const uint32_t seed = terrain.params().seed + 9100u;
    const auto dirOf = [&](int x, int y) { return faceUvToDirection(land.block.face, -1.0 + step * static_cast<double>(land.x0 + x), -1.0 + step * static_cast<double>(land.y0 + y)); };
    std::vector<double> ground(static_cast<size_t>((wide + 2) * (wide + 2)));
    std::vector<TerrainSample> samples(static_cast<size_t>(wide * wide));
    for (int j = -1; j <= wide; ++j) {
        for (int i = -1; i <= wide; ++i) {
            const Vec3d d = dirOf(i, j);
            double h = 0.0;
            if (i >= 0 && j >= 0 && i < wide && j < wide) {
                samples[static_cast<size_t>(j * wide + i)] = terrain.sampleAt(d, 6.0);
                h = samples[static_cast<size_t>(j * wide + i)].heightM;
            } else { h = terrain.heightAt(d, 6.0); }
            ground[static_cast<size_t>((j + 1) * (wide + 2) + i + 1)] = h;
        }
    }
    const double ages = terrain.nature()->oldWoods;
    std::vector<Site>& sites = land.all;
    sites.assign(static_cast<size_t>(wide * wide), Site());
    for (int j = 0; j < wide; ++j) {
        for (int i = 0; i < wide; ++i) {
            const Vec3d d = dirOf(i, j);
            Site& s = sites[static_cast<size_t>(j * wide + i)];
            s.wild = static_cast<float>(terrain.lifeAt(d));
            const TerrainSample& at = samples[static_cast<size_t>(j * wide + i)];
            s.heightM = static_cast<float>(at.heightM); s.wet = at.underWater(); s.shore = s.wet || heightAboveWaterM(at) < 2.0;
            if (s.wild <= 0.0f) { continue; }
            const auto g = [&](int a, int b) { return ground[static_cast<size_t>((j + b + 1) * (wide + 2) + i + a + 1)]; };
            const double slope = std::atan(std::hypot(g(1, 0) - g(-1, 0), g(0, 1) - g(0, -1)) / (2.0 * stepM)) * 180.0 / kPi;
            const Climate climate = terrain.climateAt(d, at.heightM);
            double lean = -1.0;
            s.cover = static_cast<float>(wildWoods(terrain, d, at, slope, climate, 0.0, &lean));
            if (terrain.nature()->woodEdges > 0.0 && lean > -1.0) {
                // A wood does not end at a line. Before it stand single trees and thickets, fewer the further out.
                const double near = smoothstep(-0.46, -0.06, lean), thicket = smoothstep(0.10, 0.34, gradientNoise3(d * (radius / 38.0), seed + 5u) + 0.5 * gradientNoise3(d * (radius / 140.0), seed + 6u));
                s.loose = static_cast<float>(near * near * (0.030 + 0.22 * thicket));
                double line = 1.0;
                if (const double band = outcropBandAt(*terrain.nature(), d, line); band > 0.0) {
                    const double off = std::fabs(line);
                    s.rock = static_cast<float>(smoothstep(0.15, 0.5, band) * (1.0 - smoothstep(0.022, 0.050, off)));
                    s.loose = std::max(s.loose, static_cast<float>(smoothstep(0.15, 0.6, band) * (1.0 - smoothstep(0.06, 0.15, off)) * (0.03 + 0.20 * thicket) * smoothstep(-1.0, -0.55, lean)));
                }
            }
            if (terrain.nature()->townFields > 0.0 && terrain.nature()->lifeToTowns > 0.0) { s.loose = std::max(s.loose, static_cast<float>(terrain.fieldTreesAt(d))); }
            s.loose *= static_cast<float>((1.0 - smoothstep(26.0, 36.0, slope)) * smoothstep(1.4, 4.0, at.heightM) * smoothstep(0.35, 1.3, heightAboveWaterM(at)));
            if (s.cover <= 0.0f && s.loose <= 0.0f) { continue; }
            // (The woods kept round the settlements stand where the climate alone would be too dry for them, so the soil there holds water. Judged by the dry air
            // they were stunted oaks and junipers that closed a third of the roof, where the ground from afar shows a whole wood.)
            double moisture = climate.moisture;
            if (terrain.nature()->townWoods > 0.0 && terrain.nature()->lifeToTowns > 0.0) { moisture = lerpd(moisture, std::max(moisture, 0.54), terrain.nature()->townWoods * (1.0 - terrain.wildAt(d)) * smoothstep(0.15, 0.55, static_cast<double>(s.cover))); }
            if (terrain.nature()->groves > 0.0 && moisture < 0.50) { moisture = lerpd(moisture, 0.50, smoothstep(0.0, 0.4, terrain.groveAt(d))); } // (its roots stand in the water that gathers there)
            Habitat home = habitatAt(climate.temperatureC, moisture, slope, at.bankM());
            if (ages > 0.0) {
                // Between the cold and the warm needles and leaves share the land in patches, the very ones that are painted on it from afar (needleShare).
                const double needles = needleShare(terrain, d, climate.temperatureC), wet = smoothstep(0.30, 0.52, moisture);
                double& spruce = home.fit[static_cast<int>(Wood::Spruce)];
                spruce = lerpd(spruce, std::max(spruce, 0.9 * wet) * needles + 0.02 * wet, ages);
                for (const Wood w : {Wood::Oak, Wood::Hornbeam, Wood::Hazel, Wood::Beech}) { home.fit[static_cast<int>(w)] *= lerpd(1.0, 1.0 - 0.93 * needles, ages); }
            }
            s.vigour = static_cast<float>(home.vigour);
            // Kinds keep together over some hundred metres, then give way to one another.
            for (int k = 0; k < kWoods; ++k) {
                const double luck = gradientNoise3(d * (radius / 520.0), seed + 11u + static_cast<uint32_t>(k)) + 0.6 * gradientNoise3(d * (radius / 150.0), seed + 21u + static_cast<uint32_t>(k));
                s.fit[k] = static_cast<float>(home.fit[k] * std::exp(lerpd(3.4, 6.0, ages) * luck));
            }
            s.stand = static_cast<float>(standAgeAt(terrain, d));
            s.gap = static_cast<float>(gapNoise(d, radius, seed));
        }
    }
}
} // namespace

std::shared_ptr<const StandSites> standSites(const TerrainModel& terrain, const NodeId& block, int shift, int every) {
    auto land = std::make_shared<StandSites>();
    if (!terrain.nature()) { return land; }
    NodeId one = block; one.level = static_cast<uint8_t>(block.level + shift); one.x <<= shift; one.y <<= shift;
    land->block = block; land->shift = shift; land->across = latticeAcross(nodeEdgeLengthM(one, terrain.radiusM()));
    land->wide = (land->across << shift) + 1 + 2 * kRim;
    land->x0 = static_cast<int64_t>(one.x) * land->across - kRim; land->y0 = static_cast<int64_t>(one.y) * land->across - kRim;
    if (every < 2) { judgeSites(terrain, one.level, *land); return land; }
    // (The wide net lies on points that belong to the whole face as well, so squares that meet read the same ones.)
    StandSites wide = *land;
    const auto below = [every](int64_t a) { return a >= 0 ? a / every : -((-a + every - 1) / every); };
    wide.every = every; wide.x0 = below(land->x0); wide.y0 = below(land->y0);
    wide.wide = static_cast<int>(std::max(below(land->x0 + land->wide - 1) - wide.x0, below(land->y0 + land->wide - 1) - wide.y0)) + 2;
    judgeSites(terrain, one.level, wide);
    land->all.resize(static_cast<size_t>(land->wide) * static_cast<size_t>(land->wide));
    const double radius = terrain.radiusM(), step = 2.0 / static_cast<double>(1ull << one.level) / land->across;
    const uint32_t seed = terrain.params().seed + 9100u;
    for (int j = 0; j < land->wide; ++j) {
        for (int i = 0; i < land->wide; ++i) {
            const int64_t x = land->x0 + i, y = land->y0 + j, a = below(x), b = below(y);
            const float fx = static_cast<float>(x - a * every) / static_cast<float>(every), fy = static_cast<float>(y - b * every) / static_cast<float>(every);
            const auto at = [&](int64_t p, int64_t q) -> const Site& { return wide.all[static_cast<size_t>(q - wide.y0) * static_cast<size_t>(wide.wide) + static_cast<size_t>(p - wide.x0)]; };
            Site& s = land->all[static_cast<size_t>(j) * static_cast<size_t>(land->wide) + static_cast<size_t>(i)];
            const Site &s00 = at(a, b), &s10 = at(a + 1, b), &s01 = at(a, b + 1), &s11 = at(a + 1, b + 1);
            s = between(between(s00, s10, fx), between(s01, s11, fx), fy);
            s.heightM = (s00.heightM * (1.0f - fx) + s10.heightM * fx) * (1.0f - fy) + (s01.heightM * (1.0f - fx) + s11.heightM * fx) * fy;
            s.wet = s00.wet || s10.wet || s01.wet || s11.wet; s.shore = s00.shore || s10.shore || s01.shore || s11.shore;
            // (Gaps are forty metres wide and less, and cheap: they are asked at every point.)
            if (s.wild > 0.0f && (s.cover > 0.0f || s.loose > 0.0f)) {
                const Vec3d d = faceUvToDirection(block.face, -1.0 + step * static_cast<double>(x), -1.0 + step * static_cast<double>(y));
                s.stand = static_cast<float>(standAgeAt(terrain, d)); s.gap = static_cast<float>(gapNoise(d, radius, seed));
            }
        }
    }
    return land;
}

double standAgeAt(const TerrainModel& terrain, const Vec3d& unitDir) {
    const double radius = terrain.radiusM(); const uint32_t seed = terrain.params().seed + 9100u;
    const double storm = gradientNoise3(unitDir * (radius / 430.0), seed + 1u) + 0.55 * gradientNoise3(unitDir * (radius / 130.0), seed + 2u);
    const double age = smoothstep(-0.42, 0.40, storm);
    // (Woods in sight of a settlement are kept woods: none was felled so lately that its poles hide a fifth of the ground where whole crowns are painted.)
    const NatureParams* p = terrain.nature();
    return p && p->trueRoof > 0.0 && p->townWoods > 0.0 && p->lifeToTowns > 0.0 ? lerpd(age, 0.42 + 0.58 * age, p->trueRoof * p->townWoods * (1.0 - terrain.wildAt(unitDir))) : age;
}

double plantedRoofAt(const TerrainModel& terrain, const Vec3d& unitDir, double cover, double temperatureC, double moisture, double slopeDeg, double bankM, double needles, double fineM) {
    if (cover <= 0.0) { return 0.0; }
    const double radius = terrain.radiusM(), ages = terrain.nature() ? terrain.nature()->oldWoods : 0.0, wet = smoothstep(0.30, 0.52, moisture);
    Habitat home = habitatAt(temperatureC, moisture, slopeDeg, bankM);
    double& spruce = home.fit[static_cast<int>(Wood::Spruce)];
    spruce = lerpd(spruce, std::max(spruce, 0.9 * wet) * needles + 0.02 * wet, ages);
    for (const Wood w : {Wood::Oak, Wood::Hornbeam, Wood::Hazel, Wood::Beech}) { home.fit[static_cast<int>(w)] *= lerpd(1.0, 1.0 - 0.93 * needles, ages); }
    const double seen = smoothstep(1.0, 2.5, 430.0 / std::max(fineM, 1.0)), old = seen > 0.0 ? lerpd(0.5, standAgeAt(terrain, unitDir), seen) : 0.5, sees = smoothstep(1.0, 2.5, 46.0 / std::max(fineM, 1.0));
    const double aged = smoothstep(0.45, 0.8, old), gap = aged > 0.0 ? aged * (sees > 0.0 ? lerpd(0.2, gapNoise(unitDir, radius, terrain.params().seed + 9100u), sees) : 0.2) : 0.0;
    const double here = cover * (1.0 - 0.72 * gap), margin = terrain.nature() ? terrain.nature()->woodEdges * (1.0 - smoothstep(0.10, 0.60, cover)) : 0.0, closed = ages * smoothstep(0.35, 0.75, old) * (1.0 - margin);
    const double age = std::clamp(0.14 + 0.72 * old, 0.05, 1.0), grown = 1.0 - std::pow(1.0 - age, 1.7);
    double tall = 0.0, all = 0.0;
    for (int k = 0; k < kWoods; ++k) {
        const double fit = home.fit[k] * lightFor(static_cast<Wood>(k), margin, closed, ages);
        if (fit <= 0.0) { continue; }
        const WoodHabit& habit = habitOf(static_cast<Wood>(k));
        const double high = habit.tallestM * home.vigour * grown, wide = habit.crownShare * high, roof = fit * wide * wide;
        tall += roof * high; all += roof;
    }
    return all > 0.0 ? 0.761 * (1.0 - std::exp(-2.089 * std::pow(here, 1.52) * std::pow(tall / all / 12.0, 1.46))) : 0.0;
}

StandGap standGapAt(const TerrainModel& terrain, const Vec3d& unitDir, double age) {
    const double old = 0.72 * smoothstep(0.45, 0.8, age);
    return old <= 0.0 ? StandGap{} : StandGap{old * gapNoise(unitDir, terrain.radiusM(), terrain.params().seed + 9100u), old * 0.20};
}

void scatterStands(const TerrainModel& terrain, const NodeId& node, std::vector<StandTree>& out, const StandSites* given, bool byNet) {
    if (!terrain.nature()) { return; }
    const double radius = terrain.radiusM(), edge = nodeEdgeLengthM(node, radius);
    const NodeBounds bounds = nodeBounds(node);
    if (terrain.lifeAt(nodeCenterDirection(node)) <= 0.0 && terrain.lifeAt(faceUvToDirection(node.face, bounds.u0, bounds.v0)) <= 0.0
        && terrain.lifeAt(faceUvToDirection(node.face, bounds.u0 + bounds.size, bounds.v0 + bounds.size)) <= 0.0) { return; }
    const uint32_t seed = terrain.params().seed + 9100u;
    const int across = latticeAcross(edge), rim = kRim;
    const double step = bounds.size / across, stepM = edge / across;
    const int64_t gridX = static_cast<int64_t>(node.x) * across, gridY = static_cast<int64_t>(node.y) * across;
    const auto dirOf = [&](double x, double y) { return faceUvToDirection(node.face, -1.0 + step * (static_cast<double>(gridX) + x), -1.0 + step * (static_cast<double>(gridY) + y)); };
    std::shared_ptr<const StandSites> judged;
    const auto covers = [&](const StandSites& s) { return s.across == across && s.block.face == node.face && s.block.level + s.shift == node.level && node.x >> s.shift == s.block.x && node.y >> s.shift == s.block.y; };
    if (!given || !covers(*given)) { judged = standSites(terrain, node, 0); given = judged.get(); }
    const std::vector<Site>& sites = given->all;
    const int wide = given->wide, left = static_cast<int>(gridX - rim - given->x0), low = static_cast<int>(gridY - rim - given->y0), window = across + 1 + 2 * rim;
    const double ages = terrain.nature()->oldWoods;
    bool any = false;
    for (int j = 0; j < window && !any; ++j) {
        for (int i = 0; i < window && !any; ++i) { const Site& s = sites[static_cast<size_t>((low + j) * wide + left + i)]; any = s.wild > 0.0f && (s.cover > 0.0f || s.loose > 0.0f); }
    }
    if (!any) { return; }

    // A chance in every square, also in those just outside, whose trees shade ours.
    const int stems = std::max(1, static_cast<int>(std::lround(edge / (ages > 0.0 ? kDenseStemM : kStemM))));
    const double stemM = edge / stems;
    const int skirt = static_cast<int>(std::ceil(kReachM / stemM)), row = stems + 2 * skirt;
    std::vector<Seedling> young(static_cast<size_t>(row * row));
    const int64_t x0 = static_cast<int64_t>(node.x) * stems, y0 = static_cast<int64_t>(node.y) * stems;
    for (int j = 0; j < row; ++j) {
        for (int i = 0; i < row; ++i) {
            uint64_t state = mix64((static_cast<uint64_t>(x0 + i - skirt) << 32) ^ static_cast<uint64_t>(static_cast<uint32_t>(y0 + j - skirt)))
                ^ mix64((static_cast<uint64_t>(seed) << 16) + static_cast<uint64_t>(node.face) * 131u + node.level);
            Seedling& t = young[static_cast<size_t>(j * row + i)];
            t.x = (i - skirt + 0.04 + 0.92 * lot(state)) * stemM;
            t.y = (j - skirt + 0.04 + 0.92 * lot(state)) * stemM;
            const double chance = lot(state), kind = lot(state), own = lot(state), cohort = lot(state), death = lot(state), light = lot(state);
            t.yaw = lot(state);
            t.variant = static_cast<uint32_t>(lot(state) * 4096.0);
            const double spared = lot(state), thrown = lot(state), aside = lot(state);
            const double fx = std::clamp(t.x / stepM + rim, 0.0, window - 1.001), fy = std::clamp(t.y / stepM + rim, 0.0, window - 1.001);
            const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
            const auto at = [&](int a, int b) -> const Site& { return sites[static_cast<size_t>((low + iy + b) * wide + left + ix + a)]; };
            const Site s = between(between(at(0, 0), at(1, 0), static_cast<float>(fx - ix)), between(at(0, 1), at(1, 1), static_cast<float>(fx - ix)), static_cast<float>(fy - iy));
            const double old = static_cast<double>(s.stand), gap = static_cast<double>(s.gap) * smoothstep(0.45, 0.8, old);
            if (s.wild <= 0.0f || chance >= std::max(static_cast<double>(s.cover) * (1.0 - 0.72 * gap), static_cast<double>(s.loose)) * (1.0 - static_cast<double>(s.rock))) { continue; }
            // (Light lets shrubs and young trees grow: the margin of a wood is a skirt of them.)
            const double margin = terrain.nature()->woodEdges * (1.0 - smoothstep(0.10, 0.60, static_cast<double>(s.cover)));
            // (Beech bears the shade, outgrows the rest and closes the roof: old woods are its own, young and open ones the oak's.)
            const double closed = ages * smoothstep(0.35, 0.75, old) * (1.0 - margin);
            const auto fit = [&](int q) { return static_cast<double>(s.fit[q]) * lightFor(static_cast<Wood>(q), margin, closed, ages); };
            double all = 0.0;
            for (int q = 0; q < kWoods; ++q) { all += fit(q); }
            if (all <= 0.0) { continue; }
            double pick = kind * all;
            int k = 0;
            while (k + 1 < kWoods && pick >= fit(k)) { pick -= fit(k++); }
            t.wood = static_cast<Wood>(k);
            // Most are of the stand's own age. Some came later, a few were spared.
            double age = 0.14 + 0.72 * old + 0.26 * (own - 0.5);
            if (cohort < 0.20) { age *= 0.15 + 0.6 * own; }
            else if (cohort > 0.965) { age = 0.86 + 0.14 * own; }
            if (gap > 0.4) { age *= 0.25 + 0.45 * own; }
            if (margin > 0.0 && cohort < 0.20 + 0.45 * margin && cohort >= 0.20) { age *= 0.30 + 0.65 * own; }
            // Every so often one that is far older than the wood about it: it grew up in the open, thick, wide and low.
            const bool veteran = ages > 0.0 && spared < ages * (0.012 + 0.030 * smoothstep(0.35, 0.8, old)) && s.cover > 0.25f && (t.wood == Wood::Beech || t.wood == Wood::Oak || t.wood == Wood::Hornbeam);
            if (veteran) {
                age = 0.92 + 0.08 * own;
                if (t.wood == Wood::Oak && fit(static_cast<int>(Wood::Beech)) > 0.0) { t.wood = Wood::Beech; }
            }
            // And one that stands alone in the grass has had light on every side all its life: broad and low, never a pole out of the wood.
            const bool free = ages > 0.0 && !veteran && age > 0.35 && static_cast<double>(s.cover) < 0.10 + 0.22 * aside && (t.wood == Wood::Beech || t.wood == Wood::Oak || t.wood == Wood::Hornbeam);
            if (free && t.wood == Wood::Oak && own < 0.75) { t.wood = Wood::Hornbeam; }
            t.age = std::clamp(age, 0.05, 1.0);
            const WoodHabit& habit = habitOf(t.wood);
            const double edgeOfWood = 0.72 + 0.28 * smoothstep(0.25, 0.75, static_cast<double>(s.cover));
            t.heightM = habit.tallestM * static_cast<double>(s.vigour) * edgeOfWood * (1.0 - std::pow(1.0 - t.age, 1.7)) * (0.90 + 0.20 * light);
            if (t.heightM < 0.7) { continue; }
            if (veteran) { t.heightM *= 0.86; }
            t.r = std::min((veteran || free ? 0.36 : (1.0 + 0.22 * ages) * habit.crownShare * (1.25 - 0.35 * smoothstep(0.35, 0.9, static_cast<double>(s.cover)))) * t.heightM, ages > 0.0 ? 0.5 * kReachM : 5.5);
            t.rank = t.heightM * (0.86 + 0.28 * own);
            if (veteran) { t.rank = 100.0 + own; }
            t.dead = death < 0.012 + 0.045 * smoothstep(0.72, 1.0, t.age) && t.heightM > 7.0;
            // In old stands and in their gaps some lie where the last great wind threw them, all much the same way.
            if (thrown < ages * (0.016 * smoothstep(0.45, 0.85, old) + 0.075 * gap) && t.wood != Wood::Hazel && t.wood != Wood::Juniper) {
                t.age = std::max(t.age, 0.45 + 0.4 * own);
                t.heightM = std::max(t.heightM, habit.tallestM * static_cast<double>(s.vigour) * (0.55 + 0.3 * own));
                if (t.heightM > 8.0) {
                    // (The storm is that of the pits and mounds, bumpsAt. All of it is taken from the place, so that every node finds it lying alike.)
                    const double gx = t.x / stepM, gy = t.y / stepM, turn = 1.1 * (aside - 0.5), c = std::cos(turn), q = std::sin(turn);
                    const Vec3d root = dirOf(gx, gy), storm = normalized(cross(root, Vec3d(0.31, 0.22, 0.925)));
                    const double stormX = dot(storm, normalized(dirOf(gx + 1.0, gy) - root)), stormY = dot(storm, normalized(dirOf(gx, gy + 1.0) - root));
                    t.dead = t.fallen = true; t.r = 0.5; t.rank = 1.0e3 + own;
                    t.fallX = stormX * c - stormY * q; t.fallY = stormX * q + stormY * c;
                    const double n = std::max(1.0e-6, std::hypot(t.fallX, t.fallY));
                    t.fallX /= n; t.fallY /= n;
                }
            }
            t.bears = light < 0.55 * habit.shade * (1.0 - 0.5 * static_cast<double>(s.cover));
            t.here = true;
        }
    }
    std::vector<uint32_t> tallest;
    for (uint32_t k = 0; k < young.size(); ++k) { if (young[k].here) { tallest.push_back(k); } }
    std::sort(tallest.begin(), tallest.end(), [&](uint32_t a, uint32_t b) { return young[a].rank != young[b].rank ? young[a].rank > young[b].rank : a < b; });
    for (const uint32_t k : tallest) {
        Seedling& t = young[k];
        const int i = static_cast<int>(k) % row, j = static_cast<int>(k) / row;
        t.stands = true;
        for (int b = std::max(0, j - skirt); t.stands && b <= std::min(row - 1, j + skirt); ++b) {
            for (int a = std::max(0, i - skirt); a <= std::min(row - 1, i + skirt); ++a) {
                const Seedling& o = young[static_cast<size_t>(b * row + a)];
                if (!o.stands || &o == &t) { continue; }
                if (o.fallen) { // (nothing old grows through a trunk that lies there)
                    const double dx = t.x - o.x, dy = t.y - o.y, along = std::clamp(dx * o.fallX + dy * o.fallY, 0.0, std::min(0.8 * o.heightM, kReachM - stemM));
                    if (std::hypot(dx - along * o.fallX, dy - along * o.fallY) < (t.fallen ? 3.0 : 0.9)) { t.stands = false; break; }
                    continue;
                }
                if (t.fallen) { continue; }
                // (Crowns of a closed wood reach into one another. At 0.78 of their reach a third of the sky was covered, where a real wood covers four fifths.)
                const double apart = t.bears ? 0.42 * o.r + 0.20 * t.r : lerpd(0.78, 0.60, ages) * (o.r + t.r);
                if ((o.x - t.x) * (o.x - t.x) + (o.y - t.y) * (o.y - t.y) < apart * apart) { t.stands = false; break; }
            }
        }
        if (!t.stands || i < skirt || j < skirt || i >= skirt + stems || j >= skirt + stems) { continue; }
        const Vec3d d = dirOf(t.x / stepM, t.y / stepM);
        if (!standsRule(terrain, d)) { continue; }
        double footM = 0.0; bool read = false;
        if (byNet && !t.fallen) {
            const double fx = std::clamp(t.x / stepM + rim, 0.0, window - 1.001), fy = std::clamp(t.y / stepM + rim, 0.0, window - 1.001);
            const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
            const auto at = [&](int a, int b) -> const Site& { return sites[static_cast<size_t>((low + iy + b) * wide + left + ix + a)]; };
            if (!at(0, 0).shore && !at(1, 0).shore && !at(0, 1).shore && !at(1, 1).shore) {
                footM = lerpd(lerpd(at(0, 0).heightM, at(1, 0).heightM, fx - ix), lerpd(at(0, 1).heightM, at(1, 1).heightM, fx - ix), fy - iy); read = true;
            }
        }
        if (!read) {
            const TerrainSample s = terrain.sampleAt(d);
            if (s.underWater() || heightAboveWaterM(s) < 0.35) { continue; }
            footM = s.heightM;
        }
        StandTree tree;
        tree.at.position = d * (radius + footM);
        tree.at.up = toFloat(d);
        tree.at.yawRad = static_cast<float>(t.yaw * 2.0 * kPi);
        tree.at.variant = std::min(t.variant, 4095u);
        tree.wood = t.wood;
        tree.heightM = static_cast<float>(t.heightM);
        tree.age = static_cast<float>(t.age);
        tree.crownM = static_cast<float>(t.r);
        tree.dead = t.dead;
        if (t.fallen) {
            // It lies on the ground at two thirds of its length, not along the level.
            const double farM = 0.66 * t.heightM;
            const Vec3d on = dirOf((t.x + t.fallX * farM) / stepM, (t.y + t.fallY * farM) / stepM);
            const TerrainSample there = terrain.sampleAt(on);
            const Vec3d to = normalized(on * (radius + there.heightM) - tree.at.position);
            if (there.underWater() || dot(to, d) > 0.55 || dot(to, d) < -0.45) { continue; } // (off a cliff, or against one)
            tree.fallen = true;
            tree.fallTo = toFloat(to);
        }
        out.push_back(tree);
    }
}

void scatterWoodClumps(const TerrainModel& terrain, const NodeId& block, int pieces, int points, std::vector<WoodClump>& out) {
    if (!terrain.nature() || pieces < 1 || points < 1) { return; }
    // The very rules by which the single trees are planted, on a coarser grid of the same places: a clearing or a wood's edge stays where it is.
    StandSites land;
    land.block = block; land.shift = 0; land.across = pieces * points; land.wide = land.across + 1 + 2 * kRim;
    land.x0 = static_cast<int64_t>(block.x) * land.across - kRim; land.y0 = static_cast<int64_t>(block.y) * land.across - kRim;
    judgeSites(terrain, block.level, land);
    const NodeBounds bounds = nodeBounds(block);
    const double radius = terrain.radiusM(), pieceM = nodeEdgeLengthM(block, radius) / pieces, uv = bounds.size / pieces;
    for (int j = 0; j < pieces; ++j) {
        for (int i = 0; i < pieces; ++i) {
            double cover = 0.0, needles = 0.0, weight = 0.0; bool wild = true; int wet = 0;
            const auto site = [&](int a, int b) -> const Site& { return land.all[static_cast<size_t>((kRim + j * points + b) * land.wide + kRim + i * points + a)]; };
            for (int b = 0; b <= points; ++b) {
                for (int a = 0; a <= points; ++a) {
                    const Site& s = site(a, b);
                    wild = wild && s.wild >= 1.0f; wet += s.wet;
                    const double gap = static_cast<double>(s.gap) * smoothstep(0.45, 0.8, static_cast<double>(s.stand));
                    const double here = std::max(static_cast<double>(s.cover) * (1.0 - 0.72 * gap), static_cast<double>(s.loose)) * (1.0 - static_cast<double>(s.rock));
                    double all = 0.0; for (const float f : s.fit) { all += static_cast<double>(f); }
                    cover += here;
                    if (all > 0.0) { needles += here * static_cast<double>(s.fit[static_cast<int>(Wood::Spruce)] + s.fit[static_cast<int>(Wood::Juniper)]) / all; weight += here; }
                }
            }
            const int count = (points + 1) * (points + 1);
            cover /= count;
            if (!wild || wet * 3 > count || cover < 0.01) { continue; } // (land of the settlements keeps the older trees)
            uint64_t state = mix64((static_cast<uint64_t>(block.x) * static_cast<uint64_t>(pieces) + static_cast<uint64_t>(i)) << 32 ^ (static_cast<uint64_t>(block.y) * static_cast<uint64_t>(pieces) + static_cast<uint64_t>(j)))
                ^ mix64(static_cast<uint64_t>(block.face) * 977u + block.level);
            // So many closed, open and empty pieces that together they cover what the trees do.
            // (Of the roof, not of the chance of a tree: grown crowns stand over one another, and where every place has its tree two thirds are roofed. Measured by clump_check.)
            constexpr double kOpen = 0.20, kFull = 0.66, kAt[] = {0.0, 0.15, 0.30, 0.50, 0.70, 0.90, 1.0}, kRoof[] = {0.0, 0.13, 0.29, 0.44, 0.59, 0.66, 0.66};
            double roof = kFull;
            for (int k = 1; k < 7; ++k) { if (cover <= kAt[k]) { roof = lerpd(kRoof[k - 1], kRoof[k], (cover - kAt[k - 1]) / (kAt[k] - kAt[k - 1])); break; } }
            const double chance = lot(state);
            WoodClump clump; clump.cover = static_cast<float>(cover);
            if (roof > kOpen) { clump.closed = chance < (roof - kOpen) / (kFull - kOpen); }
            else if (chance >= roof / kOpen) { continue; }
            const double share = saturate((weight > 0.0 ? needles / weight : 0.0) + 0.16 * (lot(state) - 0.5));
            clump.wood = share < 0.20 ? 0 : share > 0.75 ? 2 : 1;
            clump.variant = static_cast<uint8_t>(std::min(255.0, 256.0 * lot(state)));
            const Site &p = site(0, 0), &q = site(points, 0), &r = site(0, points), &s = site(points, points);
            const Vec3d d = faceUvToDirection(block.face, bounds.u0 + (i + 0.5) * uv, bounds.v0 + (j + 0.5) * uv);
            const Vec3d du = normalized(faceUvToDirection(block.face, bounds.u0 + (i + 1.0) * uv, bounds.v0 + (j + 0.5) * uv) - d);
            const Vec3d across = normalized(du - d * dot(du, d)), along = cross(d, across);
            double h = 0.25 * (static_cast<double>(p.heightM) + static_cast<double>(q.heightM) + static_cast<double>(r.heightM) + static_cast<double>(s.heightM));
            const Vec3d dv = normalized(faceUvToDirection(block.face, bounds.u0 + (i + 0.5) * uv, bounds.v0 + (j + 1.0) * uv) - d);
            const double turn = dot(dv, along) < 0.0 ? -1.0 : 1.0;
            const double gx = (static_cast<double>(q.heightM + s.heightM) - static_cast<double>(p.heightM + r.heightM)) / (2.0 * pieceM);
            const double gy = turn * (static_cast<double>(r.heightM + s.heightM) - static_cast<double>(p.heightM + q.heightM)) / (2.0 * pieceM);
            if (points % 2 == 0) { h = 0.5 * h + 0.5 * static_cast<double>(site(points / 2, points / 2).heightM); }
            const double slope = std::atan(std::hypot(gx, gy)) * 180.0 / kPi;
            clump.slope = static_cast<uint8_t>(slope < 5.0 ? 0 : slope < 15.0 ? 1 : slope < 25.0 ? 2 : 3);
            clump.position = d * (radius + h);
            clump.up = toFloat(d);
            // Level pieces lie edge to edge; on a slope +X of the piece points downhill.
            const Vec3d ahead = clump.slope == 0 ? (clump.variant & 1 ? across : along) * (clump.variant & 2 ? 1.0 : -1.0) : normalized(across * -gx + along * -gy);
            clump.ahead = toFloat(ahead);
            out.push_back(clump);
        }
    }
}

void scatterGroves(const TerrainModel& terrain, const NodeId& block, int pieces, std::vector<GrovePlace>& out) {
    if (!terrain.nature() || pieces < 1) { return; }
    // The rules by which the single trees are planted, asked once at every corner of a patch: a clearing or a wood's edge stays where it is.
    StandSites land;
    land.block = block; land.shift = 0; land.across = pieces; land.wide = pieces + 1 + 2 * kRim;
    land.x0 = static_cast<int64_t>(block.x) * pieces - kRim; land.y0 = static_cast<int64_t>(block.y) * pieces - kRim;
    judgeSites(terrain, block.level, land);
    const NodeBounds bounds = nodeBounds(block);
    const double radius = terrain.radiusM(), pieceM = nodeEdgeLengthM(block, radius) / pieces, uv = bounds.size / pieces, ages = terrain.nature()->oldWoods;
    for (int j = 0; j < pieces; ++j) {
        for (int i = 0; i < pieces; ++i) {
            const auto site = [&](int a, int b) -> const Site& { return land.all[static_cast<size_t>((kRim + j + b) * land.wide + kRim + i + a)]; };
            double cover = 0.0, tall = 0.0, all = 0.0, much[kWoods] = {}; bool wild = true; int wet = 0;
            for (int q = 0; q < 4; ++q) {
                const Site& s = site(q & 1, q >> 1);
                wild = wild && s.wild >= 1.0f; wet += s.wet;
                const double old = static_cast<double>(s.stand), gap = static_cast<double>(s.gap) * smoothstep(0.45, 0.8, old);
                const double here = std::max(static_cast<double>(s.cover) * (1.0 - 0.72 * gap), static_cast<double>(s.loose)) * (1.0 - static_cast<double>(s.rock));
                cover += 0.25 * here;
                const double margin = terrain.nature()->woodEdges * (1.0 - smoothstep(0.10, 0.60, static_cast<double>(s.cover))), closed = ages * smoothstep(0.35, 0.75, old) * (1.0 - margin);
                const double age = std::clamp(0.14 + 0.72 * old, 0.05, 1.0);
                double fits[kWoods], sum = 0.0;
                for (int k = 0; k < kWoods; ++k) { fits[k] = static_cast<double>(s.fit[k]) * lightFor(static_cast<Wood>(k), margin, closed, ages); sum += fits[k]; }
                if (sum <= 0.0) { continue; }
                for (int k = 0; k < kWoods; ++k) {
                    const WoodHabit& habit = habitOf(static_cast<Wood>(k));
                    const double high = habit.tallestM * static_cast<double>(s.vigour) * (1.0 - std::pow(1.0 - age, 1.7)), wide = habit.crownShare * high;
                    const double roof = here * fits[k] / sum * wide * wide;
                    much[k] += roof; tall += roof * high; all += roof;
                }
            }
            if (!wild || wet > 1 || cover < 0.01 || all <= 0.0) { continue; } // (land of the settlements keeps the older trees)
            GrovePlace one;
            // (Of the roof, not of the chance of a tree: small trees roof little, great ones stand over one another. Fitted to 260 planted places by grove_check.)
            one.tallM = static_cast<float>(tall / all);
            const double roof = 0.761 * (1.0 - std::exp(-2.089 * std::pow(cover, 1.52) * std::pow(static_cast<double>(one.tallM) / 12.0, 1.46)));
            one.roof = static_cast<float>(roof);
            const auto share = [&](Wood w) { return much[static_cast<int>(w)] / all; };
            const double shares[5] = {share(Wood::Spruce), share(Wood::Oak), share(Wood::Hornbeam) + share(Wood::Beech), share(Wood::Hazel), share(Wood::Juniper)};
            for (int k = 0; k < 5; ++k) { one.share[k] = static_cast<float>(shares[k]); }
            one.lot = static_cast<uint32_t>(mix64(((static_cast<uint64_t>(block.x) * static_cast<uint64_t>(pieces) + static_cast<uint64_t>(i)) << 32 ^ (static_cast<uint64_t>(block.y) * static_cast<uint64_t>(pieces) + static_cast<uint64_t>(j)))
                ^ mix64(static_cast<uint64_t>(block.face) * 977u + block.level)) >> 32);
            Vec3d at[4]; Vec3d middle(0, 0, 0);
            for (int q = 0; q < 4; ++q) {
                at[q] = faceUvToDirection(block.face, bounds.u0 + (i + (q & 1)) * uv, bounds.v0 + (j + (q >> 1)) * uv) * (radius + static_cast<double>(site(q & 1, q >> 1).heightM));
                middle = middle + at[q] * 0.25;
            }
            // It lies on the land as a whole and leans with it: seen from kilometres away nobody sees a trunk lean, but a gap under a wood's edge.
            const Vec3d d = normalized(middle), over = (at[1] + at[3] - at[0] - at[2]) * 0.5, up = (at[2] + at[3] - at[0] - at[1]) * 0.5;
            Vec3d face = normalized(cross(over, up)); if (dot(face, d) < 0.0) { face = face * -1.0; }
            one.position = middle; one.up = toFloat(face); one.ahead = toFloat(normalized(over - face * dot(over, face)));
            one.wide = static_cast<float>(std::clamp(0.5 * (length(over) + length(up)) / pieceM, 0.9, 1.25));
            out.push_back(one);
        }
    }
}

} // namespace planet
