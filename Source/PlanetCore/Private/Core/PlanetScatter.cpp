#include "PlanetScatter.h"
#include "PlanetStands.h"

#include "PlanetCubeSphere.h"
#include "PlanetForest.h"
#include "PlanetNoise.h"
#include "PlanetSurface.h"

#include <algorithm>
#include <cmath>

namespace planet {

namespace {

constexpr int kMaxScatterCellsPerSide = 256;
constexpr double kForestSlopeLimitDeg = 22.0;
constexpr double kWildForestSlopeLimitDeg = 37.0; // in the open country woods climb a mountain's flanks

// Never spawn trees or ground-cover inside an excavated open-pit quarry (e.g., Deepvein Gorge -144 m pit).
bool isInsideExcavatedPit(const TerrainModel& terrain, const Vec3d& unitDir) {
    const double r = terrain.radiusM();
    for (const TerrainModel::Site& site : terrain.sites()) {
        if (site.pitDepthM > 0.0 && site.pitOuterHalfM > 0.0) {
            const Vec3d delta = (unitDir - site.dir) * r;
            const double cheb = std::max(std::abs(dot(delta, site.north)), std::abs(dot(delta, site.east)));
            if (cheb < site.pitOuterHalfM + 4.0) {
                return true;
            }
        }
    }
    return false;
}

// Small repeatable random stream for one candidate.
struct ScatterRandom {
    uint64_t state;

    double next() {
        state = mix64(state);
        return hashToUnit(state);
    }
};

} // namespace

int levelForEdgeLength(double radiusM, double targetEdgeM) {
    const double faceEdge = radiusM * (kPi / 2.0);
    int best = 0;
    double bestError = std::fabs(faceEdge - targetEdgeM);
    for (int level = 1; level <= kMaxQuadtreeLevel; ++level) {
        const double edge = faceEdge / static_cast<double>(1ull << level);
        const double error = std::fabs(edge - targetEdgeM);
        if (error < bestError) {
            bestError = error;
            best = level;
        }
    }
    return best;
}

ScatterLayer forestLayer() {
    ScatterLayer layer;
    layer.layerId = 1;
    layer.forest = true;
    return layer;
}

double heightAboveWaterM(const TerrainSample& sample) {
    return sample.waterHeightM > kNoWaterM * 0.5 ? sample.heightM - sample.waterHeightM : sample.heightM;
}

static double builtForestCover(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample,
                               double slopeDeg, double woodlandSlopeDeg, const Climate* knownClimate, const BiomeSample* knownBiome);

// Woods of the open country. A wood stands where the water balance lets it: rain, the damp of valleys, the
// shade of slopes turned from the sun, less for steep, thin or cold ground. Chance (fire, wind, grazing)
// only moves the edge, by the same share at every size, so edges are ragged rather than round.
// Seen coarsely (fineM), patches too small to show give the share they cover instead of a speckle.
double wildWoods(const TerrainModel& terrain, const Vec3d& dir, const TerrainSample& sample, double slopeDeg, const Climate& climate, double fineM, double* lean) {
    if (lean) { *lean = -1.0; }
    // (Where the settlements stand on older land: no wood up to the houses, the pads and the way in to them.)
    const double clear = terrain.nature()->lifeToTowns > 0.0 && terrain.wildAt(dir) < 1.0 ? terrain.woodsClearOfTownAt(dir) : 1.0;
    if (clear <= 0.0) { return 0.0; }
    const double r = terrain.radiusM();
    const uint32_t seed = terrain.params().seed + 7300u;
    NatureSample land = terrain.natureAt(dir, 400.0);
    double beside = 0.35 * (1.0 - smoothstep(10.0, 155.0, sample.bankM()));
    const double shares = terrain.nature()->farShares > 0.0 ? terrain.nature()->farShares * smoothstep(500.0, 1000.0, fineM) : 0.0;
    double wet[9]; int asked = 0;
    if (shares > 0.0) {
        // (One texel of the map under the middle said for kilometres whether a stream runs here: round blots of wood in a row, from orbit.)
        beside *= 1.0 - shares * (1.0 - std::min(1.0, 200.0 / fineM));
        const Vec3d side = normalized(cross(std::fabs(dir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), dir)), ahead = cross(dir, side);
        for (; asked < 9; ++asked) { wet[asked] = terrain.natureAt(normalized(dir + (side * (asked % 3 - 1.0) + ahead * (asked / 3 - 1.0)) * (fineM / (3.0 * r))), 400.0).flow; }
        for (double& one : wet) { one = 0.75 * shares * (one - land.flow); }
    }
    const double cold = climate.temperatureC;
    const double hardship = 1.0 - smoothstep(-1.5, 5.0, cold), heat = smoothstep(24.0, 34.0, cold);
    const double steep = std::tan(std::min(slopeDeg, 60.0) * kPi / 180.0);
    const Vec3d pole(0.0, 0.0, dir.z >= 0.0 ? 1.0 : -1.0);
    const double shade = clampd(-3.0 * dot(land.uphill, pole), -1.0, 1.0); // (uphill away from the pole: the face looks at it)
    double site = 2.6 * (climate.moisture - 0.47) + 0.75 * (land.flow - 0.30) + 0.34 * shade + 0.25 * smoothstep(0.02, 0.12, land.rugged)
                - 1.5 * hardship * hardship - 1.1 * hardship - 0.5 * heat * (1.0 - climate.moisture) - 0.55 * smoothstep(0.42, 0.72, steep)
                + beside;
    // Round the settlements the dry coast was wooded country, and stays so: along the rivers and on the hills behind it. The plain by the sea lies open.
    if (const double kept = terrain.nature()->townWoods * (terrain.nature()->lifeToTowns > 0.0 ? 1.0 - terrain.wildAt(dir) : 0.0); kept > 0.0) {
        const double hills = std::max(smoothstep(0.015, 0.07, land.rugged), smoothstep(35.0, 110.0, sample.heightM)), valley = smoothstep(0.30, 0.62, land.flow);
        const double plain = (1.0 - hills) * (1.0 - smoothstep(12.0, 45.0, sample.heightM)) * (1.0 - valley), dry = 1.0 - smoothstep(0.43, 0.462, climate.moisture);
        site += kept * ((3.0 * std::max(0.0, 0.462 - climate.moisture) + dry * (0.18 * hills + 0.50 * valley)) * (1.0 - plain) - 0.30 * plain * dry);
    }
    if (terrain.nature()->groves > 0.0 && site < 0.42 && fineM < 250.0 && slopeDeg < 14.0) {
        if (const double grove = terrain.groveAt(dir) * (1.0 - smoothstep(80.0, 250.0, fineM)); grove > 0.0) { site = lerpd(site, 0.42, grove); }
    }
    if (site < -0.75 && shares <= 0.0) { return 0.0; }
    const Landform form = terrain.landformAt(dir, std::max(fineM, 30.0)); // (young lava has no soil for a tree)
    site -= 1.6 * form.lava * (0.35 + 0.65 * form.fresh) + 1.2 * form.cone;
    // Bend the ground a little before asking chance, larger patches bending the smaller ones.
    const auto seen = [fineM](double wide) { return smoothstep(1.0, 2.5, wide / std::max(fineM, 0.01)); };
    const double s1 = seen(4100.0), s2 = seen(1300.0);
    const double w1 = s1 > 0.0 ? s1 * gradientNoise3(dir * (r / 4100.0), seed) : 0.0, w2 = s2 > 0.0 ? s2 * gradientNoise3(dir * (r / 1300.0), seed + 1u) : 0.0;
    double hidden = 0.62 * 0.62 * (1.0 - s1) + 0.52 * 0.52 * (1.0 - s2);
    const Vec3d bent = dir + Vec3d(w1 + 0.5 * w2, w2 - 0.6 * w1, 0.7 * w1 - w2) * (280.0 / r);
    double chance = 0.62 * w1 + 0.52 * w2, much = 0.46;
    double wide = 560.0;
    for (uint32_t i = 2; i < 7u; ++i) {
        const double s = seen(wide);
        if (s > 0.0) { chance += s * much * gradientNoise3(bent * (r / wide), seed + i); }
        hidden += much * much * (1.0 - s);
        much *= 0.80;
        wide *= 0.42;
    }
    // Between four kilometres and the breadth of a climate the rules above have nothing to say, and from orbit one saw the two sizes they know. (Dry country gives some of its single copses; no wood grows thinner.)
    if (const double woven = terrain.nature()->wovenWoods; woven > 0.0) {
        const Vec3d q = dir + Vec3d(gradientNoise3(dir * (r / 61000.0), seed + 31u), gradientNoise3(dir * (r / 61000.0), seed + 32u), gradientNoise3(dir * (r / 61000.0), seed + 33u)) * (21000.0 / r)
                            + Vec3d(gradientNoise3(dir * (r / 17000.0), seed + 34u), gradientNoise3(dir * (r / 17000.0), seed + 35u), gradientNoise3(dir * (r / 17000.0), seed + 36u)) * (6500.0 / r);
        double size = 9100.0, part = 0.40, gain = 0.0; for (uint32_t i = 0; i < 4u; ++i) { const double s = seen(size); if (s > 0.0) { gain += s * part * gradientNoise3(q * (r / size), seed + 41u + i); } hidden += woven * part * part * (1.0 - s); size *= 2.13; part *= 1.10; }
        chance += woven * (gain > 0.0 ? 1.35 * gain : gain * (1.0 - smoothstep(-0.30, 0.02, site))); // (good wooded country loses none of its wood to this)
    }
    const double blur = 0.42 * std::sqrt(hidden);
    double cover = smoothstep(-0.10 - blur, 0.16 + blur, site + 0.95 * chance), stays = 1.0 - smoothstep(29.0, kWildForestSlopeLimitDeg, slopeDeg);
    if (const double far = terrain.nature()->farShares > 0.0 ? terrain.nature()->farShares * smoothstep(15.0, 70.0, fineM) : 0.0; far > 0.0) {
        // Each share of the ground by its own slope and its own water, then the mean: wood on the valley floors and the gentler flanks, none on the walls between.
        double inside[4], mean = 0.0; slopesInside(steep, land.rugged, fineM, inside);
        const double given = site + 0.95 * chance + 0.55 * smoothstep(0.42, 0.72, steep); const int waters = asked > 0 ? 9 : 1;
        for (const double slope : inside) {
            const double holds = 1.0 - smoothstep(29.0, kWildForestSlopeLimitDeg, std::atan(slope) * 180.0 / kPi), at = given - 0.55 * smoothstep(0.42, 0.72, slope); if (holds <= 0.0) { continue; }
            for (int k = 0; k < waters; ++k) { mean += holds * smoothstep(-0.10 - blur, 0.16 + blur, at + (asked > 0 ? wet[k] : 0.0)) / (4.0 * waters); }
        }
        cover = lerpd(cover, mean, far); stays = lerpd(stays, 1.0, far);
    }
    if (lean) { *lean = site + 0.95 * chance; }
    // However good the ground, a wood has clearings, from a few trees' width to a kilometre: wind, fire and old age see to that.
    // (Without them the wettest country is one even roof to the horizon.)
    if (cover > 0.0) {
        double fell = 0.0, part = 0.66, across = 1500.0, first = seen(across), lost = 0.0;
        for (uint32_t i = 0; i < 5u; ++i) {
            const double s = seen(across);
            if (s > 0.0) { fell += s * part * gradientNoise3(bent * (r / across), seed + 11u + i); }
            lost += part * part * (1.0 - s); part *= 0.72; across *= 0.38;
        }
        const double soft = 0.05 + 0.3 * std::sqrt(lost);
        // (Where the lie of the land leaves a country open its clearings are wider and more, and run into one another; the wood keeps its ragged edge.)
        const double open = terrain.nature()->woodCountry > 0.0 ? woodCountryAt(terrain, dir, fineM).open : 0.0, from = 0.25 - 0.62 * open;
        cover *= 1.0 - lerpd(lerpd(0.07, 0.80, std::pow(open, 1.2)), lerpd(0.82, 0.94, open) * smoothstep(from - soft, from + soft, fell), first);
    }
    // Rubble that still moves carries no trees, nor do raw crests.
    cover *= 1.0 - 0.85 * smoothstep(0.35, 0.75, static_cast<double>(sample.talusMask)) * smoothstep(0.30, 0.55, steep);
    cover *= 1.0 - 0.7 * smoothstep(0.62, 0.90, static_cast<double>(sample.wearMask)) * smoothstep(0.25, 0.55, steep);
    cover *= stays;
    if (lean && clear < 1.0) { *lean = std::min(*lean, lerpd(-1.0, *lean, clear)); }
    return cover * clear * smoothstep(1.4, 4.0, sample.heightM) * smoothstep(0.35, 1.3, heightAboveWaterM(sample));
}

static double forestCover(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample,
                          double slopeDeg, double woodlandSlopeDeg, const Climate* knownClimate = nullptr,
                          const BiomeSample* knownBiome = nullptr, double fineM = 0.0) {
    if (isInsideExcavatedPit(terrain, unitDir)) {
        return 0.0;
    }
    const double above = heightAboveWaterM(sample);
    if (sample.heightM < 1.2 || above < 0.3 || slopeDeg >= kWildForestSlopeLimitDeg) {
        return 0.0;
    }
    const double wild = terrain.nature() ? terrain.lifeAt(unitDir) : 0.0;
    if (wild > 0.0) {
        const Climate here = knownClimate ? *knownClimate : terrain.climateAt(unitDir, sample.heightM);
        const double woods = wildWoods(terrain, unitDir, sample, slopeDeg, here, fineM);
        if (wild >= 1.0) { return woods; }
        return lerpd(builtForestCover(terrain, unitDir, sample, slopeDeg, woodlandSlopeDeg, &here, knownBiome), woods, wild);
    }
    return builtForestCover(terrain, unitDir, sample, slopeDeg, woodlandSlopeDeg, knownClimate, knownBiome);
}

static double builtForestCover(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample,
                               double slopeDeg, double woodlandSlopeDeg, const Climate* knownClimate, const BiomeSample* knownBiome) {
    const double above = heightAboveWaterM(sample);
    if (slopeDeg >= kForestSlopeLimitDeg) { return 0.0; }
    // Foliage and native regional trees continue organically up to and through built locations;
    // individual physical buildings, landing pads, and walkways clear their tight footprints via
    // APlanetActor::AddClearing() rather than stripping a huge bald disc around the whole site.
    const Climate climate = knownClimate ? *knownClimate : terrain.climateAt(unitDir, sample.heightM);
    const bool alpineWorld = terrain.params().terrainKind == EPlanetTerrainKind::Alpine;
    // Boreal conifers on cold Alpine worlds thrive well below freezing down into snow-blanketed
    // valleys and lower mountain slopes, while Earthlike temperate treelines stay unchanged.
    const double coldMinC = alpineWorld ? -12.0 : -1.0;
    const double coldFullC = alpineWorld ? -4.5 : 5.5;
    const double suited = smoothstep(0.20, 0.50, climate.moisture) * smoothstep(coldMinC, coldFullC, climate.temperatureC) *
                          (1.0 - smoothstep(33.0, 41.0, climate.temperatureC));
    // Trees follow rivers and lakeshores into drier or open valley country.
    const double riverside = 1.0 - smoothstep(18.0, 320.0, sample.riverDistanceM);
    if (suited <= 0.0 && riverside <= 0.0) {
        return 0.0;
    }

    const BiomeSample biome = knownBiome ? *knownBiome :
        terrain.biomeAt(unitDir, sample.heightM, woodlandSlopeDeg, sample.mountain, climate);
    const double r = terrain.radiusM();
    const uint32_t seed = terrain.params().seed + 7000u;
    const double localEdge = 0.55 * gradientNoise3(unitDir * (r / 640.0), seed + 2u) +
                             0.30 * gradientNoise3(unitDir * (r / 180.0), seed + 3u) +
                             0.15 * gradientNoise3(unitDir * (r / 65.0), seed + 4u);

    // Coherent regional biome provinces: sweeping open grassland valleys stay clear (0..0.05)
    // while moist valley flanks, foothills and woodland provinces form dense cohesive forests
    // with organic treelines.
    const double provinceWood = suited * (biome.woodland * 1.38 + 0.34 * localEdge);
    const double galleryWood = riverside * (0.46 + 0.34 * suited + 0.24 * localEdge) *
                               smoothstep(coldMinC, alpineWorld ? -5.0 : 5.0, climate.temperatureC);
    // Occasional picturesque small meadow copses / hedgerow groves dotting wide open valleys.
    double ragged = 0.0; const double hillWood = terrain.hillWoodAt(unitDir, ragged);
    double field = gradientNoise3(unitDir * (r / 210.0), seed + 88u);
    // (One smooth noise cut at one height makes ovals. A copse runs along a hedge or a ditch, frays, has gaps and sends single trees ahead.)
    if (ragged > 0.0) {
        const Vec3d drawn = unitDir * (r / 330.0) + Vec3d(gradientNoise3(unitDir * (r / 260.0), seed + 101u), gradientNoise3(unitDir * (r / 260.0), seed + 102u), gradientNoise3(unitDir * (r / 260.0), seed + 103u)) * 0.55;
        const double torn = 0.80 * gradientNoise3(drawn, seed + 88u) + 0.34 * gradientNoise3(unitDir * (r / 105.0), seed + 104u) + 0.28 * gradientNoise3(unitDir * (r / 44.0), seed + 105u) + 0.18 * gradientNoise3(unitDir * (r / 19.0), seed + 106u);
        field = lerpd(field, torn, ragged);
    }
    const double copse = suited * smoothstep(0.22, 0.41, field) *
                         smoothstep(0.02, 0.27, gradientNoise3(unitDir * (r / 1550.0), seed + 92u)) * 0.88;
    // Trees also climb gently up moist Lidar hydraulic-flow ravines and swales.
    const double gullyForest =
        suited * smoothstep(0.28, 0.72, static_cast<double>(sample.flowMask)) *
        (1.0 - smoothstep(14.0, 22.0, slopeDeg)) * 0.62;
    double raw = provinceWood > galleryWood ? provinceWood : galleryWood;
    raw = raw > copse ? raw : copse;
    raw = raw > gullyForest ? raw : gullyForest;
    raw = std::max(raw, 0.86 * suited * hillWood);
    double cover = smoothstep(0.28, 0.78, raw);
    // Trees hug valleys, riverbanks, and gentle lower aprons, staying completely off steep rocky
    // mountainsides, active scree aprons, and wind-scoured exposed rock crests.
    cover *= 1.0 - smoothstep(13.5 + 3.0 * (1.0 - biome.highlandRock), 22.0, slopeDeg);
    cover *= 1.0 - smoothstep(0.16, 0.34, sample.mountain) * smoothstep(9.0, 17.0, slopeDeg);
    if (sample.stampWeight > 0.0f) {
        const double ridgeWear = smoothstep(0.54, 0.84, static_cast<double>(sample.wearMask)) *
                                 smoothstep(7.0, 18.0, slopeDeg);
        const double steepTalus = smoothstep(0.44, 0.78, static_cast<double>(sample.talusMask)) *
                                  smoothstep(10.0, 20.0, slopeDeg);
        cover *= (1.0 - 0.85 * ridgeWear) * (1.0 - 0.75 * steepTalus);
    }
    // Natural glades inside dense forests.
    const double gladeCountry = smoothstep(-0.15, 0.40, gradientNoise3(unitDir * (r / 2600.0), seed + 60u));
    cover *= 1.0 - 0.85 * gladeCountry * smoothstep(0.20, 0.44, gradientNoise3(unitDir * (r / 280.0), seed + 50u));
    // Bare shores and banks.
    cover *= smoothstep(1.4, 4.5, sample.heightM) * smoothstep(0.3, 1.2, above);
    // NEVER clear-cut a circular plot around settlements: native forest grows organically up to and
    // between buildings, with ONLY tight per-building/pad/walkway footprints cleared via APlanetActor::AddClearing().
    return saturate(cover);
}

double forestCoverAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg) {
    return forestCover(terrain, unitDir, sample, slopeDeg, slopeDeg);
}

double forestCoverAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample,
                     double slopeDeg, const Climate& climate, const BiomeSample& biome, double fineM) {
    return forestCover(terrain, unitDir, sample, slopeDeg, slopeDeg, &climate, &biome, fineM);
}

// An upper bound before spending two more full terrain queries on the slope.
// In biomeAt, a 14.5 degree slope maximizes foothillBelt and zeroes valleyFloor.
// All remaining slope terms in forestCover are penalties, so evaluate them at
// zero. Testing a flat biome here would incorrectly erase real hillside stands.
static double maxForestCover(const TerrainModel& terrain, const Vec3d& dir, const TerrainSample& sample) {
    return forestCover(terrain, dir, sample, 0., 14.5);
}

// TerrainModel::slopeDegAt's 2 m finite differences, reusing the exact centre
// height. Keep the gradient for wide rooted patches. On the specialized
// forest path, the first tangent alone can rule out any accepted tree.
static double scatterSlopeDeg(const TerrainModel& terrain, const Vec3d& dir, double heightM,
                              bool fastForest, Vec3d& localNormal) {
    constexpr double stepM = 2.;
    const Vec3d helper = std::fabs(dir.z) < 0.9 ? Vec3d(0., 0., 1.) : Vec3d(1., 0., 0.);
    const Vec3d t1 = normalized(cross(helper, dir));
    const double angle = stepM / terrain.radiusM();
    const double dx = (terrain.heightAt(normalized(dir + t1 * angle)) - heightM) / stepM;
    if (fastForest && std::fabs(dx) > std::tan((terrain.nature() ? kWildForestSlopeLimitDeg : kForestSlopeLimitDeg) * kPi / 180.) + 1.e-9) {
        return 90.;
    }
    const Vec3d t2 = cross(dir, t1);
    const double dy = (terrain.heightAt(normalized(dir + t2 * angle)) - heightM) / stepM;
    localNormal = dir - t1 * dx - t2 * dy;
    return std::atan(std::sqrt(dx * dx + dy * dy)) * (180. / kPi);
}

double snowCoverAt(const TerrainModel& terrain, const Vec3d& unitDir, double heightM, double slopeDeg,
                   const Climate& climate) {
    const auto kind = terrain.params().terrainKind;
    const double snowCold = (kind == EPlanetTerrainKind::Alpine)
                                ? (1.0 - smoothstep(-0.5, 3.5, climate.temperatureC))
                                : (1.0 - smoothstep(-5.0, -1.0, climate.temperatureC));
    const double snowSlope = (kind == EPlanetTerrainKind::Alpine)
                                 ? (1.0 - smoothstep(46.0, 62.0, slopeDeg))
                                 : (1.0 - smoothstep(45.0, 60.0, slopeDeg));
    double snowCover = snowCold * snowSlope;
    if (kind == EPlanetTerrainKind::Alpine) {
        const double patchNoise = gradientNoise3(unitDir * (terrain.radiusM() / 380.0), terrain.params().seed + 925u);
        const double driftNoise = gradientNoise3(unitDir * (terrain.radiusM() / 110.0), terrain.params().seed + 928u);
        const double valleyCold = 1.0 - smoothstep(0.5, 5.5, climate.temperatureC);
        const double coldSnow = saturate(snowCold + 0.35 * smoothstep(-0.1, 0.4, patchNoise) * valleyCold);
        const double elevSnow = smoothstep(160.0, 350.0, heightM + 45.0 * patchNoise + 18.0 * driftNoise);
        snowCover = (coldSnow > elevSnow ? coldSnow : elevSnow) * snowSlope;
    }
    return snowCover;
}

double wildSnow(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg,
                const Climate& climate, double shade, double fineM) {
    if (terrain.params().terrainKind == EPlanetTerrainKind::Desert || climate.temperatureC > 5.0) { return 0.0; }
    const double r = terrain.radiusM();
    // Patches from some kilometres down to a few steps. What is too fine to be drawn widens the edge instead.
    const bool formed = terrain.nature() && terrain.nature()->snowfields > 0.0;
    double fold = 0.0, lost = 0.0, much = 0.34, wide = 4200.0;
    for (int i = 0; i < 6; ++i) {
        // (Below some hundred metres the land itself shapes a snowfield. Noise of that size cut it into round spots, like a cow's hide.)
        if (formed && i == 3) { much *= 0.35; }
        const double seen = smoothstep(1.0, 2.5, wide / std::max(fineM, 1.0e-6));
        if (seen > 0.0) { fold += much * seen * gradientNoise3(unitDir * (r / wide), terrain.params().seed + 5200u + static_cast<uint32_t>(i)); }
        lost += much * (1.0 - seen);
        much *= 0.86;
        wide *= 0.32;
    }
    const double hollow = smoothstep(0.30, 0.70, static_cast<double>(sample.flowMask)), rib = static_cast<double>(sample.wearMask);
    if (formed) {
        const double warm = climate.temperatureC + 3.0 * (1.0 - smoothstep(0.12, 0.42, climate.moisture)) - 5.0 * shade + 5.0 * fold - 2.0 * hollow + 1.6 * rib;
        // (A face holds less the steeper it is; the last of it lies thin, in the cracks.)
        const double steep = slopeDeg + 5.0 * fold + 6.0 * rib - 5.0 * hollow, least = -4.4 - 2.2 * lost, most = -0.9 + 2.2 * lost, holds = 31.0 - 4.0 * lost, sheds = 51.0 + 5.0 * lost;
        // How far a place stands out of the land about it, at two sizes: the wind strips the ribs and fills the gullies and the lee of every step.
        // (Asked for only where it can change the answer: it is half the work.)
        const double wideM = std::max(420.0, 2.5 * fineM), coarse = smoothstep(420.0, 150.0, fineM), close = fineM < 60.0 ? 0.55 : 0.0;
        if (warm - 2.6 * (coarse + close) >= most || steep - 11.0 * coarse >= sheds) { return 0.0; }
        if (warm + 2.6 * (coarse + close) <= least && steep + 11.0 * coarse <= holds) { return 1.0; }
        const double nearM = close > 0.0 ? terrain.heightAt(unitDir, 110.0) : sample.heightM;
        const double out = coarse > 0.0 ? coarse * clampd((nearM - terrain.heightAt(unitDir, wideM)) / 22.0, -1.0, 1.0) : 0.0;
        // (Small steps only thin it: when they also decided what slides off, every second corner of a wide grid lay bare, a comb of teeth.)
        const double small = close * clampd((sample.heightM - nearM) / 8.0, -1.0, 1.0);
        return (1.0 - smoothstep(least, most, warm + 2.6 * (out + small))) * (1.0 - smoothstep(holds, sheds, steep + 11.0 * out));
    }
    double t = climate.temperatureC + 3.0 * (1.0 - smoothstep(0.12, 0.42, climate.moisture)); // (dry cold lands hold little of it)
    t += 5.5 * fold - 5.0 * shade - 3.0 * hollow + 2.4 * rib;
    const double lies = 1.0 - smoothstep(-3.4 - 2.2 * lost, -1.8 + 2.2 * lost, t);
    // It slides off what is steep, and the wind keeps the sharpest ribs bare even in the deep cold.
    const double steep = slopeDeg + 16.0 * fold + 9.0 * rib - 6.0 * hollow;
    return lies * (1.0 - smoothstep(37.0 - 5.0 * lost, 48.0 + 6.0 * lost, steep));
}

double scatterDensityAt(const TerrainModel& terrain, const ScatterLayer& layer, const Vec3d& unitDir,
                        const TerrainSample& sample, double slopeDeg) {
    if (isInsideExcavatedPit(terrain, unitDir)) {
        return 0.0;
    }
    if (layer.forest) {
        return saturate(layer.densityScale * forestCoverAt(terrain, unitDir, sample, slopeDeg));
    }
    const double heightM = sample.heightM;
    const double above = heightAboveWaterM(sample);
    // Beside a river or lake things grow down to the bank; the sea keeps its beach clear.
    const bool freshWater = sample.waterHeightM > 0.0;
    if (above < (freshWater ? 0.25 : layer.minAltitudeM) || heightM > layer.maxAltitudeM || slopeDeg >= layer.maxSlopeDeg) {
        return 0.0;
    }

    const Climate climate = terrain.climateAt(unitDir, heightM);
    double density = layer.densityScale;
    density *= freshWater ? smoothstep(0.25, 0.9, above) : smoothstep(layer.minAltitudeM, layer.minAltitudeM + 3.0, above);
    density *= 1.0 - smoothstep(layer.maxSlopeDeg * 0.6, layer.maxSlopeDeg, slopeDeg);
    density *= smoothstep(layer.minTempC, layer.minTempC + 4.0, climate.temperatureC);
    density *= 1.0 - smoothstep(layer.maxTempC - 4.0, layer.maxTempC, climate.temperatureC);
    density *= smoothstep(layer.minMoisture, layer.minMoisture + 0.2, climate.moisture);
    density *= 1.0 - smoothstep(layer.maxMoisture - 0.15, layer.maxMoisture, climate.moisture);
    if (layer.minSlopeDeg > 0.0) {
        density *= smoothstep(layer.minSlopeDeg * 0.7, layer.minSlopeDeg, slopeDeg);
    }

    // Ground cover continues naturally up to and through built locations, cleared strictly per-footprint
    // under physical buildings/pads/walkways via APlanetActor::AddClearing() (NEVER a bald circular plot).

    if (density > 0.0 && layer.clusterWavelengthM > 0.0) {
        const uint32_t seed = terrain.params().seed + 7000u + layer.layerId * 977u;
        const double cluster = gradientNoise3(unitDir * (terrain.radiusM() / layer.clusterWavelengthM), seed);
        density *= smoothstep(-0.25, 0.15, cluster);
    }
    if (density > 0.0 && layer.snowSensitive) {
        // The same accumulation set by the terrain details map. Fade low
        // foliage through the thaw instead of ending at an instance ring.
        double snow = snowCoverAt(terrain, unitDir, heightM, slopeDeg, climate);
        if (const double wild = terrain.wildAt(unitDir); wild > 0.0) { snow = lerpd(snow, wildSnow(terrain, unitDir, sample, slopeDeg, climate, 0.0, 0.0), wild); }
        density *= 1.0 - smoothstep(0.09, 0.77, snow);
    }
    return saturate(density);
}

double scatterDensityAt(const TerrainModel& terrain, const ScatterLayer& layer, const Vec3d& unitDir, double slopeDeg) {
    return scatterDensityAt(terrain, layer, unitDir, terrain.sampleAt(unitDir), slopeDeg);
}

GroundGrowth groundGrowthAt(const Vec3d& surfaceM, uint32_t seed, double canopy, double flow) {
    const double shade = smoothstep(0.15, 0.88, canopy);
    const double seep = smoothstep(0.12, 0.74, flow);
    const double clearing = gradientNoise3(surfaceM * (1.0 / 17.0), seed + 7021u);
    const double tuft = gradientNoise3(surfaceM * (1.0 / 3.4), seed + 7022u);
    // Soil moisture and local sun pockets break up both meadow swaths and the shade
    // under mature trees. Keep the woods traversable, with litter between fern clumps.
    const double lush = smoothstep(-0.26, 0.29, clearing + 0.70 * tuft + 0.13 * seep);
    const double light = smoothstep(-0.03, 0.36, clearing - 0.28 * tuft);
    const double shadeGap = shade * (1.0 - 0.65 * light);
    GroundGrowth result;
    result.grassChance = (0.54 + 0.46 * lush) * (1.0 - 0.94 * shadeGap);
    result.grassHeight = (0.57 + 0.56 * lush) * (1.0 - 0.46 * shadeGap);
    result.grassSpread = (0.83 + 0.21 * lush) * (1.0 - 0.29 * shadeGap);
    result.fronds = saturate((0.32 + 0.68 * shade) * smoothstep(-0.32, 0.17, tuft - clearing * 0.53 + seep * 0.30));
    result.litter = shade * (0.45 + 0.55 * (1.0 - lush));
    result.shade = saturate(0.82 * shadeGap + 0.18 * (1.0 - light));
    // World-space dot before narrowing to float. No jumps at cube edges
    // or a floating-origin shift, even on the largest planets.
    result.phase = std::remainder(dot(surfaceM, Vec3d{0.475,-0.344,0.258}) + 0.43 * tuft, 2. * kPi);
    result.senescence = saturate((1. - lush)*.54 + .32*light - .33*seep - .24*shade);
    return result;
}

static void scatterGrid(const TerrainModel& terrain, const NodeId& node, const ScatterLayer& layer,
                        std::vector<ScatterInstance>& outInstances, std::vector<ScatterGround>* outGround,
                        bool fastForest) {
    const double radius = terrain.radiusM();
    const NodeBounds bounds = nodeBounds(node);
    const double edge = nodeEdgeLengthM(node, radius);

    int cells = static_cast<int>(std::lround(edge / layer.spacingM));
    if (cells < 1) {
        cells = 1;
    }
    if (cells > kMaxScatterCellsPerSide) {
        cells = kMaxScatterCellsPerSide;
    }
    const double cellUv = bounds.size / static_cast<double>(cells);

    const uint64_t layerKey = (static_cast<uint64_t>(terrain.params().seed) << 32) | layer.layerId;
    const uint64_t nodeSeed = mix64(packNodeId(node) ^ mix64(layerKey));

    const double jitter = saturate(layer.jitterScale);
    int boundChecks = 0;
    int boundRejections = 0;
    for (int cy = 0; cy < cells; ++cy) {
        for (int cx = 0; cx < cells; ++cx) {
            const uint64_t cellIndex = static_cast<uint64_t>(cy) * static_cast<uint64_t>(cells) +
                                       static_cast<uint64_t>(cx);
            ScatterRandom rng{nodeSeed + cellIndex * 0x9E3779B97F4A7C15ull};

            // Draw every random number up front so the stream does not depend on which
            // tests a candidate passes.
            // The original arithmetic is preserved at full spread, including
            // rounding at cell seams. Wide patches use less centre jitter as
            // each individual blade already has a random offset within it.
            double jitterU = 0.1 + 0.8 * rng.next();
            double jitterV = 0.1 + 0.8 * rng.next();
            if (jitter < 1.) {
                jitterU = .5 + jitter * (jitterU - .5);
                jitterV = .5 + jitter * (jitterV - .5);
            }
            const double keep = rng.next();
            const double yaw = rng.next();
            const double scale = rng.next();
            const double variant = rng.next();

            // Every multiplier in both density paths is bounded by one.
            // The per-cell random sequence remains identical for surviving roots.
            if (keep >= layer.densityScale) {
                continue;
            }
            const double u = bounds.u0 + cellUv * (static_cast<double>(cx) + jitterU);
            const double v = bounds.v0 + cellUv * (static_cast<double>(cy) + jitterV);
            const Vec3d dir = faceUvToDirection(node.face, u, v);
            if (layer.yields && standsRule(terrain, dir)) {
                continue;
            }

            const TerrainSample sample = terrain.sampleAt(dir);
            const double height = sample.heightM;
            if (sample.underWater() || height > layer.maxAltitudeM) {
                continue;
            }
            // Stop paying for an unproductive bound in a dense stand. This
            // switches to the ordinary exact test and never skips a candidate.
            if (fastForest && (boundChecks < 16 || boundRejections >= 4)) {
                ++boundChecks;
                if (keep >= layer.densityScale * maxForestCover(terrain, dir, sample)) {
                    ++boundRejections;
                    continue;
                }
            }
            Vec3d localNormal{};
            const double slope = scatterSlopeDeg(terrain, dir, height, fastForest, localNormal);
            const double density = scatterDensityAt(terrain, layer, dir, sample, slope);
            if (keep >= density) {
                continue;
            }

            ScatterInstance instance;
            instance.position = dir * (radius + height);
            instance.up = toFloat(dir);
            instance.yawRad = static_cast<float>(yaw * 2.0 * kPi);
            instance.scale = static_cast<float>(
                lerpd(static_cast<double>(layer.scaleMin), static_cast<double>(layer.scaleMax), scale) *
                (layer.forest ? 0.68 + 0.32 * density : 1.0));
            const uint32_t variants = layer.variantCount > 0u ? layer.variantCount : 1u;
            const uint32_t pick = static_cast<uint32_t>(variant * static_cast<double>(variants));
            instance.variant = pick < variants ? pick : variants - 1u;
            outInstances.push_back(instance);
            if (outGround) {
                outGround->push_back({sample, slope, toFloat(normalized(localNormal))});
            }
        }
    }
}

void scatterNode(const TerrainModel& terrain, const NodeId& node, const ScatterLayer& layer,
                 std::vector<ScatterInstance>& outInstances, std::vector<ScatterGround>* outGround) {
    scatterGrid(terrain, node, layer, outInstances, outGround, false);
}

void scatterForestNode(const TerrainModel& terrain, const NodeId& node, const ScatterLayer& layer,
                       std::vector<ScatterInstance>& outInstances, std::vector<ScatterGround>* outGround) {
    const auto kind = terrain.params().terrainKind;
    const bool useBounds = layer.forest && terrain.params().living &&
                           (kind == EPlanetTerrainKind::Earthlike || kind == EPlanetTerrainKind::Alpine);
    scatterGrid(terrain, node, layer, outInstances, outGround, useBounds);
}

} // namespace planet
