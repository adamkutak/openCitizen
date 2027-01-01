#include "PlanetSurface.h"

#include <algorithm>
#include <cmath>

#include "PlanetChunkMesh.h"
#include "PlanetCubeSphere.h"
#include "PlanetNoise.h"
#include "PlanetStands.h"
#include "PlanetPreview.h"
#include "PlanetScatter.h"

namespace planet {

namespace {

Vec3d mix(const Vec3d& a, const Vec3d& b, double t) { return a + (b - a) * saturate(t); }
Vec3d times(const Vec3d& a, const Vec3d& b) { return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z); }

// A scale of colours, evenly spaced over 0..1.
template <int N>
Vec3d along(const Vec3d (&scale)[N], double t) {
    const double x = saturate(t) * (N - 1);
    const int i = std::min(static_cast<int>(x), N - 2);
    return mix(scale[i], scale[i + 1], smoothstep(0.0, 1.0, x - i));
}

// Beds of layered rock: each a little lighter, redder or paler than the next, the same all round a hill.
Vec3d beds(const NatureParams& p, const Vec3d& dir, double heightM, double fineM) {
    const double z = heightM + 160.0 * gradientNoise3(dir * (p.radiusM / 90000.0), p.seed + 21500u);
    Vec3d tint(1.0, 1.0, 1.0);
    const struct { double thickM, much; } sizes[] = {{p.strataStepM, 0.34}, {p.strataStepM * 0.31, 0.24}, {p.strataStepM * 0.083, 0.16}};
    uint32_t salt = p.seed + 26000u;
    for (const auto& size : sizes) {
        // (A bed on a slope covers more ground than its own thickness.)
        const double seen = 1.0 - smoothstep(size.thickM * 0.9, size.thickM * 2.6, fineM);
        if (seen > 0.0) {
            const double q = z / size.thickM, band = std::floor(q), edge = smoothstep(0.0, 0.16, q - band);
            const auto lot = [salt](double b, uint32_t k) { return hashToUnit(mix64(static_cast<uint64_t>(static_cast<int64_t>(b)) * 64u + salt + k)) - 0.5; };
            const double light = lerpd(lot(band - 1.0, 0), lot(band, 0), edge), warm = lerpd(lot(band - 1.0, 1), lot(band, 1), edge);
            tint = times(tint, Vec3d(1.0 + size.much * seen * (1.5 * light + 0.35 * warm), 1.0 + size.much * seen * 1.5 * light,
                                     1.0 + size.much * seen * (1.5 * light - 0.75 * warm)));
        }
        salt += 64u;
    }
    return tint;
}

} // namespace

double stoneHerdAt(const Vec3d& p, uint32_t seed) {
    seed += 9410u;
    const double herd = 0.5 + 0.62 * gradientNoise3(p * (1.0 / 128.0), seed) + 0.50 * gradientNoise3(p * (1.0 / 43.0), seed + 1u) + 0.32 * gradientNoise3(p * (1.0 / 14.0), seed + 2u);
    // Storm water and the wind keep some ways clean between them.
    const double way = std::fabs(gradientNoise3(p * (1.0 / 71.0), seed + 3u) + 0.25 * gradientNoise3(p * (1.0 / 19.0), seed + 4u));
    return herd - 0.40 * (1.0 - smoothstep(0.02, 0.10, way));
}

Vec3d prevailingWind(const Vec3d& dir, double r, uint32_t seed) {
    const Vec3d wind = normalized(Vec3d(-dir.y, dir.x, 0.0) + Vec3d(1.0e-6, 0.0, 0.0));
    return normalized(wind + cross(dir, wind) * (1.1 * gradientNoise3(dir * (r / 60000.0), seed + 26560u)));
}

namespace {

// Drifts and tails of sand, drawn out along the wind: noise smeared to both sides of each point, at four sizes, with what is too fine to
// be seen given back in `lost`.
double driftAt(const Vec3d& dir, double r, uint32_t seed, double fineM, double& lost) {
    const Vec3d wind = prevailingWind(dir, r, seed);
    seed += 26560u;
    const struct { double wideM, much; } sizes[] = {{360.0, 0.62}, {120.0, 0.50}, {41.0, 0.40}, {13.0, 0.30}};
    // (Uneven steps: even ones of about a cell's length beat with the lattice and string the streaks with beads.)
    static const double steps[] = {-4.05, -3.32, -2.41, -1.77, -0.86, 0.0, 0.59, 1.43, 2.20, 2.79, 3.71};
    double sum = 0.0;
    lost = 0.0;
    for (const auto& size : sizes) {
        ++seed;
        const double seen = smoothstep(1.0, 2.5, size.wideM / std::max(fineM, 0.01));
        lost += size.much * (1.0 - seen);
        if (seen <= 0.0) { continue; }
        double here = 0.0;
        for (const double at : steps) { here += gradientNoise3((dir + wind * (at * size.wideM / r)) * (r / size.wideM), seed); }
        sum += seen * size.much * 0.31 * here;
    }
    return sum;
}

struct Look { // what the ground at one place is made of
    double slopeDeg;
    Climate climate;
    Landform form;
    double slope, rain, warmC, cover, rubble, fold;
    double litter = 0.0;        // how far what fell from trees covers the soil
    double seenSlope = 0.0;     // as the asked fineness draws it, before a range's hidden steepness is added
    double share;               // 0: the older, built country, whose rock and sand are given by its own rules .. 1
    double builtRock, builtSand;
    double sandNear;            // metres of sand lying about within some kilometres
    double shore;               // 1 with the sea close by: low ground far inland has no beach
};

// One material laid over what is there already; the shares always add up to one with the bare soil.
struct Pile {
    Vec3d c;
    double part[4] = {0.0, 0.0, 0.0, 0.0}; // rock, stones, sand, plants
    enum Kind { Rock, Stones, Sand, Plants, Soil };
    void lay(const Vec3d& colour, double much, Kind kind) {
        much = saturate(much);
        c = mix(c, colour, much);
        for (double& one : part) { one *= 1.0 - much; }
        if (kind != Soil) { part[kind] += much; }
    }
};

// Lava is black when it is young and browner with age, cinders black or rust-red; where it rains moss takes it first of all.
// (soil: where plants root in it, lavaSoil: what grows there is laid before and only stands clear; over: moss covers all but the humps, as it does within a few centuries in a wet cool land.)
void volcanic(Pile& c, const Landform& f, const Look& w, double wet, double soil = 0.0, double over = 0.0, double aged = 0.0) {
    if (f.lava <= 0.0 && f.cone <= 0.0) { return; }
    const double young = lerpd(f.fresh, f.hue, aged);
    const Vec3d flow = mix(mix(Vec3d(0.092, 0.066, 0.050), Vec3d(0.090, 0.072, 0.050), aged), mix(Vec3d(0.027, 0.025, 0.025), Vec3d(0.047, 0.037, 0.026), aged), young) * (1.0 + 0.55 * w.fold);
    // (In a desert wind and sun brown it, and sand blows in from its edges and lies in its low places: no pool of ink.)
    const double dry = 1.0 - smoothstep(0.0, 0.15, wet), blown = dry * saturate(0.30 + 0.9 * w.fold + 1.1 * (1.0 - smoothstep(0.55, 1.0, f.lava)));
    c.lay(mix(flow, Vec3d(0.105, 0.068, 0.047) * (1.0 + 0.45 * w.fold), 0.60 * dry), f.lava * lerpd(0.42, 0.97, young) * w.share * (1.0 - 0.72 * blown) * (1.0 - 0.92 * soil), Pile::Rock);
    c.lay(mix(Vec3d(0.105, 0.042, 0.026), Vec3d(0.040, 0.034, 0.033), saturate(0.5 + 2.2 * (f.fresh - 0.5))) * (1.0 + 0.4 * w.fold), 0.92 * lerpd(0.45 * f.cone, f.cone, f.cone > 0.0 ? f.cinders / f.cone : 0.0) * w.share, Pile::Stones);
    const double bald = wet * std::max(f.lava, 0.7 * f.cone) * (1.0 - 0.55 * f.fresh) * smoothstep(-0.25, 0.10, w.fold) * (1.0 - smoothstep(0.45, 0.8, w.slope));
    const double thick = wet * f.lava * (1.0 - soil) * smoothstep(0.10, 0.42, f.pocket + 0.22 * w.fold) * (1.0 - smoothstep(0.8, 1.3, w.slope));
    const double moss = lerpd(bald, std::max(bald, thick), over);
    const Vec3d tone = mix(mix(Vec3d(0.084, 0.088, 0.034), Vec3d(0.112, 0.110, 0.060), saturate(0.5 + w.fold)), mix(Vec3d(0.070, 0.078, 0.036), Vec3d(0.102, 0.108, 0.064), saturate(0.6 - f.pocket + w.fold)), over);
    c.lay(tone, 0.88 * moss * w.share, Pile::Plants);
}

Pile desertColour(const TerrainModel& t, const NatureParams& p, const Vec3d& dir, const TerrainSample& s, const NatureSample& n, const Look& w,
                   double fineM) {
    const double r = p.radiusM;
    // The lee side of a dune is as steep as sand can lie and yet no cliff: under a dune the slope of the land itself decides what is bare.
    const double dune = smoothstep(0.3, 1.6, n.sandM) * w.share, bareSlope = lerpd(w.slope, std::min(w.slope, length(n.uphill) + 0.06), dune);
    static const Vec3d rocks[] = {{0.085, 0.062, 0.052}, {0.205, 0.088, 0.048}, {0.340, 0.142, 0.066}, {0.410, 0.235, 0.120}, {0.470, 0.350, 0.225}};
    static const Vec3d sands[] = {{0.300, 0.150, 0.070}, {0.430, 0.215, 0.090}, {0.520, 0.300, 0.135}, {0.560, 0.390, 0.215}};
    const double kind = saturate(n.rock + 0.22 * w.fold);
    Vec3d rock = along(rocks, kind);
    rock = mix(rock, times(rock, beds(p, dir, s.heightM, fineM)), 0.35 + 0.65 * n.hard);
    // Old flat stony ground is dark with varnish; fresh cuts and rubble are not.
    const double varnish = (1.0 - smoothstep(0.05, 0.40, bareSlope)) * (1.0 - n.alluvium) * smoothstep(0.25, 0.75, 0.5 + w.fold + 0.3 * n.hard);
    rock = mix(rock, times(rock, Vec3d(0.46, 0.40, 0.42)), 0.75 * varnish);
    // Gravel fans take the colour of the hills they came from, paler and mixed; washes are paler still.
    Vec3d gravel = mix(along(rocks, 0.35 + 0.5 * kind), Vec3d(0.37, 0.235, 0.135), 0.62);
    gravel = gravel * (0.92 + 0.35 * w.fold);
    const double wash = smoothstep(0.30, 0.62, n.flow) * (1.0 - smoothstep(0.08, 0.30, bareSlope));
    gravel = mix(gravel, Vec3d(0.50, 0.375, 0.235), 0.62 * wash);
    Pile c;
    const double steep = smoothstep(0.22, 0.60, bareSlope + 0.12 * w.fold);
    c.lay(rock, 1.0, Pile::Rock);
    c.lay(rock, 0.8 * (1.0 - steep), Pile::Stones); // (level bedrock lies under its own broken stone)
    c.lay(gravel, std::max(0.9 * n.alluvium * w.share * (1.0 - smoothstep(0.30, 0.55, bareSlope)), 0.55 * w.rubble), Pile::Stones);
    c.lay(rock, w.builtRock * (1.0 - w.share), Pile::Rock);
    // The floors where water ends: pale clay, and salt in the middle of the lowest.
    const double still = smoothstep(0.80, 0.98, n.alluvium) * (1.0 - smoothstep(0.004, 0.022, w.slope)) * smoothstep(0.42, 0.66, n.flow);
    volcanic(c, w.form, w, 0.0);
    if (w.form.crater > 0.0) { c.lay(mix(c.c, Vec3d(0.42, 0.33, 0.24), 0.55), 0.7 * w.form.crater * w.share * smoothstep(-0.3, 0.2, w.fold), Pile::Stones); }
    const double brine = still * smoothstep(0.02, 0.30, gradientNoise3(dir * (r / 21000.0), p.seed + 26500u) + 0.25 * gradientNoise3(dir * (r / 4300.0), p.seed + 26501u));
    c.lay(Vec3d(0.52, 0.40, 0.27), 0.7 * still * w.share, Pile::Soil);
    c.lay(Vec3d(0.70, 0.64, 0.55), 0.85 * brine * w.share, Pile::Soil);
    // Sand: redder the longer it has lain, so by region.
    const double age = 0.5 + 1.1 * gradientNoise3(dir * (r / 170000.0), p.seed + 26510u) + 0.25 * gradientNoise3(dir * (r / 23000.0), p.seed + 26511u);
    // Satellite pictures of real sand seas: the crests rosier, the corridors browner and coarser, and in some the pale floor of the basin bare between
    // the dunes with white pans in it. (flats: how much of the floor shows here; from afar the mean of it all.)
    Vec3d sandHue = along(sands, age), floorHue = Vec3d(0.350, 0.288, 0.212);
    double bareFloor = 0.0;
    double thinSand = 0.0, sand = smoothstep(0.0, 1.0, (n.sandM - 7.0 - 16.0 * w.fold) / 9.0) * (1.0 - smoothstep(0.75, 0.95, w.slope));
    if (n.sandM > 0.3 && fineM < 300.0) { // Single dunes lie as they stand, with bare gravel between them.
        const DuneLie lie = t.dunesLieAt(dir, n.sandM, fineM);
        if (p.flats > 0.0 && lie.levelM > 1.0) {
            const double single = 1.0 - smoothstep(70.0, 240.0, fineM), high = lie.sandM / lie.levelM;
            sandHue = mix(sandHue, times(sandHue, mix(Vec3d(0.86, 0.88, 0.86), Vec3d(1.05, 0.98, 0.93), smoothstep(0.25, 1.5, high + 0.35 * w.fold))), single);
            if (lie.flats > 0.0) {
                double gone = 0.0;
                const double drift = lie.bare > 0.02 && lie.bare < 0.999 ? driftAt(dir, r, p.seed, fineM, gone) : 0.0; // (tongues of sand along the wind)
                bareFloor = lerpd(0.42 * lie.flats, smoothstep(0.12, 0.75, lie.bare - 0.9 * drift) * lie.flats, single);
                const double pans = smoothstep(0.12, 0.34, gradientNoise3(dir * (r / 1900.0), p.seed + 26592u) + 0.45 * gradientNoise3(dir * (r / 420.0), p.seed + 26593u) + 0.22 * gradientNoise3(dir * (r / 90.0), p.seed + 26594u));
                // (Gravel darkened by the wind on the broad parts, blown sand thinning over it from the dunes, and clay gone white where water last stood.)
                const double dark = smoothstep(-0.10, 0.22, gradientNoise3(dir * (r / 760.0), p.seed + 26597u) + 0.5 * gradientNoise3(dir * (r / 210.0), p.seed + 26598u));
                floorHue = mix(floorHue, times(floorHue, Vec3d(0.74, 0.70, 0.68)), 0.75 * dark * single) * (1.0 + 0.45 * w.fold);
                floorHue = mix(floorHue, sandHue, 0.16 + 0.44 * single * (1.0 - smoothstep(0.55, 1.0, lie.bare + 0.35 * w.fold)));
                floorHue = mix(floorHue, Vec3d(0.440, 0.388, 0.308), 0.70 * pans * single * smoothstep(0.7, 1.0, lie.bare) * (1.0 - p.levelPans * smoothstep(0.025, 0.07, length(n.uphill))));
                bareFloor *= 1.0 - 0.85 * p.levelPans * smoothstep(0.05, 0.13, length(n.uphill)); // (no water stood there and the wind lays its sand up against it)
            }
        }
        // Its edge is no line: tongues and streaks along the wind, and stones showing through where it is a hand deep.
        double lost = 0.0;
        const double streak = lie.sandM > 0.02 && lie.sandM < 4.0 ? driftAt(dir, r, p.seed, fineM, lost) : 0.0;
        const double lies = smoothstep(0.15, 1.35, lie.sandM + std::min(1.0, 2.0 * lie.sandM) * 1.5 * streak);
        thinSand = lie.thin * (1.0 - smoothstep(0.4, 4.5, lie.sandM));
        sand = lerpd(sand, lies, lie.thin * (1.0 - smoothstep(60.0, 300.0, fineM)));
        sand = std::max(sand, (1.0 - lie.thin) * smoothstep(20.0, 30.0, n.sandM) * (lie.levelM > 0.0 ? 1.0 : 0.0) * (1.0 - smoothstep(0.75, 0.95, w.slope)));
    } else if (p.flats > 0.0 && n.sandM > 0.3) { // (from afar the mean of them)
        bareFloor = 0.42 * t.dunesLieAt(dir, n.sandM, fineM).flats * (1.0 - 0.85 * p.levelPans * smoothstep(0.05, 0.13, length(n.uphill)));
        floorHue = mix(floorHue, sandHue, 0.22);
    }
    const double shown = lerpd(w.builtSand, sand, w.share) * (1.0 - smoothstep(0.02, 0.4, static_cast<double>(s.stampWeight) * smoothstep(0.25, 0.6, bareSlope)));
    // Round every sand sea the wind has blown a thin sheet of it over the stones, thinning with distance.
    const double sheet = (1.0 - 0.9 * std::max(w.form.lava, w.form.cone)) * smoothstep(0.5, 26.0, w.sandNear) * (1.0 - smoothstep(0.10, 0.42, w.slope)) * w.share;
    double drifted = 0.0;
    if (sheet > 0.0) {
        double lost = 0.0;
        const double drift = driftAt(dir, r, p.seed, fineM, lost), soft = 0.045 + 0.5 * lost;
        // (Crisp on the side the wind comes from, thinning out over the stones: a full streak and a veil round it.)
        const double lies = drift + 0.9 * sheet - 0.42;
        drifted = 0.72 * smoothstep(-soft, soft, lies) + 0.28 * smoothstep(-0.22 - soft, 0.16, lies);
    }
    // Where water ran after the last storm: pale tracks straight down the slope, side by side, that begin and end by themselves.
    const double fall = length(n.uphill), plain = smoothstep(0.004, 0.012, fall) * (1.0 - smoothstep(0.10, 0.22, bareSlope)) * w.share * (1.0 - smoothstep(0.5, 6.0, n.sandM)) * (1.0 - std::max(w.form.lava, w.form.cone));
    if (plain > 0.0 && fineM < 24.0) {
        const Vec3d down = n.uphill * (-1.0 / fall);
        const Vec3d q = dir + Vec3d(gradientNoise3(dir * (r / 170.0), p.seed + 26571u), gradientNoise3(dir * (r / 170.0), p.seed + 26572u), gradientNoise3(dir * (r / 170.0), p.seed + 26573u)) * (24.0 / r);
        const double ran = smoothstep(-0.25, 0.15, gradientNoise3(dir * (r / 2600.0), p.seed + 26570u));
        const struct { double wideM; } tracks[] = {{46.0}, {17.0}};
        uint32_t salt = p.seed + 26574u;
        for (const auto& track : tracks) {
            const double seen = smoothstep(1.5, 4.0, track.wideM / std::max(fineM, 0.01));
            ++salt;
            if (seen <= 0.0 || ran <= 0.0) { continue; }
            double here = 0.0;
            for (int k = -4; k <= 4; ++k) { here += gradientNoise3((q + down * (0.9 * k * track.wideM / r)) * (r / track.wideM), salt); }
            c.lay(Vec3d(0.46, 0.325, 0.19), 0.17 * seen * ran * plain * smoothstep(0.70, 1.45, here), Pile::Stones);
        }
    }
    // The beds of the storm tracks: washed sand and fine gravel, paler than the stones beside them.
    if (w.form.mound > 0.0) { c.lay(mix(along(sands, age), c.c, 0.45), 0.62 * smoothstep(0.02, 0.62, w.form.mound + 0.25 * w.fold) * w.share, Pile::Sand); }
    if (w.form.wash > 0.0) { c.lay(mix(mix(gravel, along(sands, age), 0.45), c.c, 0.40), 0.75 * w.form.wash * w.share * (0.75 + 0.5 * w.fold), Pile::Sand); }
    c.lay(mix(along(sands, age), c.c, 0.18 * (1.0 - smoothstep(0.5, 1.0, sheet))), (0.80 + 0.20 * smoothstep(0.55, 1.0, sheet)) * drifted * smoothstep(0.0, 0.25, sheet), Pile::Sand);
    c.lay(mix(sandHue, c.c, 0.42 * thinSand) * (1.0 + (p.flats > 0.0 ? 0.22 : 0.10) * w.fold), shown, Pile::Sand);
    c.lay(floorHue, 0.94 * bareFloor * shown, Pile::Stones);
    (void)t;
    return c;
}

// Where heather stands close, 0..1: the same cushions and drifts as its bushes (scatterLowPlants), as far as fineM can carry them.
double heathClump(const Vec3d& dir, double r, uint64_t seed, double fineM) {
    const uint32_t own = static_cast<uint32_t>(seed) + 9300u; const double near = 1.0 - smoothstep(1.2, 3.5, fineM), broad = 1.0 - smoothstep(8.0, 24.0, fineM);
    if (broad <= 0.0) { return 0.5; }
    const double close = near > 0.0 ? near * gradientNoise3(dir * (r / 4.5), own) : 0.0;
    return lerpd(0.5, smoothstep(-0.16, 0.14, close + 0.8 * gradientNoise3(dir * (r / 31.0), own + 1u)), broad);
}

// Plant communities as they lie on real hills: each where its own damp, cold and shelter suit it, in patches with an edge.
Pile growth(const Flora& f, const Vec3d& open, const Vec3d& soil, double cold, double hot, double fold, double clump) {
    Pile c;
    c.lay(soil, 1.0, Pile::Soil);
    const double all = f.turf + f.straw + f.heath + f.bracken + f.sedge;
    // (Half of a bush seen from above is its own shade.)
    const auto bushes = [&] { c.lay(mix(Vec3d(0.082, 0.082, 0.050), Vec3d(0.100, 0.094, 0.060), hot), std::min(0.85, 1.25 * f.scrub), Pile::Plants); };
    if (all <= 0.0) { bushes(); return c; }
    // Dry grass ripens unevenly: bleached on the dry backs, olive in the dips, rust where an older kind stands.
    const Vec3d straw = mix(Vec3d(0.140, 0.121, 0.057), Vec3d(0.205, 0.164, 0.082), hot) * (1.0 + 0.3 * fold);
    const Vec3d heath = mix(Vec3d(0.062, 0.057, 0.030), Vec3d(0.073, 0.061, 0.034), cold); // (peat and stems; the plants bring their own flowers)
    const Vec3d bracken = mix(Vec3d(0.070, 0.090, 0.022), Vec3d(0.120, 0.080, 0.028), saturate(0.5 + 1.6 * fold));
    const Vec3d sedge = Vec3d(0.098, 0.100, 0.034);
    const Vec3d turf = mix(open, straw, 0.22); // (last year's blades among this year's)
    // (Low bushes lie over one another: a few already hide the ground, and they stand in the clumps that scatterLowPlants plants. Painted evenly
    // by their share the heath ended in a ring where its bushes did.)
    const double grass = std::max(1e-6, all - f.heath), covered = f.heath > 0.0 ? 1.0 - std::exp(-2.4 * f.heath * (0.12 + 0.84 * clump)) : 0.0;
    const Vec3d mean = mix((turf * f.turf + straw * f.straw + bracken * f.bracken + sedge * f.sedge + heath * (f.heath * 1e-3)) * (1.0 / (grass + f.heath * 1e-3)), heath, covered);
    c.lay(mean, saturate(all / std::max(1.0 - f.scrub, 1e-3)), Pile::Plants);
    bushes();
    return c;
}

double dryness(double moisture);
double plainsDamp(const Landform& form, double moisture);

Pile livingColour(const TerrainModel& t, const NatureParams& p, const Vec3d& dir, const TerrainSample& s, const NatureSample& n, const Look& w,
                   double fineM) {
    const double r = p.radiusM;
    static const Vec3d rocks[] = {{0.062, 0.062, 0.064}, {0.115, 0.108, 0.100}, {0.170, 0.158, 0.142}, {0.225, 0.190, 0.150}, {0.280, 0.262, 0.232}};
    const double cold = 1.0 - smoothstep(-3.0, 8.0, w.warmC), hot = smoothstep(16.0, 27.0, w.warmC);
    // What grows where nothing shades it, from bare desert to water meadow.
    static const Vec3d warm[] = {{0.400, 0.300, 0.178}, {0.305, 0.235, 0.125}, {0.205, 0.172, 0.072}, {0.125, 0.126, 0.046}, {0.088, 0.104, 0.038}, {0.067, 0.086, 0.032}};
    static const Vec3d mild[] = {{0.290, 0.232, 0.146}, {0.225, 0.186, 0.098}, {0.160, 0.145, 0.060}, {0.098, 0.107, 0.043}, {0.077, 0.094, 0.039}, {0.060, 0.077, 0.034}};
    static const Vec3d chill[] = {{0.200, 0.170, 0.130}, {0.165, 0.140, 0.090}, {0.125, 0.112, 0.062}, {0.096, 0.094, 0.048}, {0.080, 0.084, 0.043}, {0.066, 0.076, 0.042}};
    const double damp = saturate(w.rain + 0.10 * w.fold + 0.16 * smoothstep(0.35, 0.62, n.flow) - 0.10 * smoothstep(0.10, 0.40, w.slope) + plainsDamp(w.form, w.rain));
    Vec3d open = mix(mix(along(mild, damp), along(warm, damp), hot), along(chill, damp), cold);
    // Soil shows through where it is dry, the colour of the rock beneath it.
    Vec3d rock = along(rocks, saturate(n.rock + 0.25 * w.fold));
    rock = mix(rock, times(rock, beds(p, dir, s.heightM, fineM)), 0.30 + 0.70 * n.hard);
    const double rust = smoothstep(0.52, 0.70, gradientNoise3(dir * (r / 140000.0), p.seed + 26520u) + 0.5);
    rock = mix(rock, times(rock, Vec3d(1.28, 0.99, 0.80)), 0.6 * rust * (1.0 - 0.6 * cold));
    open = mix(open, mix(rock, open, 0.5), (1.0 - smoothstep(0.12, 0.45, damp)) * 0.45);
    Vec3d soil = mix(mix(Vec3d(0.150, 0.108, 0.066), rock, 0.35), Vec3d(0.075, 0.056, 0.038), smoothstep(0.35, 0.75, damp));
    // The soils of a plain differ where nothing covers them: pale gravel on its backs, dark clay between, sand in the beds of its storm lines.
    const double bareLand = 1.0 - smoothstep(0.30, 0.62, damp), stony = std::max(0.0, -w.form.soil), clay = std::max(0.0, w.form.soil);
    if (w.form.soil != 0.0) {
        // (Measured on satellite pictures of the Karoo, Namaqualand and the Kazakh steppe: rust beside grey olive, plates of dark stone, pale lime.)
        const double rusty = std::max(0.0, w.form.iron), limy = std::max(0.0, -w.form.iron);
        const Vec3d ruddy = mix(Vec3d(1.0, 1.0, 1.0), cold > 0.5 ? Vec3d(1.06, 0.94, 0.86) : Vec3d(1.20, 0.92, 0.76), rusty), grey = mix(Vec3d(1.0, 1.0, 1.0), Vec3d(0.98, 1.08, 1.20), limy);
        const Vec3d stone = mix(mix(rock, Vec3d(0.105, 0.084, 0.069), 0.75), Vec3d(0.248, 0.204, 0.153), smoothstep(-0.25, 0.45, limy - 0.7 * rusty)) * (1.0 + 0.25 * w.fold);
        const Vec3d heavy = mix(Vec3d(0.70, 0.62, 0.57), Vec3d(0.70, 0.76, 0.74), cold);
        for (Vec3d* one : {&open, &soil}) {
            *one = mix(*one, times(times(*one, ruddy), grey), bareLand);
            *one = mix(*one, stone, 0.66 * smoothstep(0.10, 0.95, stony) * bareLand);
            *one = mix(*one, times(*one, heavy), 0.90 * clay * bareLand);
        }
    }
    const Vec3d silt = mix(Vec3d(0.300, 0.246, 0.180), Vec3d(0.310, 0.215, 0.138), std::max(0.0, w.form.iron));
    open = mix(open, silt, 0.78 * w.form.bed * bareLand);
    soil = mix(soil, silt, 0.78 * w.form.bed * bareLand);
    // A pan from its shore inward: damp dark mud, grey silt, and salt in patches over the lowest.
    const double deep = w.form.pan;
    Vec3d mud = mix(Vec3d(0.140, 0.114, 0.085), Vec3d(0.250, 0.208, 0.155), smoothstep(0.18, 0.60, deep + 0.35 * w.fold));
    mud = mix(mud, Vec3d(0.400, 0.365, 0.300), smoothstep(-0.03, 0.18, w.fold + 0.10 * (deep - 0.7)) * smoothstep(0.62, 0.98, deep)); // (only the great ones have salt)
    Pile c;
    c.lay(open, 1.0, Pile::Soil);
    c.lay(open, smoothstep(0.10, 0.42, damp), Pile::Plants);
    if (w.share > 0.0) {
        const Pile g = growth(wildFlora(t, dir, s, w.slopeDeg, w.climate, n.flow, fineM), open, soil, cold, hot, w.fold, heathClump(dir, r, t.params().seed, fineM));
        c.c = mix(c.c, g.c, w.share);
        for (int i = 0; i < 4; ++i) { c.part[i] = lerpd(c.part[i], g.part[i], w.share); }
        c.lay(mud, 0.92 * smoothstep(0.03, 0.30, deep) * dryness(w.rain) * w.share, Pile::Soil);
        // Turf torn to the soil, greener growth along a small stream, and in its bed washed stones and silt.
        if (w.form.brook > 0.0) { c.lay(mix(open, Vec3d(0.066, 0.088, 0.032), 0.55 * smoothstep(0.14, 0.40, damp) * (1.0 - 0.5 * cold)), 0.55 * w.form.brook * (1.0 - w.form.cut) * w.share, Pile::Plants); }
        if (w.form.scar > 0.0) { c.lay(soil, 0.85 * w.form.scar * w.share, Pile::Soil); }
        if (w.form.cut > 0.0) { c.lay(mix(mix(rock, soil, 0.55), silt, 0.35), 0.72 * w.form.cut * w.share, Pile::Stones); }
        // Under trees lies what fell from them, with moss where it stays damp.
        const double moss = smoothstep(0.45, 0.75, damp) * smoothstep(-0.05, 0.22, w.fold) * (1.0 - hot);
        c.lay(mix(mix(Vec3d(0.066, 0.046, 0.030), Vec3d(0.098, 0.066, 0.036), 1.0 - cold), Vec3d(0.046, 0.060, 0.019), 0.8 * moss), 0.86 * w.litter * w.share, Pile::Soil);
    }
    // Rock where it is too steep for soil, sooner where it is dry, cold or scraped bare.
    // (Turf holds on a damp mountainside up to 35 or 40 degrees, and the rock comes through it on ribs and steps first; where it is dry 20 are enough.)
    const double holds = 0.34 + 0.52 * smoothstep(0.15, 0.75, w.rain) - 0.12 * cold;
    const auto bareAt = [&](double slope) { return smoothstep(holds - 0.14, holds + 0.12, slope + lerpd(0.07, 0.17, smoothstep(0.15, 0.75, w.rain)) * w.fold + 0.10 * static_cast<double>(s.wearMask)); };
    double bare = bareAt(w.slope) * (1.0 - 0.6 * w.cover), ledged = bare * (1.0 - smoothstep(0.90, 1.70, w.slope));
    if (p.farShares > 0.0 && w.share > 0.0 && fineM > 15.0) {
        double inside[4], rock4 = 0.0, green4 = 0.0; slopesInside(w.seenSlope, n.rugged, fineM, inside);
        for (const double slope : inside) { const double one = bareAt(slope); rock4 += 0.25 * one; green4 += 0.25 * one * (1.0 - smoothstep(0.90, 1.70, slope)); }
        // (Crowns stand on the gentler shares: what is wood is not bare.)
        const double on = p.farShares * smoothstep(15.0, 70.0, fineM), clear = std::min(1.0, 1.0 - w.cover + 0.4 * w.cover * rock4);
        bare = lerpd(bare, std::min(rock4, clear), on); ledged = lerpd(ledged, std::min(green4, clear), on);
    }
    const Vec3d scree = mix(rock, Vec3d(0.19, 0.175, 0.155), 0.45) * 1.08;
    c.lay(scree, 0.55 * w.rubble * (1.0 - w.cover), Pile::Stones);
    c.lay(rock, lerpd(w.builtRock, bare, w.share), Pile::Rock);
    // Where it rains, heath and moss sit on every ledge up to where nothing holds; a dry or frozen cliff is bare stone. (From this the shader knows which.)
    if (p.greenLedges > 0.0 && w.share > 0.0) {
        c.lay(Vec3d(0.082, 0.088, 0.038), 0.34 * p.greenLedges * ledged * w.share * smoothstep(0.38, 0.62, w.rain) * smoothstep(-1.0, 4.0, w.warmC) * smoothstep(-0.40, 0.15, w.fold), Pile::Plants);
    }
    volcanic(c, w.form, w, smoothstep(0.35, 0.6, w.rain) * smoothstep(-3.0, 2.0, w.warmC), lavaSoil(t, w.form, w.climate), p.lavaGrowth, p.lavaTone);
    // High fells: moss, lichen and stones before the snow begins.
    const double fell = (1.0 - smoothstep(-2.0, 4.5, w.warmC)) * (1.0 - bare);
    // (On level ground they part: gravel swept bare on the backs, moss where the melt runs and lies.)
    const double wet = saturate(w.form.swale + 0.8 * w.form.rim + 0.55 * clay), moor = saturate(0.45 + 0.8 * w.fold + 0.6 * wet - 0.55 * stony);
    c.lay(mix(mix(rock, Vec3d(0.205, 0.190, 0.168), 0.45 * stony), mix(Vec3d(0.105, 0.098, 0.055), Vec3d(0.060, 0.066, 0.030), wet), moor), 0.6 * fell, Pile::Stones);
    // Sand by the sea, gravel by the rivers.
    if (s.heightM < 9.0) {
        const double edge = s.heightM + 2.2 * w.fold;
        const double beach = (1.0 - smoothstep(2.3, 3.5, edge)) * (1.0 - smoothstep(0.12, 0.30, w.slope)) * w.shore;
        // Dry sand above the reach of the waves, dark and wet within it, and shingle in some bays.
        Vec3d sand = mix(Vec3d(0.36, 0.285, 0.185), Vec3d(0.45, 0.39, 0.29), hot);
        sand = mix(sand, times(sand, Vec3d(0.46, 0.45, 0.46)), 1.0 - smoothstep(0.25, 0.75, s.heightM));
        const double shingle = smoothstep(0.02, 0.20, gradientNoise3(dir * (r / 1900.0), p.seed + 26530u) + 0.5 * w.fold);
        c.lay(sand, lerpd(w.builtSand, beach, w.share), Pile::Sand);
        c.lay(mix(rock, Vec3d(0.17, 0.155, 0.135), 0.4), beach * w.share * shingle * smoothstep(0.5, 1.6, edge), Pile::Stones);
        c.lay(rock, w.shore * w.share * smoothstep(0.24, 0.36, w.fold + 0.8 * w.slope) * (1.0 - smoothstep(1.0, 3.0, s.heightM)), Pile::Rock); // skerries
        if (n.heightM < 12.0 && s.heightM < 3.6 && s.heightM > -1.5 && p.strand > 0.0) {
            const double sheltered = t.shelterAt(dir) * w.share * p.strand * (1.0 - smoothstep(0.03, 0.07, w.slope)) * (1.0 - smoothstep(6.0, 12.0, n.heightM));
            // Mud on the flats, darker where water still stands, with a green film on the higher parts;
            const double lies = (1.0 - smoothstep(0.75, 1.15, s.heightM)) * sheltered;
            const double film = smoothstep(0.05, 0.30, gradientNoise3(dir * (r / 130.0), p.seed + 26540u) + 0.5 * w.fold) * smoothstep(0.25, 0.7, s.heightM);
            c.lay(mix(mix(Vec3d(0.105, 0.088, 0.066), Vec3d(0.195, 0.165, 0.125), smoothstep(0.05, 0.75, s.heightM)), Vec3d(0.095, 0.105, 0.040), 0.65 * film) * (p.shores > 0.0 ? 1.25 : 1.0), 0.92 * lies, p.shores > 0.0 ? Pile::Sand : Pile::Soil);
            if (p.shores > 0.0 && lies > 0.0) {
                // Weed and eelgrass lie flat on the lowest ground; and where currents meet they have heaped up shells, pale banks a few metres wide.
                const double seen = 1.0 - smoothstep(6.0, 26.0, fineM), torn = gradientNoise3(dir * (r / 5.5), p.seed + 26561u) * seen;
                const double weed = smoothstep(0.10, 0.30, gradientNoise3(dir * (r / 52.0), p.seed + 26560u) + 0.45 * torn) * smoothstep(-0.9, 0.0, s.heightM) * (1.0 - smoothstep(0.28, 0.55, s.heightM));
                c.lay(Vec3d(0.050, 0.060, 0.022), 0.80 * lies * weed, Pile::Plants);
                const double line = std::fabs(gradientNoise3(dir * (r / 330.0), p.seed + 26562u) + 0.10 * gradientNoise3(dir * (r / 41.0), p.seed + 26563u)), wide = 0.010 + 0.0016 * fineM;
                const double shells = std::min(1.0, 0.014 / wide) * (1.0 - smoothstep(0.4 * wide, wide, line)) * smoothstep(-0.05, 0.20, gradientNoise3(dir * (r / 120.0), p.seed + 26564u) + 0.3 * torn) * smoothstep(0.18, 0.40, s.heightM);
                c.lay(Vec3d(0.40, 0.365, 0.30), 0.75 * lies * shells, Pile::Stones);
            }
            // salt marsh on the step above it, in stands of one plant each: grey-green, straw and rust.
            const Vec3d swept = dir + Vec3d(gradientNoise3(dir * (r / 90.0), p.seed + 26543u), gradientNoise3(dir * (r / 90.0), p.seed + 26546u + 7u), gradientNoise3(dir * (r / 90.0), p.seed + 26546u + 8u)) * (30.0 / r);
            const double stand = 0.55 * gradientNoise3(swept * (r / 165.0), p.seed + 26541u) + 0.40 * gradientNoise3(swept * (r / 47.0), p.seed + 26542u)
                               + 0.30 * gradientNoise3(dir * (r / 14.0), p.seed + 26544u) * smoothstep(1.0, 2.5, 14.0 / std::max(fineM, 0.01)) + 0.10 * (s.heightM - 1.9);
            const Vec3d marsh = mix(mix(Vec3d(0.086, 0.094, 0.046), Vec3d(0.138, 0.122, 0.060), smoothstep(-0.10, 0.14, stand)), Vec3d(0.116, 0.080, 0.047), 0.75 * smoothstep(0.20, 0.36, stand));
            c.lay(marsh, 0.9 * sheltered * smoothstep(0.88, 1.06, s.heightM + 0.20 * w.fold) * (1.0 - smoothstep(2.2, 3.5, s.heightM + 0.8 * w.fold)), Pile::Plants);
            // What the highest tides left behind, thin dark lines one above the other, broken here and there.
            const double tilt = std::max(w.slope, 0.004);
            for (int i = 0; i < 3; ++i) {
                const double level = 0.92 + 0.34 * i + 0.10 * gradientNoise3(dir * (r / 60.0), p.seed + 26545u + static_cast<uint32_t>(i));
                const double off = std::fabs(s.heightM - level) / tilt, wide = 1.3 + 0.5 * fineM;
                c.lay(Vec3d(0.062, 0.046, 0.030), (0.80 - 0.18 * i) * std::min(1.0, 2.6 / wide) * (1.0 - smoothstep(0.5 * wide, wide, off)) * beach * w.share * (1.0 - 0.7 * sheltered)
                      * smoothstep(-0.20, 0.05, gradientNoise3(dir * (r / 34.0), p.seed + 26550u + static_cast<uint32_t>(i))), Pile::Stones);
            }
        }
    }
    if (s.riverDistanceM < 60.0 && s.waterHeightM > kNoWaterM * 0.5 && s.heightM > 14.0) {
        const double up = s.heightM - s.waterHeightM;
        // (Some metres of gravel: a coarse picture would catch it at every third point only and draw a string of beads.)
        c.lay(Vec3d(0.21, 0.19, 0.16), 0.85 * (1.0 - smoothstep(2.0, 8.0, fineM)) * (1.0 - smoothstep(0.35, 1.7, up + 0.9 * w.fold)), Pile::Stones);
    }
    if (s.riverBar > 0.0 && s.riverDistanceM < 90.0) { // (pale sand and fine gravel, wide enough to be seen from the air)
        c.lay(Vec3d(0.33, 0.29, 0.22), 0.95 * s.riverBar * (1.0 - smoothstep(8.0, 24.0, fineM)) * (1.0 - smoothstep(0.75, 1.55, s.heightM - s.waterHeightM + 0.35 * w.fold)), Pile::Sand);
    }
    // The low bank under a city's quay walls (-MeridianBank): silt with drifts of gravel, dark and wet up to a line that wanders, weed where the water comes and goes. (heightM is the height over the water there.)
    if (s.bankShare > 0.0) {
        const auto drift = [&](double wideM, uint32_t own) { return gradientNoise3(dir * (r / wideM), p.seed + own) * smoothstep(1.0, 2.5, wideM / std::max(fineM, 0.01)); };
        const double broad = drift(23.0, 26571u), small = drift(4.5, 26572u), up = s.heightM + 0.45 * broad + 0.25 * small;
        const double there = smoothstep(0.08, 0.42, s.bankShare + 0.22 * broad + 0.10 * small) * (1.0 - smoothstep(12.0, 40.0, fineM));
        const double gravel = smoothstep(-0.05, 0.30, broad + 0.6 * small), soaked = 1.0 - smoothstep(0.55, 1.15, up);
        c.lay(times(mix(Vec3d(0.205, 0.175, 0.130), Vec3d(0.250, 0.235, 0.205), gravel), Vec3d(1.0, 1.0, 1.0) * (1.0 - 0.48 * soaked)), 0.94 * there, gravel > 0.5 ? Pile::Stones : Pile::Sand);
        c.lay(Vec3d(0.050, 0.056, 0.026), 0.55 * there * smoothstep(-0.25, 0.05, up) * (1.0 - smoothstep(0.25, 0.55, up)) * smoothstep(-0.2, 0.25, small + 0.5 * gravel), Pile::Stones);
    }
    c.lay(Vec3d(0.46, 0.30, 0.15), smoothstep(0.4, 5.0, n.sandM) * w.share, Pile::Sand);
    // The green belt that a river waters. (The water itself: riverShare.)
    if (s.riverHalfM > 0.0 && fineM > 0.8 * s.riverHalfM && s.heightM > -0.3) { // (not on along the bed of the sea)
        const double half = s.riverHalfM, wide = std::max(fineM, half);
        const double belt = (1.0 - smoothstep(4.0 * half + 0.4 * wide, 9.0 * half + 60.0 + wide, s.riverMiddleM)) * (1.0 - smoothstep(0.35, 0.65, w.rain));
        c.lay(mix(Vec3d(0.075, 0.088, 0.034), open, 0.25), 0.6 * belt, Pile::Plants);
    }
    (void)t;
    return c;
}

// The trees from above: near black-green conifers in the cold, lighter broadleaf where it is warm and
// wet, darkest in the rain forest. The tone is a place on that scale, so a patch can carry one number.
double canopyTone(double needles, double warmC, double rain) {
    return (1.0 - needles) * (0.5 + 0.5 * smoothstep(16.0, 27.0, warmC) * smoothstep(0.55, 0.8, rain));
}

} // namespace

namespace {
double dryness(double moisture) { return 1.0 - smoothstep(0.32, 0.50, moisture); }
// What the lie of a plain adds to the damp of its ground: a third as much where it rains enough for all of it.
double plainsDamp(const Landform& form, double moisture) {
    return (0.15 * form.swale + 0.15 * form.rim + 0.07 * form.soil) * lerpd(0.45, 1.0, dryness(moisture));
}
} // namespace

void slopesInside(double seen, double rugged, double fineM, double (&slope)[4]) {
    static constexpr double part[4] = {0.72, 1.08, 1.35, 1.75}, whole[4] = {0.85, 1.65, 2.50, 4.15};
    const double blind = smoothstep(std::log2(60.0), std::log2(1000.0), std::log2(std::max(fineM, 1.0)));
    for (int k = 0; k < 4; ++k) { slope[k] = (1.0 - blind) * part[k] * seen + blind * whole[k] * rugged; }
}

double lavaSoil(const TerrainModel& terrain, const Landform& form, const Climate& climate) {
    const double grown = terrain.nature() ? terrain.nature()->lavaGrowth : 0.0;
    if (grown <= 0.0 || form.lava <= 0.0) { return 0.0; }
    return grown * smoothstep(0.40, 0.60, climate.moisture) * smoothstep(-2.0, 3.0, climate.temperatureC) * smoothstep(0.52, 0.86, form.pocket);
}

Flora wildFlora(const TerrainModel& terrain, const Vec3d& dir, const TerrainSample& s, double slopeDeg, const Climate& climate,
                double flow, double fineM) {
    Flora f;
    const double r = terrain.radiusM(), cold = climate.temperatureC;
    const uint32_t seed = terrain.params().seed + 26700u;
    // (A hummock or a tussock has a flank too, but keeps its water and its grass: what dries out and washes bare is a hillside.)
    const double flank = std::tan(std::min(slopeDeg, 60.0) * kPi / 180.0), little = terrain.nature() ? 0.22 * terrain.nature()->bumps * (1.0 - smoothstep(0.35, 0.70, flank)) : 0.0;
    const double slope = std::max(std::min(flank, 0.08), flank - little);
    const double hollow = static_cast<double>(s.flowMask), rib = static_cast<double>(s.wearMask);
    const Landform form = terrain.landformAt(dir, std::max(fineM, 2.0));
    const double rise = clampd(form.rise, -1.0, 1.0); // (water stands in the hollows of a plain and leaves its rises dry)
    const double damp = saturate(climate.moisture - 0.14 * rise + 0.20 * smoothstep(0.35, 0.62, flow) + 0.22 * hollow - 0.18 * rib - 0.12 * smoothstep(0.12, 0.45, slope)
                                 + 0.14 * (1.0 - smoothstep(4.0, 120.0, s.bankM()))
                                 + plainsDamp(form, climate.moisture));
    // (The back of a swell and the poorer soil of a plain bear another grass sooner than none.)
    const double roots = damp + (terrain.nature() && terrain.nature()->bumps > 0.0 ? 0.11 * std::max(0.0, rise) + 0.6 * std::max(0.0, -plainsDamp(form, climate.moisture)) : 0.0);
    // Chance at four sizes; what is too fine to be seen blunts the edges instead.
    double lost = 0.0;
    const auto chance = [&](double wide, uint32_t salt) {
        const double seen = smoothstep(1.0, 2.5, wide / std::max(fineM, 1.0e-6));
        lost += 0.25 * (1.0 - seen);
        return seen > 0.0 ? seen * gradientNoise3(dir * (r / wide), seed + salt) : 0.0;
    };
    const double a = chance(640.0, 0), b = chance(170.0, 1), c = chance(46.0, 2), d = chance(13.0, 3);
    const auto stand = [&](double suits) { return smoothstep(-0.15 - 0.35 * lost, 0.15 + 0.35 * lost, suits); };
    const double crack = lavaSoil(terrain, form, climate);
    const double grows = smoothstep(0.08, 0.36, roots) * smoothstep(-3.0, 3.0, cold) * (1.0 - std::max(form.lava * lerpd(0.5, 0.95, form.fresh) * (1.0 - 0.94 * crack), 0.8 * form.cone))
                       * (1.0 - 0.95 * smoothstep(0.05, 0.40, form.pan) * dryness(climate.moisture));
    f.rise = rise;
    // Grey bushes stand where grass gives up, thickest along the lines that a storm fills and about the pans, in open groves elsewhere.
    if (const double dry = dryness(climate.moisture) * smoothstep(1.0, 7.0, cold) * (1.0 - form.lava) * (1.0 - smoothstep(0.05, 0.40, form.pan)); dry > 0.0 && terrain.nature() && terrain.nature()->plains > 0.0) {
        f.scrub = 0.62 * dry * smoothstep(0.02, 0.14, damp) * (1.0 - 0.8 * form.bed)
                * std::max(0.85 * smoothstep(-0.22, 0.62, 0.45 * a + 0.55 * b + 0.45 * c + 0.40 * d - 0.12 * form.soil), std::max(form.swale, 0.9 * form.rim) * smoothstep(-0.30, 0.25, 0.4 * c + 0.5 * d + 0.10));
    }
    if (grows <= 0.0) { f.scuff = 1.0 - f.scrub; return f; }
    double left = 1.0 - f.scrub;
    const auto take = [&](double& to, double share) { to = left * saturate(share); left -= to; };
    take(f.scuff, stand(0.42 * d + 0.30 * c - 0.40 + 0.35 * rib + 0.30 * smoothstep(0.25, 0.60, slope) + 0.45 * (0.34 - roots)));
    take(f.sedge, stand(1.6 * (damp - 0.66) + 0.5 * a + 0.35 * b + 0.2 * c - 0.9 * slope - 1.1 * rise) * smoothstep(1.0, 5.0, cold));
    take(f.heath, stand(0.55 * a - 0.45 * b + 0.30 * c - 0.05 - 0.055 * std::fabs(cold - 6.0) + 0.5 * smoothstep(0.05, 0.25, slope) * smoothstep(0.35, 0.55, damp)));
    take(f.bracken, stand(-0.60 * a + 0.50 * b + 0.25 * d - 0.24 + 0.7 * smoothstep(0.06, 0.24, slope) - 0.07 * std::fabs(cold - 12.0)) * smoothstep(0.36, 0.52, damp));
    take(f.straw, stand(0.45 * a + 0.55 * b + 0.22 * c + 1.5 * (0.50 - damp) - 0.05 + 0.45 * rise));
    f.turf = left;
    if (crack > 0.0) {
        // (Thin sour soil over rock: heather and bilberry with some sedge where water stands, hardly any meadow.)
        const double sour = 0.8 * form.lava, given = sour * (f.turf + f.straw + f.bracken + f.scuff);
        for (double* one : {&f.turf, &f.straw, &f.bracken, &f.scuff}) { *one *= 1.0 - sour; }
        const double boggy = smoothstep(0.70, 1.0, form.pocket) * smoothstep(0.55, 0.72, damp);
        f.sedge += 0.40 * boggy * given; f.heath += (1.0 - 0.40 * boggy) * given;
    }
    for (double* one : {&f.turf, &f.straw, &f.heath, &f.bracken, &f.sedge}) { *one *= grows; }
    f.scuff = 1.0 - (f.turf + f.straw + f.heath + f.bracken + f.sedge + f.scrub);
    return f;
}

double riverShare(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& s, double wideM) {
    const double half = s.riverHalfM, wide = std::max(wideM, 0.01), reach = half + 0.5 * wide;
    if (half <= 0.0 || s.riverMiddleM >= reach || s.heightM < -0.3) { return 0.0; }
    // (The part of the texel's width between the banks.)
    const double from = std::max(s.riverMiddleM - 0.5 * wide, -half), to = std::min(s.riverMiddleM + 0.5 * wide, half);
    return std::max(0.0, to - from) / wide * terrain.wildAt(unitDir) * smoothstep(-8.5, -6.5, terrain.temperatureAt(unitDir, s.heightM));
}

WoodCountry woodCountryAt(const TerrainModel& terrain, const Vec3d& unitDir, double fineM) {
    WoodCountry c;
    double on = terrain.nature() ? terrain.nature()->woodCountry * smoothstep(0.55, 1.0, terrain.wildAt(unitDir)) : 0.0; // (the settlements' own country stays as it is)
    if (on <= 0.0) { return c; }
    // (Two woods are approved as they stand, one seen from 4,500 m and one from inside: nothing changes round them.)
    static const auto way = [](double lat, double lon) { lat *= kPi / 180.0; lon *= kPi / 180.0; return Vec3d(std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon), std::sin(lat)); };
    static const Vec3d kept[2] = {way(28.8968, 100.6139), way(7.21, -71.08)};
    for (const Vec3d& one : kept) { on *= smoothstep(40000.0, 75000.0, std::acos(clampd(dot(one, unitDir), -1.0, 1.0)) * terrain.radiusM()); }
    if (on <= 0.0) { return c; }
    const NatureSample land = terrain.natureAt(unitDir, std::max(400.0, fineM));
    // Where a place lies in its own relief: -1 on the floor of a valley, 1 on a crest, whatever the size of the hills. (Height alone made blots of the high country.)
    const double about = std::max(5200.0, 3.0 * fineM), stands = (land.heightM - terrain.natureAt(unitDir, about).heightM) / (14.0 + 950.0 * land.rugged);
    const double plain = 1.0 - smoothstep(0.012, 0.050, land.rugged), high = smoothstep(420.0, 760.0, land.heightM), low = smoothstep(0.10, 0.45, -stands);
    // (Heath keeps to the line of the crest itself, a few hundred metres wide, and has gaps where the wood climbs over; on every broad back it lay like a brush stroke.)
    const double line = (land.heightM - terrain.natureAt(unitDir, std::max(1700.0, 2.0 * fineM)).heightM) / (4.0 + 190.0 * land.rugged), r = terrain.radiusM();
    const double gaps = gradientNoise3(unitDir * (r / 2100.0), terrain.params().seed + 26760u) + 0.6 * gradientNoise3(unitDir * (r / 760.0), terrain.params().seed + 26761u);
    const double crest = smoothstep(0.35, 0.75, stands) * smoothstep(0.30, 0.75, line) * smoothstep(-0.12, 0.16, gaps);
    // A river floods the plain beside it, the wider the more land it drains; between hills only the floor of its valley. Thin soil and wind keep the crests of high country low.
    const double floods = std::max(plain * smoothstep(0.24, 0.36, land.flow), low * smoothstep(0.19, 0.29, land.flow) * (1.0 - smoothstep(0.14, 0.26, length(land.uphill))));
    const double lime = 1.0 - smoothstep(0.40, 0.50, land.rock), sour = smoothstep(0.54, 0.66, land.rock);
    // (Good soil over lime is grazed bare; sour, stony valleys keep most of their wood. All alike, the rivers lay over the country like lace.)
    c.open = on * std::max({(0.95 - 0.50 * smoothstep(0.47, 0.60, land.rock)) * floods, 0.90 * crest * high, 0.22 * plain * lime});
    // The side away from the sun keeps its snow and its damp: from afar the folds of the hills are dark there. (By the equator the sun stands over both, and the side of the hot afternoon is the dry one.)
    const Vec3d pole(0.0, 0.0, unitDir.z >= 0.0 ? 1.0 : -1.0), east = normalized(Vec3d(-unitDir.y, unitDir.x, 1.0e-9)); const double far = smoothstep(0.10, 0.45, std::fabs(unitDir.z));
    const double shade = clampd(-7.0 * dot(land.uphill, pole * far + east * (0.7 * (1.0 - far))), -1.0, 1.0);
    c.needles = on * clampd(0.9 * sour + 0.5 * high + 0.8 * shade - 0.8 * lime - 0.7 * floods, -1.0, 1.0);
    return c;
}

double needleShare(const TerrainModel& terrain, const Vec3d& unitDir, double warmC, double fineM) {
    double base = 1.0 - smoothstep(8.0, 19.0, warmC);
    if (terrain.nature() && terrain.nature()->woodCountry > 0.0) {
        // (In warm country too pines stand on sour rock and high backs, though fewer.)
        const double by = woodCountryAt(terrain, unitDir, fineM).needles; base = clampd(base + (by > 0.0 ? by * lerpd(0.62, 0.50, smoothstep(19.0, 27.0, warmC)) : 0.5 * by), 0.0, 1.0);
    }
    const double r = terrain.radiusM(), seen = smoothstep(1.0, 2.5, 900.0 / std::max(fineM, 1.0));
    if (seen <= 0.0 || base <= 0.0 || base >= 1.0) { return base; }
    const uint32_t seed = terrain.params().seed + 26730u;
    const double n = 0.62 * gradientNoise3(unitDir * (r / 900.0), seed) + 0.38 * gradientNoise3(unitDir * (r / 330.0), seed + 1u) + 1.1 * (base - 0.5);
    return lerpd(base, smoothstep(-0.07, 0.07, n), seen);
}

double standDrawAt(const TerrainModel& terrain, const Vec3d& unitDir) { return 0.5 + 0.5 * gradientNoise3(unitDir * (terrain.radiusM() / 420.0), terrain.params().seed + 8000u); }

double standCoverAt(const TerrainModel& terrain, const Vec3d& unitDir, double warmC, double moisture, double fineM) {
    const StandCover* known = terrain.standCover.get(); if (!known) { return 1.0; }
    const double dry = 1.0 - smoothstep(0.30, 0.50, moisture), needles = 0.04 + 0.92 * needleShare(terrain, unitDir, warmC, fineM), seen = smoothstep(1.0, 2.5, 420.0 / std::max(fineM, 1.0));
    const double at = seen > 0.0 ? clampd(standDrawAt(terrain, unitDir), 0.0, 1.0) * StandCover::kBands - 0.5 : 0.0; const int low = std::clamp(static_cast<int>(std::floor(at)), 0, StandCover::kBands - 2);
    const auto of = [&](int kind) { const float* h = known->hides[kind]; return lerpd(static_cast<double>(known->mean[kind]), lerpd(static_cast<double>(h[low]), static_cast<double>(h[low + 1]), clampd(at - low, 0.0, 1.0)), seen); };
    return dry * of(2) + (1.0 - dry) * (needles * of(1) + (1.0 - needles) * of(0));
}

// (Counted at 2514 places on 31 December: where it is dry or cold the trees planted for a full cover are junipers and stunted oaks, which hide a fifth of the ground, while the paint showed a closed
// wood of round crowns there. 1 where wood closes as it does in damp and mild country. Near settlements the soil holds water for its woods, as in PlanetStands.)
double standRoof(const TerrainModel& terrain, const Vec3d& unitDir, double warmC, double moisture, double cover) {
    const NatureParams* p = terrain.nature();
    if (!p || p->trueRoof <= 0.0) { return 1.0; }
    if (p->townWoods > 0.0 && p->lifeToTowns > 0.0) { moisture = lerpd(moisture, std::max(moisture, 0.54), p->townWoods * (1.0 - terrain.wildAt(unitDir)) * smoothstep(0.15, 0.55, cover)); }
    if (p->groves > 0.0 && moisture < 0.50) { moisture = lerpd(moisture, 0.50, smoothstep(0.0, 0.4, terrain.groveAt(unitDir))); }
    return lerpd(1.0, (0.18 + 0.82 * smoothstep(0.26, 0.50, moisture)) * (0.30 + 0.70 * smoothstep(-1.5, 8.0, warmC)), p->trueRoof);
}

double canopyToneAt(const TerrainModel& terrain, const Vec3d& unitDir, double heightM, double fineM) {
    const Climate climate = terrain.climateAt(unitDir, heightM);
    // (Junipers are as dull a green as spruces.)
    return canopyTone(needleShare(terrain, unitDir, climate.temperatureC, fineM), climate.temperatureC, climate.moisture) * smoothstep(0.15, 0.75, standRoof(terrain, unitDir, std::max(climate.temperatureC, 7.0), climate.moisture, 0.4));
}

Vec3d canopyColour(double tone, double stand) {
    // (Measured in the game's own pictures: a crown with its shaded side and its shadow, over ground of known colour, alike in three climates.)
    static const Vec3d dark[] = {{0.0095, 0.0120, 0.0062}, {0.0118, 0.0130, 0.0053}, {0.0100, 0.0132, 0.0048}};
    static const Vec3d pale[] = {{0.0160, 0.0190, 0.0092}, {0.0196, 0.0214, 0.0087}, {0.0170, 0.0218, 0.0078}};
    return mix(along(dark, tone), along(pale, tone), stand);
}

Vec3d woodFloor(const Vec3d& ground, double trees, double beds) { return mix(ground, Vec3d(0.060, 0.070, 0.027), saturate(trees) * (0.55 + 0.40 * smoothstep(-0.12, 0.12, beds))); }

double woodRoof(double cover, double aslant) { return 1.0 - std::exp(-cover * (0.45 + 0.27 * std::min(aslant, 2.6))); }

SurfaceColour surfaceColourAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg, double fineM) {
    SurfaceColour out;
    const NatureParams* p = terrain.nature();
    if (!p) { return out; }
    const bool desert = terrain.params().terrainKind == EPlanetTerrainKind::Desert;
    const double wild = terrain.wildAt(unitDir);
    out.share = p->lifeToTowns > 0.0 && wild < 1.0 ? terrain.lifeAt(unitDir) : wild;
    NatureSample n = terrain.natureAt(unitDir, fineM);
    const Climate climate = terrain.climateAt(unitDir, sample.heightM);
    const double r = p->radiusM;
    Look w;
    w.share = out.share;
    w.builtRock = w.builtSand = 0.0;
    w.sandNear = desert ? terrain.natureAt(unitDir, std::max(fineM, 14000.0)).sandM : 0.0;
    if (wild < 1.0) {
        // (As coarsely as it is seen: asked as finely as underfoot, a tile of 160 km beside a settlement took over a second for its colour. Near ones keep the exact answer.)
        const GroundMix built = groundMixAt(terrain, unitDir, sample, slopeDeg, fineM > 100.0 ? fineM : 0.0);
        const double clear = std::max(1.0 - built.snow, 0.05);
        w.builtRock = saturate(built.rock / clear);
        w.builtSand = desert ? saturate(built.sand / clear) * smoothstep(0.25, 0.55, terrain.duneProvinceAt(unitDir)) : saturate(built.sand / clear);
        n.flow = lerpd(static_cast<double>(sample.flowMask), n.flow, wild);
        n.rugged *= wild;
    }
    w.shore = 0.0;
    if (!desert && sample.heightM < 9.0) {
        if (fineM > 400.0) { w.shore = 1.0 - smoothstep(0.0, 5.0, sample.heightM); }
        else {
            const Vec3d side = normalized(cross(std::fabs(unitDir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), unitDir)), ahead = cross(unitDir, side);
            const double reach = 170.0 / r;
            for (int i = 0; i < 6 && w.shore < 1.0; ++i) { // (six looks around, until one finds the sea)
                const double turn = i * kPi / 3.0;
                const TerrainSample low = terrain.sampleAt(normalized(unitDir + (side * std::cos(turn) + ahead * std::sin(turn)) * reach), 60.0);
                const bool river = low.waterHeightM > 0.05; // (its bed may lie under the sea's level too)
                if (!river) { w.shore = std::max(w.shore, 1.0 - smoothstep(-0.5, 1.5, low.heightM)); }
            }
        }
    }
    w.slope = std::tan(std::min(slopeDeg, 80.0) * kPi / 180.0);
    w.seenSlope = w.slope;
    // Seen from far off a range is flat, but what lies on it is still what lies on steep ground.
    w.slope = std::max(w.slope, 1.15 * n.rugged * smoothstep(250.0, 1500.0, fineM));
    w.slopeDeg = slopeDeg;
    w.climate = climate;
    if (w.share > 0.0) { w.form = terrain.landformAt(unitDir, fineM); n.sandM *= 1.0 - w.form.aside; n.hard = std::max({n.hard, w.form.canyon, w.form.mesa}); n.alluvium = std::max(n.alluvium, w.form.floor); }
    w.rain = climate.moisture;
    w.warmC = climate.temperatureC;
    w.rubble = static_cast<double>(sample.talusMask);
    // Patchiness at every size that can be seen; no size of it repeats and none of it is drawn too fine.
    double fold = 0.0, much = 0.30, wide = 9000.0;
    for (int i = 0; i < 7; ++i) {
        const double seen = smoothstep(1.0, 2.5, wide / std::max(fineM, 1.0e-6));
        if (seen <= 0.0) { break; }
        fold += much * seen * gradientNoise3(unitDir * (r / wide), p->seed + 26600u + static_cast<uint32_t>(i));
        much *= 0.92;
        wide *= 0.37;
    }
    w.fold = clampd(fold, -0.5, 0.5);
    w.cover = desert ? 0.0 : out.share >= 1.0 ? wildWoods(terrain, unitDir, sample, slopeDeg, climate, fineM) : forestCoverAt(terrain, unitDir, sample, slopeDeg);
    w.litter = w.cover;
    double near = 0.0, roof = 0.0;
    if (!desert && p->trueWoods > 0.0 && w.cover > 0.0 && out.share > 0.0) {
        // (Counted round four views on 31 December: the paint hid 57 to 70 % of the ground and the trees that took its place 48 to 58 %, and up to a third of the glades was painted as wood. From
        // some three kilometres on it goes over, over two sizes of tile, into the far wood as it was approved.)
        near = p->trueWoods * out.share * (1.0 - smoothstep(24.0, 60.0, fineM));
        if (near > 0.0) {
            double moisture = w.rain; // (as PlanetStands reads it: near settlements and in groves the soil holds water)
            if (p->townWoods > 0.0 && p->lifeToTowns > 0.0) { moisture = lerpd(moisture, std::max(moisture, 0.54), p->townWoods * (1.0 - wild) * smoothstep(0.15, 0.55, w.cover)); }
            if (p->groves > 0.0 && moisture < 0.50) { moisture = lerpd(moisture, 0.50, smoothstep(0.0, 0.4, terrain.groveAt(unitDir))); }
            roof = plantedRoofAt(terrain, unitDir, w.cover, w.warmC, moisture, slopeDeg, sample.bankM(), needleShare(terrain, unitDir, w.warmC, fineM), fineM);
            // (Needles and leaves lie under trees. Laid by the cover alone they stayed in every glade when the paint left it, and slopes went red-brown.)
            w.litter = lerpd(w.cover, w.cover * smoothstep(0.18, 0.60, roof), near);
        }
    }
    const Pile pile = desert ? desertColour(terrain, *p, unitDir, sample, n, w, fineM) : livingColour(terrain, *p, unitDir, sample, n, w, fineM);
    const auto real = [](const Vec3d& c) { return Vec3d(clampd(c.x, 0.004, 0.85), clampd(c.y, 0.004, 0.85), clampd(c.z, 0.004, 0.85)); };
    out.ground = real(pile.c);
    out.rock = pile.part[Pile::Rock];
    out.stones = pile.part[Pile::Stones];
    out.sand = pile.part[Pile::Sand];
    out.plants = pile.part[Pile::Plants];
    out.canopy = std::min(1.0, w.cover * (desert || w.cover <= 0.0 ? 1.0 : lerpd(1.0, standCoverAt(terrain, unitDir, w.warmC, w.rain, fineM), out.share))) * (1.0 - out.rock) * (1.0 - out.sand);
    if (!desert && p->farShares > 0.0 && w.cover > 0.0) { // (rock and wood share the texel out between them; the product above took the same ground from the wood twice)
        const double stand = std::min(1.0, w.cover * lerpd(1.0, standCoverAt(terrain, unitDir, w.warmC, w.rain, fineM), out.share)), both = 0.5 * stand * (1.0 - out.rock) + 0.5 * std::min(stand, 1.0 - out.rock);
        out.canopy = lerpd(out.canopy, both * (1.0 - out.sand), p->farShares * smoothstep(15.0, 70.0, fineM) * out.share);
    }
    out.tone = canopyTone(needleShare(terrain, unitDir, w.warmC, fineM), w.warmC, w.rain) * (desert ? 1.0 : smoothstep(0.15, 0.75, standRoof(terrain, unitDir, std::max(w.warmC, 7.0), w.rain, 0.4)));
    if (!desert && p->trueRoof > 0.0) {
        // (Young needle woods are poles and small cones, half as wide as the old ones. In leaf woods the painted crowns already have the age of the trees, and those pictures are approved.)
        const double needles = 1.0 - smoothstep(0.15, 0.40, out.tone), young = needles > 0.0 ? lerpd(0.5 + 0.5 * smoothstep(0.0, 0.5, standAgeAt(terrain, unitDir)), 0.85, smoothstep(150.0, 400.0, fineM)) : 1.0;
        out.canopy *= lerpd(1.0, standRoof(terrain, unitDir, w.warmC, w.rain, w.cover) * lerpd(1.0, young, needles * p->trueRoof), out.share);
    }
    if (near > 0.0) { out.canopy = lerpd(out.canopy, 0.90 * std::min(1.0, roof / 0.66) * (1.0 - out.rock) * (1.0 - out.sand), near); }
    out.albedo = mix(woodFloor(out.ground, 1.6 * out.canopy, w.fold), canopyColour(out.tone, 0.5 + 1.1 * w.fold), woodRoof(out.canopy, 1.0));
    return out;
}

void buildChunkCountry(const TerrainModel& terrain, const NodeId& node, int size, ChunkCountry& out, const ChunkMesh* drawn, const ChunkDetail* known) {
    out.size = 0;
    if (!terrain.nature()) { return; }
    out.size = size;
    out.colour.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
    out.layers.resize(out.colour.size());
    const NodeBounds box = nodeBounds(node);
    const double stepUv = box.size / (size - 1), stepM = nodeEdgeLengthM(node, terrain.radiusM()) / (size - 1);
    const int side = size + 2;
    std::vector<Vec3d> dirs(static_cast<size_t>(side) * side), points(dirs.size());
    std::vector<TerrainSample> samples(dirs.size());
    if (known && (known->ground.empty() || known->size < size)) { known = nullptr; }
    // The nearest texel of the finer picture. (First and last lie on the edges in both, so neighbours still agree there.)
    const auto finer = [&](int k) { return static_cast<int>(std::lround(static_cast<double>(k) * (known->size - 1) / (size - 1))); };
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const size_t i = static_cast<size_t>(y) * side + x;
            if (known && (x == 0 || y == 0 || x > size || y > size)) { continue; }
            dirs[i] = faceUvToDirection(node.face, box.u0 + stepUv * (x - 1), box.v0 + stepUv * (y - 1));
            if (known) { samples[i] = known->ground[static_cast<size_t>(finer(y - 1)) * known->size + finer(x - 1)]; continue; }
            samples[i] = terrain.sampleDrawn(dirs[i], 1.2 * stepM);
            points[i] = dirs[i] * (terrain.radiusM() + samples[i].heightM);
        }
    }
    // (Square roots, so that eight bits are enough for the dark greens.)
    const auto root = [](double v) { return static_cast<uint8_t>(255.0 * std::sqrt(saturate(v)) + 0.5); };
    const auto flat = [](double v) { return static_cast<uint8_t>(255.0 * saturate(v) + 0.5); };
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const size_t i = static_cast<size_t>(y + 1) * side + x + 1;
            Vec3d normal;
            if (known) {
                // The mean of the texels around, narrowing toward the edge, where both neighbours must find the same.
                const int a = finer(x), b = finer(y);
                const auto facing = [&](int p, int q) { return toDouble(known->facings[static_cast<size_t>(q) * known->size + p]); };
                normal = facing(a, b) * 2.0;
                if (x > 0 && y > 0 && x < size - 1 && y < size - 1) { normal = normal + facing(a - 1, b) + facing(a + 1, b) + facing(a, b - 1) + facing(a, b + 1); }
                normal = normalized(normal);
            } else { normal = normalized(cross(points[i + 1] - points[i - 1], points[i + side] - points[i - side])); }
            if (drawn) {
                const DrawnFace face = drawnFaceAt(*drawn, x / (size - 1.0), y / (size - 1.0));
                if (face.steep > 0.0) { normal = normalized(normal * (1.0 - face.steep) + face.normal * face.steep); }
                normal = groundLies(normal, face);
            }
            const double slope = std::acos(clampd(dot(normal, dirs[i]), -1.0, 1.0)) * (180.0 / kPi);
            const SurfaceColour s = surfaceColourAt(terrain, dirs[i], samples[i], slope, stepM);
            uint8_t* c = &out.colour[(static_cast<size_t>(y) * size + x) * 4];
            uint8_t* l = &out.layers[(static_cast<size_t>(y) * size + x) * 4];
            c[0] = root(s.ground.x); c[1] = root(s.ground.y); c[2] = root(s.ground.z); c[3] = flat(s.canopy);
            l[0] = flat(s.rock); l[1] = flat(s.stones); l[2] = flat(s.sand); l[3] = flat(s.plants);
        }
    }
}

} // namespace planet
