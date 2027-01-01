#include "PlanetTerrain.h"

#include "PlanetCubeSphere.h"
#include "PlanetCreeks.h"
#include "PlanetNoise.h"

#include <atomic>
#include <memory>

namespace planet {

namespace {

// Continent values are clamped to this range, which keeps the height bounds tight.
constexpr double kContinentClamp = 1.5;

// Average of (1 - |noise|)^2. A faded-out ridged octave contributes this instead of zero so
// coarse and fine versions of the same mountain keep the same mean height.
constexpr double kRidgedMean = 0.6;

// How far gully ribs are pinched to an edge (0 leaves them round), and the average of the
// pinched wave where neighbouring trains are out of step: lerp(0, 1 - 4/pi, pinch).
constexpr double kGullyPinch = 0.4;
constexpr double kGullyMean = -0.2732 * kGullyPinch;

constexpr double kCrestRounding = 0.058; // sharp alpine crest rounding (in noise units -1..1)

// Octaves of the macro tectonic mountain belts: 5 sharp ridged octaves from the primary belt
// spine down to crisp secondary arêtes and radiating foothill spurs. Coarse callers (such as
// gulliesAt, which passes gullyWavelengthM as minWavelengthM) fade finer octaves out cleanly
// via terrainOctaveWeight so broad-slope calculations stay smooth.
constexpr int kMountainOctaves = 5;

uint32_t octaveSeed(uint32_t seed, int octave) {
    return seed + static_cast<uint32_t>(octave) * 131u;
}

// 1 when the octave is fully resolvable, 0 when it is finer than the caller can show.
double terrainOctaveWeight(double wavelengthM, double minWavelengthM) {
    if (minWavelengthM <= 0.0) {
        return 1.0;
    }
    return saturate(wavelengthM / minWavelengthM - 1.0);
}

// The same for a form that stands alone: a cone, a crater, a sea cliff. An octave of noise may go within one level of detail, being
// small beside the ground it lies on; a hill that did so would be cut off along the border of the patch that no longer has it. It
// sinks by a quarter from one level to the next.
double terrainFormWeight(double widthM, double minWavelengthM) {
    return minWavelengthM <= 0.0 ? 1.0 : saturate((3.0 - std::log2(minWavelengthM / widthM)) * 0.25);
}

// Fractal noise over the sphere in [-1, 1]. Each octave halves wavelength and amplitude.
double fbmOnSphere(const Vec3d& dir, double radiusM, double wavelengthM, int octaves, uint32_t seed,
                   double minWavelengthM) {
    double sum = 0.0;
    double total = 0.0;
    double amplitude = 1.0;
    double wavelength = wavelengthM;
    for (int i = 0; i < octaves; ++i) {
        const double weight = terrainOctaveWeight(wavelength, minWavelengthM);
        if (weight > 0.0) {
            sum += amplitude * weight * gradientNoise3(dir * (radiusM / wavelength), octaveSeed(seed, i));
        }
        total += amplitude;
        amplitude *= 0.5;
        wavelength *= 0.5;
    }
    return sum / total;
}

// A direction nudged sideways by noise, which bends whatever is sampled there: coastlines
// stop following the blobs of the underlying noise and ranges stop running straight.
Vec3d bentDirection(const Vec3d& dir, double radiusM, double wavelengthM, double amountM, uint32_t seed) {
    const Vec3d p = dir * (radiusM / wavelengthM);
    const Vec3d push(gradientNoise3(p, seed), gradientNoise3(p, seed + 1u), gradientNoise3(p, seed + 2u));
    return normalized(dir + push * (amountM / radiusM));
}

// The stamp bank describes outcrops a few kilometres across. Mountain
// chains, passes and piedmonts need a much longer common structure. Warp
// three signed fields in 3D so ridges cross cube faces continuously.
// Distances here are metres, measured on the unflattened planet.
struct RangeShape {
    Vec3d sampleDirection;
    double elevation = 1.0;
    double detail = 1.0;
    double coverage = 0.0;
};

RangeShape shapeRange(const Vec3d& dir, double r, double region, double minWave, uint32_t seed, double weight) {
    const double influence = weight * smoothstep(.025, .31, region) * terrainOctaveWeight(60300., minWave);
    if (influence <= 0.0) return RangeShape{dir};
    const Vec3d g = dir * (r / 28200.);
    const Vec3d fold{gradientNoise3(g, seed), gradientNoise3(g, seed + 1u), gradientNoise3(g, seed + 2u)};
    const Vec3d p = dir*r + fold*6300.;
    const double cut = gradientNoise3(p * (1./60300.), seed + 5u);
    const double flank = gradientNoise3(p * (1./21600.), seed + 7u);
    const double accent = gradientNoise3(p * (1./9600.), seed + 11u);
    const double tooth = gradientNoise3(p * (1./5100.), seed + 31u);
    const auto edge = [](double n, double span) {
        return 1.0 - smoothstep(.0, span, std::abs(n));
    };
    const double spine = edge(cut + .28*flank + .062*accent, .52);
    const double shoulder = edge(flank + .21*accent, .46);
    const double spur = edge(accent + .24*tooth, .41);
    const double crowns = terrainOctaveWeight(5100., minWave);
    const double drive = spine * (.46 + .52*shoulder) + .13*shoulder;
    // Thin, branching crest lines feed broad alluvial valleys. At
    // the foot of the range the outcrop silhouettes fade into spurs.
    const double foldPair = lerpd(.43, smoothstep(0., 1., spur), terrainOctaveWeight(9600., minWave));
    const double crease = lerpd(.5, edge(tooth + flank * .44, .53), crowns);
    const double structure = saturate((.04 + drive) * (.57 + .28*foldPair + .15*crease)
                                      + .09 * tooth * crowns);
    const double amplification = .15 + 1.40 * structure;
    const double relief = .047 + .745 * structure*structure;
    const double warpM = 2780. * weight * smoothstep(.025, 1., region) * terrainOctaveWeight(28200., minWave);
    return RangeShape{normalized(dir + fold * (warpM / r)),
                      lerpd(1., amplification, influence),
                      lerpd(1., relief * lerpd(.39, 1., smoothstep(.05, .65, region)), influence), influence};
}

// Macro tectonic mountain belts: 5-octave sharp ridged multifractal crossed by a 3-octave
// transverse peak/pass interference field and shaped with a concave-up alpine profile so ranges
// break into distinct pyramidal summits, deep V-shaped mountain passes/cols, and radiating
// foothill spurs rather than flat uniform caterpillar walls.
double mountainsOnSphere(const Vec3d& dir, double radiusM, double wavelengthM, int octaves, uint32_t seed,
                         double minWavelengthM) {
    double sum = 0.0;
    double total = 0.0;
    double amplitude = 1.0;
    double wavelength = wavelengthM;
    double carry = 1.0;
    for (int i = 0; i < octaves; ++i) {
        const bool ridged = i < 5;
        const double mean = ridged ? kRidgedMean : 0.5;
        const double weight = terrainOctaveWeight(wavelength, minWavelengthM);
        double shape = mean;
        if (weight > 0.0) {
            const double n = gradientNoise3(dir * (radiusM / wavelength), octaveSeed(seed, i));
            const double ridge = 1.0 + kCrestRounding - std::sqrt(n * n + kCrestRounding * kCrestRounding);
            shape = lerpd(mean, ridged ? ridge * ridge : 0.5 + 0.5 * n, weight);
        }
        const double signal = shape * carry;
        sum += amplitude * signal;
        total += amplitude;
        if (ridged) {
            carry = clampd(0.28 + signal * 1.42, 0.0, 1.0);
        }
        amplitude *= ridged ? 0.5 : 0.45;
        wavelength *= 0.5;
    }
    double raw = sum / total;

    // 3-octave cross-ridge peak/pass interference field (domain-warped at 0.72x belt wavelength):
    // carves deep transverse V-shaped passes, glacial cols, and saddles right through the macro
    // belt, breaking long uniform walls into distinct towering pyramidal summits.
    double crossRaw = kRidgedMean;
    const double crossStartWl = wavelengthM * 0.72;
    if (terrainOctaveWeight(crossStartWl, minWavelengthM) > 0.0) {
        const Vec3d crossBent = bentDirection(dir, radiusM, wavelengthM * 1.15, wavelengthM * 0.24, seed + 3050u);
        double crossSum = 0.0;
        double crossTotal = 0.0;
        double crossAmp = 1.0;
        double crossWl = crossStartWl;
        for (int ci = 0; ci < 3; ++ci) {
            const double cw = terrainOctaveWeight(crossWl, minWavelengthM);
            double cs = kRidgedMean;
            if (cw > 0.0) {
                const double cn = gradientNoise3(crossBent * (radiusM / crossWl), octaveSeed(seed + 3100u, ci));
                const double cr = 1.0 + 0.045 - std::sqrt(cn * cn + 0.045 * 0.045);
                cs = lerpd(kRidgedMean, cr * cr, cw);
            }
            crossSum += crossAmp * cs;
            crossTotal += crossAmp;
            crossAmp *= 0.52;
            crossWl *= 0.5;
        }
        crossRaw = crossSum / crossTotal;
    }
    // Modulate across [0.38, 1.18]: deep V-shaped passes/cols where crossRaw is low, soaring
    // pyramidal summits where primary and transverse ridges intersect.
    raw *= 0.38 + 0.80 * crossRaw;

    // Concave-up alpine summit sharpening: valley bases flare smoothly into organic radiating
    // foothill spurs while summits soar sharply to crisp pyramidal peaks without flat-top clipping.
    const double clampedRaw = clampd(raw, 0.0, 1.18);
    return std::pow(clampedRaw, 1.32);
}

// Three repeatable numbers in [-0.5, 0.5) for a lattice point.
Vec3d latticeJitter(int64_t x, int64_t y, int64_t z, uint32_t seed) {
    uint64_t h = mix64(static_cast<uint64_t>(x) * 0x9E3779B97F4A7C15ull ^ mix64(static_cast<uint64_t>(y) + 0x7F4A7C15ull) ^
                       mix64(static_cast<uint64_t>(z) * 0xC2B2AE3D27D4EB4Full + seed));
    const double a = hashToUnit(h) - 0.5;
    h = mix64(h);
    const double b = hashToUnit(h) - 0.5;
    h = mix64(h);
    return Vec3d(a, b, hashToUnit(h) - 0.5);
}

// How far the waves of gullyNoise agree with one another, 1 on flat ground (no waves at all)
// falling to 0 on steep ground. It is also the average of the noise, which is what a mesh too
// coarse to show the gullies should use in their place.
double gullyAgreement(const Vec3d& wave) {
    return std::exp(-1.645 * dot(wave, wave));
}

// Gullies. Running water cuts channels straight down a slope, side by side, and the channels
// join as they go. This is that pattern without the water: waves that vary ACROSS the slope
// (`wave` is the across-slope direction scaled by steepness, in cycles per unit of p), so their
// crests and troughs run downhill. Each lattice point starts its own train of waves from a
// jittered spot; where trains meet out of step, crests fork and merge. On flat ground the waves
// stretch out to nothing and the value is 1 everywhere, so summits and valley floors are left
// alone. Returns the value in [-1, 1] and how it changes with position, per unit of p.
struct GullySample {
    double value = 1.0;
    Vec3d change;
};
GullySample gullyNoise(const Vec3d& p, const Vec3d& wave, uint32_t seed) {
    const double fx = std::floor(p.x);
    const double fy = std::floor(p.y);
    const double fz = std::floor(p.z);
    const Vec3d f(p.x - fx, p.y - fy, p.z - fz);
    const Vec3d blend(f.x * f.x * (3.0 - 2.0 * f.x), f.y * f.y * (3.0 - 2.0 * f.y), f.z * f.z * (3.0 - 2.0 * f.z));
    const int64_t ix = static_cast<int64_t>(fx);
    const int64_t iy = static_cast<int64_t>(fy);
    const int64_t iz = static_cast<int64_t>(fz);
    double value = 0.0;
    double tilt = 0.0;
    for (int corner = 0; corner < 8; ++corner) {
        const int cx = corner & 1;
        const int cy = (corner >> 1) & 1;
        const int cz = (corner >> 2) & 1;
        const double weight = (cx ? blend.x : 1.0 - blend.x) * (cy ? blend.y : 1.0 - blend.y) * (cz ? blend.z : 1.0 - blend.z);
        const Vec3d from = f - Vec3d(cx, cy, cz) - latticeJitter(ix + cx, iy + cy, iz + cz, seed);
        const double phase = 2.0 * kPi * dot(from, wave);
        value += weight * std::cos(phase);
        tilt -= weight * std::sin(phase);
    }
    GullySample out;
    out.value = value;
    out.change = wave * (2.0 * kPi * tilt);
    return out;
}

// The same for the open country, with the eight waves side by side and a short series for each (right to a hundred thousandth):
// they were a sixth of all the work on new land. The older places keep the one above, to the last bit.
GullySample gullyWaves(const Vec3d& p, const Vec3d& wave, uint32_t seed) {
    const double fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    const Vec3d f(p.x - fx, p.y - fy, p.z - fz);
    const Vec3d blend(f.x * f.x * (3.0 - 2.0 * f.x), f.y * f.y * (3.0 - 2.0 * f.y), f.z * f.z * (3.0 - 2.0 * f.z));
    const int64_t ix = static_cast<int64_t>(fx), iy = static_cast<int64_t>(fy), iz = static_cast<int64_t>(fz);
    double turns[8], weights[8];
    for (int corner = 0; corner < 8; ++corner) {
        const int cx = corner & 1, cy = (corner >> 1) & 1, cz = (corner >> 2) & 1;
        weights[corner] = (cx ? blend.x : 1.0 - blend.x) * (cy ? blend.y : 1.0 - blend.y) * (cz ? blend.z : 1.0 - blend.z);
        turns[corner] = dot(f - Vec3d(cx, cy, cz) - latticeJitter(ix + cx, iy + cy, iz + cz, seed), wave);
    }
    double value = 0.0, tilt = 0.0;
    for (int k = 0; k < 8; ++k) {
        const double half = std::floor(2.0 * turns[k] + 0.5), a = 2.0 * kPi * (turns[k] - 0.5 * half), q = a * a;
        const double weight = weights[k] * (1.0 - 2.0 * (half - 2.0 * std::floor(0.5 * half))); // (each half turn changes the sign)
        value += weight * (1.0 + q * (-1.0 / 2.0 + q * (1.0 / 24.0 + q * (-1.0 / 720.0 + q * (1.0 / 40320.0 - q / 3628800.0)))));
        tilt -= weight * a * (1.0 + q * (-1.0 / 6.0 + q * (1.0 / 120.0 + q * (-1.0 / 5040.0 + q / 362880.0))));
    }
    GullySample out;
    out.value = value;
    out.change = wave * (2.0 * kPi * tilt);
    return out;
}

} // namespace

TerrainParams makeEarthlikeParams(double radiusM, uint32_t seed) {
    TerrainParams p;
    p.seed = seed;
    p.radiusM = radiusM;
    p.terrainKind = EPlanetTerrainKind::Earthlike;
    // Continents and macro mountain belts scale with the planet; meso-ridges and hills stay
    // at dramatic planetary geological scales so valleys are regularly framed by sharp
    // rocky peaks and cliff escarpments rather than endless flat plains.
    p.continentWavelengthM = radiusM * 1.18;
    p.mountainMaskWavelengthM = radiusM * 0.28 < 145000.0 ? radiusM * 0.28 : 145000.0;
    p.roughnessWavelengthM = radiusM * 0.11 < 64000.0 ? radiusM * 0.11 : 64000.0;
    p.mountainWavelengthM = radiusM * 0.095 < 18500.0 ? radiusM * 0.095 : 18500.0;
    // Keep open valley floors rolling gently (2..8 deg) while rough uplands and foothills swell strongly.
    p.hillWavelengthM = 3800.0;
    p.hillAmplitudeMinM = 40.0;
    p.hillAmplitudeMaxM = 310.0;
    p.moundWavelengthM = 520.0;
    p.moundAmplitudeM = 22.0;
    p.detailWavelengthM = 38.0;
    p.detailAmplitudeM = 2.0;
    p.gullyWavelengthM = 3200.0;
    p.gullyDepth = 0.095;
    // Mountains and ocean depths in proportion on small planets: a 4 km peak on a 50 km world
    // would be a spike.
    const double shrink = clampd(radiusM / 380000.0, 0.28, 1.0);
    const double mesoShrink = clampd(radiusM / 260000.0, 0.42, 1.0);
    p.mountainAmplitudeM = 4600.0 * shrink;
    p.oceanScaleM *= shrink;
    // Closer meso-scale jagged ridges framing rolling valleys (Nyx I alpine silhouette).
    p.mesoRidgeWavelengthM = radiusM * 0.11 < 6400.0 ? radiusM * 0.11 : 6400.0;
    p.mesoRidgeAmplitudeM = 1480.0 * mesoShrink;
    p.escarpmentStrength = 0.0;
    p.escarpmentStepM = 135.0;
    p.coastalCliffStrength = 0.85;
    return p;
}

TerrainModel::TerrainModel(const TerrainParams& inParams, SurveyBatches survey) : Params(inParams) {
    const double maxLand = Params.landScaleM * kContinentClamp * std::sqrt(kContinentClamp) + 24.0;
    const double small = Params.hillAmplitudeMaxM + Params.moundAmplitudeM + Params.detailAmplitudeM + Params.microAmplitudeM;
    // Gully ribs stand above the mountains' broad shape by up to their summed amplitudes.
    double ribs = 0.0;
    double rib = Params.gullyDepth * Params.mountainAmplitudeM * (1.0 - kGullyMean);
    for (int i = 0; i < Params.gullyOctaves; ++i) {
        ribs += rib;
        rib *= Params.gullyGain;
    }
    const double terracePad = (Params.mesaStrength > 0.0 ? Params.mesaStepM * 0.65 : 0.0) +
                              (Params.escarpmentStrength > 0.0 ? Params.escarpmentStepM * 0.65 : 0.0);
    const double extraPos = Params.mesoRidgeAmplitudeM * 1.45 + 1040.0 + Params.coastalCliffStrength * 185.0 + terracePad +
                            Params.duneAmplitudeM * 1.6 + Params.fractureAmplitudeM * 1.6 + Params.calderaDepthM * 0.9 +
                            Params.spireAmplitudeM * 1.6 +
                            (Params.terrainKind == EPlanetTerrainKind::Ocean ? 3200.0 : 0.0);
    const double extraNeg = Params.canyonDepthM * 1.5 + Params.calderaDepthM * 1.5 + Params.fractureAmplitudeM * 1.5 +
                            Params.rilleDepthM * 1.6 + 880.0 + terracePad +
                            (Params.craterDensity > 0.0 ? 3600.0 : 0.0);
    MaxHeightM = maxLand + Params.mountainAmplitudeM * 1.25 + ribs + small + extraPos + Params.baseLiftM +
                 (Params.craterDensity > 0.0 ? 1050.0 : 0.0);
    MinHeightM = -Params.oceanScaleM * kContinentClamp - small - extraNeg + (Params.baseLiftM < 0.0 ? Params.baseLiftM : 0.0);

    // Conservative height-bound padding when a real-Lidar stamp bank is attached (kept active even
    // if toggled at runtime via r.SpaceGame.LidarStamps so quadtree culling bounds stay safe).
    if (Params.stampBank && Params.stampBank->isLoaded()) {
        const double maxGain = Params.stampParams.strength * 1.50 *
            (Params.stampParams.dramaticGain > Params.stampParams.calmGain
                 ? Params.stampParams.dramaticGain
                 : Params.stampParams.calmGain);
        if (Params.stampBank->maxPositiveDeltaM() > 0.0) {
            MaxHeightM += Params.stampBank->maxPositiveDeltaM() * maxGain;
        }
        if (Params.stampBank->maxNegativeDeltaM() < 0.0) {
            MinHeightM += Params.stampBank->maxNegativeDeltaM() * maxGain;
        }
    }

    drawCharts(survey);
    if (!Params.rivers || (Params.riversOnlyWhereBuilt && Built)) {
        return;
    }
    // The drainage is worked out on the land's broad shape: everything finer than a couple of
    // cells is left out, exactly as a distant chunk would leave it out.
    HydrologyParams hydro;
    hydro.radiusM = Params.radiusM;
    hydro.seed = Params.seed;
    if (Params.regionalRelief && hasActiveStamps() && Params.terrainKind == EPlanetTerrainKind::Earthlike) {
        hydro.meanders = true;
        if (isArdenSurvey(Params)) {
            hydro.surveyedCatchment = kArdenValley;
            hydro.preserveM = kCatchmentRadiusM;
            hydro.blendM = kCatchmentBlendM;
        }
    }
    const double faceEdgeM = Params.radiusM * (kPi / 2.0);
    const double wanted = faceEdgeM / Params.riverCellM;
    hydro.cellsPerFace = static_cast<int>(clampd(std::round(wanted), 24.0, 512.0));

    Hydrology grid;
    grid.configure(hydro);
    const int count = grid.cellCount();
    const double broadM = grid.cellSizeM() * 2.5;
    std::vector<float> heights(static_cast<size_t>(count));
    std::vector<float> rain(static_cast<size_t>(count));
    constexpr int batchSize = 256;
    const int batches = (count + batchSize - 1) / batchSize;
    const auto sampleRegion = [&](int batch) {
        const int first = batch * batchSize;
        const int last = first + batchSize < count ? first + batchSize : count;
        for (int cell = first; cell < last; ++cell) {
            const Vec3d dir = grid.cellCenter(cell);
            const double height = landAt(dir, broadM).heightM;
            heights[static_cast<size_t>(cell)] = static_cast<float>(height);
            rain[static_cast<size_t>(cell)] = static_cast<float>(0.25 + 0.75 * climateAt(dir, height).moisture);
        }
    };
    if (survey) {
        survey(batches, sampleRegion);
    } else {
        for (int i = 0; i < batches; ++i) { sampleRegion(i); }
    }
    grid.build(heights, rain);
    Water = std::move(grid);
}

TerrainParams makeMoonParams(double radiusM, uint32_t seed) {
    TerrainParams p = makeEarthlikeParams(radiusM, seed);
    const double shrink = clampd(radiusM / 220000.0, 0.4, 1.0);
    p.terrainKind = EPlanetTerrainKind::Moon;
    p.living = false;
    p.rivers = false;
    // All land: broad smooth maria basins contrasting with terraced highland massifs & crater chains.
    p.seaBias = 3.0;
    p.landScaleM = 430.0;
    p.mountainAmplitudeM *= 0.46;
    p.gullyDepth = 0.0; // nothing has ever run down these slopes
    p.hillAmplitudeMinM = 16.0;
    p.hillAmplitudeMaxM = 165.0;
    p.moundAmplitudeM = 10.0;
    p.detailAmplitudeM = 1.25;
    p.mesoRidgeWavelengthM = radiusM * 0.072 < 6400.0 ? radiusM * 0.072 : 6400.0;
    p.mesoRidgeAmplitudeM = 720.0 * shrink;
    p.escarpmentStrength = 0.38;
    p.escarpmentStepM = 82.0;
    p.coastalCliffStrength = 0.0;
    // Sinuous collapsed lava-tube rilles carving across lunar plains & maria.
    p.rilleDepthM = 165.0 * shrink;
    p.rilleWavelengthM = radiusM * 0.042 < 6800.0 ? radiusM * 0.042 : 6800.0;
    p.craterDensity = 0.56;
    p.craterLargestM = radiusM * 0.11 < 20000.0 ? radiusM * 0.11 : 20000.0;
    p.craterSizes = 6;
    // (The deepest pile of craters within craters is about this far down.)
    p.baseLiftM = 3700.0;
    p.equatorTempC = 20.0;
    p.poleTempC = -160.0;
    return p;
}

TerrainParams makeCinderParams(double radiusM, uint32_t seed) {
    TerrainParams p = makeEarthlikeParams(radiusM, seed);
    const double shrink = clampd(radiusM / 300000.0, 0.4, 1.0);
    p.terrainKind = EPlanetTerrainKind::Volcanic;
    p.living = false;
    p.rivers = false;
    p.seaBias = 3.0;        // all land
    p.landScaleM = 720.0;
    p.gullyDepth = 0.0;
    // Dramatic jagged obsidian volcanic spines, stepped basalt plateaus, deep calderas & glowing rift canyons.
    p.mountainMaskWavelengthM = radiusM * 0.22 < 95000.0 ? radiusM * 0.22 : 95000.0;
    p.mountainWavelengthM = radiusM * 0.07 < 14000.0 ? radiusM * 0.07 : 14000.0;
    p.mountainAmplitudeM *= 1.28;
    p.hillAmplitudeMinM = 75.0;
    p.hillAmplitudeMaxM = 460.0;
    // Crisp local volcanic rock relief (broken basalt & cooled flows).
    p.moundWavelengthM = 460.0;
    p.moundAmplitudeM = 28.0;
    p.detailWavelengthM = 30.0;
    p.detailAmplitudeM = 2.6;
    p.microWavelengthM = 3.8;
    p.microAmplitudeM = 0.24;
    p.mesoRidgeWavelengthM = radiusM * 0.065 < 5200.0 ? radiusM * 0.065 : 5200.0;
    p.mesoRidgeAmplitudeM = 1520.0 * shrink;
    p.escarpmentStrength = 0.56;
    p.escarpmentStepM = 110.0;
    p.coastalCliffStrength = 0.0;
    // Stepped basalt lava plateaus, sunken flat-floored calderas, glowing rift canyons, obsidian spines & lava tubes.
    p.mesaStrength = 0.54;
    p.mesaStepM = 115.0;
    p.calderaDepthM = 470.0 * shrink;
    p.calderaWavelengthM = radiusM * 0.07 < 16500.0 ? radiusM * 0.07 : 16500.0;
    p.canyonDepthM = 330.0 * shrink;
    p.canyonWavelengthM = radiusM * 0.048 < 12000.0 ? radiusM * 0.048 : 12000.0;
    p.rilleDepthM = 110.0 * shrink;
    p.rilleWavelengthM = radiusM * 0.036 < 6800.0 ? radiusM * 0.036 : 6800.0;
    p.spireAmplitudeM = 320.0 * shrink;
    p.spireWavelengthM = radiusM * 0.014 < 2400.0 ? radiusM * 0.014 : 2400.0;
    p.craterDensity = 0.14;
    p.craterLargestM = radiusM * 0.03 < 7000.0 ? radiusM * 0.03 : 7000.0;
    p.craterSizes = 4;
    p.baseLiftM = 2100.0;
    p.equatorTempC = 420.0;
    p.poleTempC = 180.0;
    return p;
}

TerrainParams makeIceMoonParams(double radiusM, uint32_t seed) {
    TerrainParams p = makeEarthlikeParams(radiusM, seed);
    const double shrink = clampd(radiusM / 200000.0, 0.45, 1.0);
    p.terrainKind = EPlanetTerrainKind::IceMoon;
    p.living = false;
    p.rivers = false;
    p.seaBias = 3.0;
    p.landScaleM = 360.0;
    p.mountainAmplitudeM *= 0.66;
    p.gullyDepth = 0.0;
    p.hillAmplitudeMinM = 18.0;
    p.hillAmplitudeMaxM = 175.0;
    // Crisp icy micro-relief: sastrugi and shattered glacier blocks.
    p.moundWavelengthM = 400.0;
    p.moundAmplitudeM = 18.0;
    p.detailWavelengthM = 26.0;
    p.detailAmplitudeM = 2.2;
    p.microWavelengthM = 3.6;
    p.microAmplitudeM = 0.22;
    p.mesoRidgeWavelengthM = radiusM * 0.068 < 4600.0 ? radiusM * 0.068 : 4600.0;
    p.mesoRidgeAmplitudeM = 920.0 * shrink;
    p.escarpmentStrength = 0.48;
    p.escarpmentStepM = 75.0;
    p.coastalCliffStrength = 0.0;
    // Towering double-lipped tectonic ice fracture ridges, deep narrow crevasse canyons & sinuous ice rilles.
    p.fractureAmplitudeM = 410.0 * shrink;
    p.fractureWavelengthM = radiusM * 0.052 < 6800.0 ? radiusM * 0.052 : 6800.0;
    p.canyonDepthM = 390.0 * shrink;
    p.canyonWavelengthM = radiusM * 0.056 < 8600.0 ? radiusM * 0.056 : 8600.0;
    p.rilleDepthM = 135.0 * shrink;
    p.rilleWavelengthM = radiusM * 0.036 < 5400.0 ? radiusM * 0.036 : 5400.0;
    p.craterDensity = 0.30;
    p.craterLargestM = radiusM * 0.08 < 14000.0 ? radiusM * 0.08 : 14000.0;
    p.craterSizes = 5;
    p.baseLiftM = 3200.0;
    p.equatorTempC = -90.0;
    p.poleTempC = -210.0;
    return p;
}

TerrainParams makeDesertParams(double radiusM, uint32_t seed) {
    TerrainParams p = makeEarthlikeParams(radiusM, seed);
    const double shrink = clampd(radiusM / 360000.0, 0.4, 1.0);
    p.terrainKind = EPlanetTerrainKind::Desert;
    p.living = true;
    p.rivers = false;
    p.seaBias = 2.6; // dry desert basins, no ocean
    p.landScaleM = 470.0;
    p.mountainAmplitudeM *= 0.78;
    p.gullyDepth = 0.055;
    p.hillAmplitudeMinM = 24.0;
    p.hillAmplitudeMaxM = 240.0;
    p.moundWavelengthM = 500.0;
    p.moundAmplitudeM = 18.0;
    p.detailWavelengthM = 26.0;
    p.detailAmplitudeM = 1.9;
    p.microWavelengthM = 3.2;
    p.microAmplitudeM = 0.18;
    p.mesoRidgeWavelengthM = radiusM * 0.08 < 7400.0 ? radiusM * 0.08 : 7400.0;
    p.mesoRidgeAmplitudeM = 1120.0 * shrink;
    p.escarpmentStrength = 0.68;
    p.escarpmentStepM = 85.0;
    p.coastalCliffStrength = 0.0;
    // Sweeping wind-sculpted erg sand-dune seas (seif, barchan & star dunes with physically
    // realistic ~25..33 deg angle-of-repose slip faces), monumental flat-topped red-sandstone
    // mesas, and deep slot/box canyons outside the erg provinces.
    p.duneAmplitudeM = 48.0 * shrink;
    p.duneWavelengthM = 410.0;
    p.mesaStrength = 0.88;
    p.mesaStepM = 120.0;
    p.canyonDepthM = 380.0 * shrink;
    p.canyonWavelengthM = radiusM * 0.055 < 17500.0 ? radiusM * 0.055 : 17500.0;
    p.baseLiftM = 720.0;
    p.equatorTempC = 48.0;
    p.poleTempC = 14.0;
    p.lapseRateCPerKm = 6.0;
    p.moistureBias = -0.42;
    return p;
}

TerrainParams makeAlpineParams(double radiusM, uint32_t seed) {
    TerrainParams p = makeEarthlikeParams(radiusM, seed);
    const double shrink = clampd(radiusM / 280000.0, 0.45, 1.0);
    p.terrainKind = EPlanetTerrainKind::Alpine;
    p.living = true;
    p.rivers = true;
    p.seaBias = 0.04;
    p.landScaleM = 640.0;
    // Towering jagged snow-capped alpine massifs, razor ridges & deep U-shaped glacial fjords.
    p.mountainMaskWavelengthM = radiusM * 0.24 < 110000.0 ? radiusM * 0.24 : 110000.0;
    p.mountainWavelengthM = radiusM * 0.075 < 14500.0 ? radiusM * 0.075 : 14500.0;
    p.mountainAmplitudeM *= 1.52;
    p.gullyDepth = 0.105;
    p.hillAmplitudeMinM = 45.0;
    p.hillAmplitudeMaxM = 380.0;
    p.moundAmplitudeM = 26.0;
    p.detailAmplitudeM = 2.5;
    p.microAmplitudeM = 0.20;
    p.mesoRidgeWavelengthM = radiusM * 0.08 < 5600.0 ? radiusM * 0.08 : 5600.0;
    p.mesoRidgeAmplitudeM = 1950.0 * shrink;
    p.escarpmentStrength = 0.58;
    p.escarpmentStepM = 130.0;
    p.coastalCliffStrength = 1.0;
    p.canyonDepthM = 340.0 * shrink;
    p.canyonWavelengthM = radiusM * 0.055 < 14000.0 ? radiusM * 0.055 : 14000.0;
    p.equatorTempC = 6.5;
    p.poleTempC = -36.0;
    p.lapseRateCPerKm = 8.5;
    p.moistureBias = 0.14;
    return p;
}

TerrainParams makeOceanParams(double radiusM, uint32_t seed) {
    TerrainParams p = makeEarthlikeParams(radiusM, seed);
    const double shrink = clampd(radiusM / 340000.0, 0.4, 1.0);
    p.terrainKind = EPlanetTerrainKind::Ocean;
    p.living = true;
    p.rivers = false;
    // Deep global ocean punctuated by broad shallow turquoise lagoons, curving white sand spits,
    // larger buildable tropical islands with lush rolling hills, and gentle volcanic island arcs.
    p.continentWavelengthM = radiusM * 0.50;
    p.seaBias = -0.66;
    p.landScaleM = 580.0;
    p.oceanScaleM *= 1.25;
    p.mountainMaskWavelengthM = radiusM * 0.25;
    p.mountainWavelengthM = radiusM * 0.065 < 13500.0 ? radiusM * 0.065 : 13500.0;
    p.mountainAmplitudeM *= 0.55;
    p.gullyDepth = 0.075;
    p.hillAmplitudeMinM = 22.0;
    p.hillAmplitudeMaxM = 210.0;
    p.mesoRidgeWavelengthM = radiusM * 0.06 < 4600.0 ? radiusM * 0.06 : 4600.0;
    p.mesoRidgeAmplitudeM = 680.0 * shrink;
    p.escarpmentStrength = 0.16;
    p.escarpmentStepM = 95.0;
    p.coastalCliffStrength = 0.20;
    p.calderaDepthM = 280.0 * shrink;
    p.calderaWavelengthM = radiusM * 0.035 < 8500.0 ? radiusM * 0.035 : 8500.0;
    p.equatorTempC = 32.0;
    p.poleTempC = 6.0;
    p.lapseRateCPerKm = 6.2;
    p.moistureBias = 0.25;
    return p;
}

TerrainParams makeToxicParams(double radiusM, uint32_t seed) {
    TerrainParams p = makeEarthlikeParams(radiusM, seed);
    const double shrink = clampd(radiusM / 280000.0, 0.4, 1.0);
    p.terrainKind = EPlanetTerrainKind::Toxic;
    p.living = true;
    p.rivers = false;
    p.seaBias = 0.26;
    p.landScaleM = 360.0;
    p.oceanScaleM *= 0.35;
    p.mountainAmplitudeM *= 0.68;
    p.gullyDepth = 0.0;
    p.hillAmplitudeMinM = 28.0;
    p.hillAmplitudeMaxM = 210.0;
    p.moundWavelengthM = 440.0;
    p.moundAmplitudeM = 22.0;
    p.detailWavelengthM = 28.0;
    p.detailAmplitudeM = 2.4;
    p.microWavelengthM = 4.0;
    p.microAmplitudeM = 0.22;
    p.mesoRidgeWavelengthM = radiusM * 0.07 < 5200.0 ? radiusM * 0.07 : 5200.0;
    p.mesoRidgeAmplitudeM = 840.0 * shrink;
    p.escarpmentStrength = 0.56;
    p.escarpmentStepM = 62.0;
    p.coastalCliffStrength = 0.45;
    // Terraced caustic flats, sunken acid basins, eroded canyons & stark jagged monolith spire ranges.
    p.mesaStrength = 0.78;
    p.mesaStepM = 58.0;
    p.canyonDepthM = 260.0 * shrink;
    p.canyonWavelengthM = radiusM * 0.055 < 13000.0 ? radiusM * 0.055 : 13000.0;
    p.calderaDepthM = 220.0 * shrink;
    p.calderaWavelengthM = radiusM * 0.05 < 11000.0 ? radiusM * 0.05 : 11000.0;
    p.spireAmplitudeM = 540.0 * shrink;
    p.spireWavelengthM = radiusM * 0.015 < 2200.0 ? radiusM * 0.015 : 2200.0;
    p.craterDensity = 0.26;
    p.craterLargestM = radiusM * 0.055 < 12000.0 ? radiusM * 0.055 : 12000.0;
    p.craterSizes = 4;
    p.baseLiftM = 180.0;
    p.equatorTempC = 62.0;
    p.poleTempC = 22.0;
    p.moistureBias = -0.22;
    return p;
}

namespace {

// Craters: the change in height at a point from every crater near it. Each size of crater has
// a lattice of cells a little bigger than itself, with at most one crater to a cell: a bowl
// with a raised rim, and a peak in the middle of the big ones. Sizes too small to show at the
// asked-for detail fade out, as the rest of the terrain's detail does.
double craterField(const TerrainParams& p, const Vec3d& dir, double minWavelengthM) {
    double sum = 0.0;
    double biggest = p.craterLargestM;
    for (int size = 0; size < p.craterSizes; ++size, biggest /= 3.0) {
        // (A rim is a fifth of its crater across: that is the size that must be showable.)
        const double weight = terrainOctaveWeight(biggest * 0.45, minWavelengthM);
        if (weight <= 0.0) {
            continue;
        }
        const double cell = biggest * 2.7;
        const Vec3d at = dir * (p.radiusM / cell);
        const double fx = std::floor(at.x);
        const double fy = std::floor(at.y);
        const double fz = std::floor(at.z);
        // Where craters of one size overlap, the deepest bowl has the ground and the highest rim stands on it:
        // both change smoothly from one crater to the next, so there is no step where they meet.
        double deepest = 0.0;
        double highest = 0.0;
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const double cx = fx + dx;
                    const double cy = fy + dy;
                    const double cz = fz + dz;
                    uint64_t h = mix64(static_cast<uint64_t>(static_cast<int64_t>(cx)) * 0x9E3779B97F4A7C15ull +
                                       mix64(static_cast<uint64_t>(static_cast<int64_t>(cy)) * 0xC2B2AE3D27D4EB4Full +
                                             mix64(static_cast<uint64_t>(static_cast<int64_t>(cz)) + (static_cast<uint64_t>(p.seed) << 20) +
                                                   static_cast<uint64_t>(size) * 7919ull)));
                    if (hashToUnit(h) > p.craterDensity) {
                        continue;
                    }
                    h = mix64(h);
                    const double ox = hashToUnit(h);
                    h = mix64(h);
                    const double oy = hashToUnit(h);
                    h = mix64(h);
                    const double oz = hashToUnit(h);
                    h = mix64(h);
                    const double radius = biggest * (0.4 + 0.6 * hashToUnit(h));
                    // Its middle, brought on to the surface of the ball.
                    const Vec3d raw{cx + ox, cy + oy, cz + oz};
                    const double rawLength = length(raw);
                    if (rawLength < 1.0e-9) {
                        continue;
                    }
                    const Vec3d centre = raw * (1.0 / rawLength);
                    const Vec3d proj = centre * (p.radiusM / cell);
                    if (std::floor(proj.x) != cx || std::floor(proj.y) != cy || std::floor(proj.z) != cz) {
                        continue;
                    }
                    const double dRaw = length(dir - centre) * p.radiusM;
                    if (dRaw > radius * 2.2) {
                        continue;
                    }
                    // No crater is a perfect ring: its edge wanders in and out by a tenth or so, in a few broad lobes
                    // and many small ones.
                    const Vec3d around = (dir - centre) * (p.radiusM / radius);
                    double d = dRaw * (1.0 + 0.11 * gradientNoise3(around * 1.3 + Vec3d{cx, cy, cz}, p.seed + 6100u) +
                                       0.05 * gradientNoise3(around * 4.7 + Vec3d{cy, cz, cx}, p.seed + 6200u));
                    const double x = d / radius;
                    // Small craters are deep bowls; big ones are shallow for their width.
                    const double deep = radius * 0.2 < 260.0 + radius * 0.07 ? radius * 0.2 : 260.0 + radius * 0.07;
                    // A rim that is sharp on the inside and falls away gently outside (the thrown-out ground).
                    const double lip = x < 1.0 ? (x - 1.0) / 0.14 : (x - 1.0) / 0.40;
                    const double rimCutoff = 1.0 - smoothstep(1.75, 2.18, dRaw / radius);
                    double rim = deep * 0.27 * std::exp(-lip * lip) * rimCutoff;
                    // Subtle radial ejecta hummocks on outer crater rims (1.0 .. 1.85 R).
                    if (x > 0.92 && x < 1.85 && radius > 1200.0) {
                        const double ejectaBand = smoothstep(0.92, 1.08, x) * (1.0 - smoothstep(1.35, 1.85, x));
                        const double ejectaHummock =
                            gradientNoise3(around * 3.8 + Vec3d{cz, cx, cy}, p.seed + 6240u);
                        rim += deep * 0.048 * ejectaBand * ejectaHummock * rimCutoff;
                    }
                    double bowl = 0.0;
                    if (x < 1.0) {
                        // (Old craters are worn shallow: each is somewhere between fresh and half filled.)
                        const double freshness = 0.55 + 0.45 * hashToUnit(mix64(h));
                        const double bowlShape = 1.0 - x * x;
                        bowl = -deep * freshness * bowlShape;
                        // Complex impact craters (radius > 2.2 km) develop crisp concentric stepped slump
                        // terraces along the inner crater wall.
                        if (radius > 2200.0) {
                            const double wallBand = smoothstep(0.46, 0.64, x) * (1.0 - smoothstep(0.93, 0.995, x));
                            const double steps = radius > 7500.0 ? 4.0 : 3.0;
                            const double tPhase = (x - 0.46) / 0.52 * steps;
                            const double tBand = std::floor(tPhase);
                            const double tFrac = tPhase - tBand;
                            const double terracedX = 0.46 + ((tBand + smoothstep(0.18, 0.56, tFrac)) / steps) * 0.52;
                            const double terracedBowl = -deep * freshness * (1.0 - terracedX * terracedX);
                            bowl = lerpd(bowl, terracedBowl, 0.58 * wallBand);
                        }
                        // Large impact basins develop a flatter impact-melt floor and a sharp craggy central peak.
                        if (radius > 3200.0) {
                            const double floorFlat = radius > 9500.0 ? (1.0 - smoothstep(0.0, 0.44, x)) * 0.16 : 0.0;
                            bowl *= (1.0 - floorFlat);
                            const double peakWidth = radius > 9000.0 ? 0.115 : 0.13;
                            const double peakCrag =
                                0.85 + 0.30 * (1.0 - std::fabs(gradientNoise3(around * 6.5 + Vec3d{cx, cz, cy}, p.seed + 6280u)));
                            const double peakScale = radius > 9000.0 ? 0.42 : 0.35;
                            rim += deep * peakScale * peakCrag * std::exp(-(x / peakWidth) * (x / peakWidth));
                        }
                    }
                    deepest = bowl < deepest ? bowl : deepest;
                    highest = rim > highest ? rim : highest;
                }
            }
        }
        sum += weight * (deepest + highest);
    }

    // Fine secondary lunar micro-craters (45..140 m cell wavelengths, strictly LOD-gated) so
    // close-up lunar ground is richly pockmarked with crisp 12..80 m impact bowls & rims.
    if (p.terrainKind == EPlanetTerrainKind::Moon && p.craterDensity > 0.0) {
        const double microCells[2] = {135.0, 48.0};
        const double microDens[2] = {0.42, 0.38};
        for (int mi = 0; mi < 2; ++mi) {
            const double mCell = microCells[mi];
            const double mWeight = terrainOctaveWeight(mCell * 0.45, minWavelengthM);
            if (mWeight <= 0.0) {
                continue;
            }
            const double effDensity = saturate(p.craterDensity * microDens[mi] * 1.45);
            const Vec3d mAt = dir * (p.radiusM / mCell);
            const double mFx = std::floor(mAt.x);
            const double mFy = std::floor(mAt.y);
            const double mFz = std::floor(mAt.z);
            double mDeepest = 0.0;
            double mHighest = 0.0;
            for (int mdz = -1; mdz <= 1; ++mdz) {
                for (int mdy = -1; mdy <= 1; ++mdy) {
                    for (int mdx = -1; mdx <= 1; ++mdx) {
                        const double mCx = mFx + mdx;
                        const double mCy = mFy + mdy;
                        const double mCz = mFz + mdz;
                        uint64_t mh = mix64(static_cast<uint64_t>(static_cast<int64_t>(mCx)) * 0x9E3779B97F4A7C15ull +
                                            mix64(static_cast<uint64_t>(static_cast<int64_t>(mCy)) * 0xC2B2AE3D27D4EB4Full +
                                                  mix64(static_cast<uint64_t>(static_cast<int64_t>(mCz)) +
                                                        (static_cast<uint64_t>(p.seed) << 22) +
                                                        static_cast<uint64_t>(mi) * 104729ull + 9973ull)));
                        if (hashToUnit(mh) > effDensity) {
                            continue;
                        }
                        mh = mix64(mh);
                        const double mOx = hashToUnit(mh);
                        mh = mix64(mh);
                        const double mOy = hashToUnit(mh);
                        mh = mix64(mh);
                        const double mOz = hashToUnit(mh);
                        mh = mix64(mh);
                        const double mRad = mCell * (0.13 + 0.19 * hashToUnit(mh));
                        const Vec3d mRaw{mCx + mOx, mCy + mOy, mCz + mOz};
                        const double mRawLen = length(mRaw);
                        if (mRawLen < 1.0e-9) {
                            continue;
                        }
                        const Vec3d mCentre = mRaw * (1.0 / mRawLen);
                        const Vec3d mProj = mCentre * (p.radiusM / mCell);
                        if (std::floor(mProj.x) != mCx || std::floor(mProj.y) != mCy || std::floor(mProj.z) != mCz) {
                            continue;
                        }
                        const double mDist = length(dir - mCentre) * p.radiusM;
                        if (mDist > mRad * 1.75) {
                            continue;
                        }
                        const double mx = mDist / mRad;
                        const double mDeep = mRad * 0.21;
                        const double mLip = mx < 1.0 ? (mx - 1.0) / 0.16 : (mx - 1.0) / 0.38;
                        const double mRim = mDeep * 0.28 * std::exp(-mLip * mLip) * (1.0 - smoothstep(1.45, 1.74, mx));
                        double mBowl = 0.0;
                        if (mx < 1.0) {
                            const double mFresh = 0.60 + 0.40 * hashToUnit(mix64(mh));
                            mBowl = -mDeep * mFresh * (1.0 - mx * mx);
                        }
                        mDeepest = mBowl < mDeepest ? mBowl : mDeepest;
                        mHighest = mRim > mHighest ? mRim : mHighest;
                    }
                }
            }
            sum += mWeight * (mDeepest + mHighest);
        }
    }
    return sum;
}

// Volcanic calderas: wide flat-floored sunken magma basins surrounded by steep raised rims.
double calderaField(const TerrainParams& p, const Vec3d& dir, double minWavelengthM) {
    if (p.calderaDepthM <= 0.0 || p.calderaWavelengthM <= 0.0) {
        return 0.0;
    }
    const double weight = terrainOctaveWeight(p.calderaWavelengthM * 0.2, minWavelengthM);
    if (weight <= 0.0) {
        return 0.0;
    }
    const double cell = p.calderaWavelengthM * 2.3;
    const Vec3d at = dir * (p.radiusM / cell);
    const double fx = std::floor(at.x);
    const double fy = std::floor(at.y);
    const double fz = std::floor(at.z);
    double deepest = 0.0;
    double highest = 0.0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const double cx = fx + dx;
                const double cy = fy + dy;
                const double cz = fz + dz;
                uint64_t h = mix64(static_cast<uint64_t>(static_cast<int64_t>(cx)) * 0x9E3779B97F4A7C15ull +
                                   mix64(static_cast<uint64_t>(static_cast<int64_t>(cy)) * 0xC2B2AE3D27D4EB4Full +
                                         mix64(static_cast<uint64_t>(static_cast<int64_t>(cz)) + (static_cast<uint64_t>(p.seed) << 21) + 4129ull)));
                if (hashToUnit(h) > 0.34) {
                    continue;
                }
                h = mix64(h);
                const double ox = hashToUnit(h);
                h = mix64(h);
                const double oy = hashToUnit(h);
                h = mix64(h);
                const double oz = hashToUnit(h);
                h = mix64(h);
                const double rad = p.calderaWavelengthM * (0.35 + 0.45 * hashToUnit(h));
                const Vec3d raw{cx + ox, cy + oy, cz + oz};
                const double rawLen = length(raw);
                if (rawLen < 1.0e-9) {
                    continue;
                }
                const Vec3d centre = raw * (1.0 / rawLen);
                const Vec3d proj = centre * (p.radiusM / cell);
                if (std::floor(proj.x) != cx || std::floor(proj.y) != cy || std::floor(proj.z) != cz) {
                    continue;
                }
                const double dRaw = length(dir - centre) * p.radiusM;
                if (dRaw > rad * 2.1) {
                    continue;
                }
                const Vec3d around = (dir - centre) * (p.radiusM / rad);
                const double d = dRaw * (1.0 + 0.14 * gradientNoise3(around * 1.4 + Vec3d{cx, cy, cz}, p.seed + 6400u) +
                                         0.06 * gradientNoise3(around * 4.2 + Vec3d{cz, cx, cy}, p.seed + 6410u));
                const double x = d / rad;
                // Flat sunken magma floor inside x < 0.72, steep inner caldera wall, broad outer cone.
                const double floorDrop = -p.calderaDepthM * (1.0 - smoothstep(0.55, 0.88, x));
                const double rimDist = x < 1.0 ? (x - 1.0) / 0.16 : (x - 1.0) / 0.55;
                const double rimCutoff = 1.0 - smoothstep(1.62, 2.08, dRaw / rad);
                const double rimLift = p.calderaDepthM * 0.52 * std::exp(-rimDist * rimDist) * rimCutoff;
                deepest = floorDrop < deepest ? floorDrop : deepest;
                highest = rimLift > highest ? rimLift : highest;
            }
        }
    }
    return weight * (deepest + highest);
}

// Regional erg sand-sea province mask on Desert worlds: organizes Kharis into sweeping golden
// sand-sea basins alternating cleanly with layered red-rock mesas, escarpments & slot canyons.
double desertDuneProvinceAt(const TerrainParams& p, const Vec3d& unitDir, double minWavelengthM) {
    if (p.duneAmplitudeM <= 0.0 || p.duneWavelengthM <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    const double provWl = clampd(r * 0.052, 12000.0, 22000.0);
    const Vec3d provDir = bentDirection(unitDir, r, provWl * 1.25, provWl * 0.26, p.seed + 7112u);
    const double broad = fbmOnSphere(provDir, r, provWl, 3, p.seed + 7120u, minWavelengthM);
    return smoothstep(-0.27, 0.09, broad);
}

// Asymmetric wind-sculpted dune waveform from a gullyNoise sample: produces a silky wind-packed
// convex windward slope (~8..15 deg), a crisp curving sand crest with clean shadow terminator,
// and a physically realistic planar angle-of-repose leeward slip-face (~25..33 deg, max normalized
// slope ~1.11 so dunes never trigger sheer rock-cliff slopes) easing smoothly into the trough.
// Tapers smoothly to a natural saddle at phase dislocations where neighbouring wave trains fork.
double asymmetricDuneProfile(const GullySample& sample, const Vec3d& waveDir, double waveLen, double leeShare) {
    const double c = sample.value;
    const double s = -dot(sample.change, waveDir) / (2.0 * kPi * waveLen);
    const double amp = std::sqrt(c * c + s * s);
    // Keep env/amp bounded near phase dislocations where neighboring wave trains fork so
    // d(phi)/dx ~ 1/amp never pinches a dislocation saddle above sand's angle of repose.
    const double env = smoothstep(0.12, 0.56, amp);
    if (env <= 0.0) {
        return 0.0;
    }
    const double phi = std::atan2(s, c); // 0 = crisp crest, >0 = leeward slip-face, <0 = windward slope
    const double leeSpan = 2.0 * kPi * leeShare;
    const double windSpan = 2.0 * kPi * (1.0 - leeShare);
    double u = 0.0;
    bool onWindward = false;
    if (phi >= 0.0 && phi <= leeSpan) {
        u = phi / leeSpan;
    } else {
        onWindward = true;
        const double windDist = phi < 0.0 ? -phi : (2.0 * kPi - phi);
        u = windDist / windSpan;
    }
    double profile = 0.0;
    if (onWindward) {
        // Silky wind-packed convex belly rising smoothly from trough (u=1) up to the crest (u=0).
        constexpr double kWinCrestR = 0.055;
        constexpr double kWinTroughR = 0.24;
        const double cw0 = std::sqrt(u * u + kWinCrestR * kWinCrestR) - kWinCrestR;
        const double cw1 = std::sqrt((1.0 - u) * (1.0 - u) + kWinTroughR * kWinTroughR) - kWinTroughR;
        constexpr double kWinMax = 0.5 * (1.0 + 0.788394827); // at u=0: sqrt(1+0.24^2)-0.24
        constexpr double kWinMin = 0.5 * (1.0 - 0.946511357); // at u=1: sqrt(1+0.055^2)-0.055
        const double windBase = saturate((0.5 * (1.0 - cw0 + cw1) - kWinMin) / (kWinMax - kWinMin));
        profile = windBase + 0.14 * u * (1.0 - u);
    } else {
        // Crisp crest shoulder (r=0.042) transitioning into a clean planar angle-of-repose slip face
        // (max |dp/du| = 1.11) and graceful concave apron easing into the interdune trough (r=0.18).
        constexpr double kLeeCrestR = 0.042;
        constexpr double kLeeTroughR = 0.18;
        const double cl0 = std::sqrt(u * u + kLeeCrestR * kLeeCrestR) - kLeeCrestR;
        const double cl1 = std::sqrt((1.0 - u) * (1.0 - u) + kLeeTroughR * kLeeTroughR) - kLeeTroughR;
        constexpr double kLeeMax = 0.5 * (1.0 + 0.836070864); // at u=0: sqrt(1+0.18^2)-0.18
        constexpr double kLeeMin = 0.5 * (1.0 - 0.958881611); // at u=1: sqrt(1+0.042^2)-0.042
        profile = saturate((0.5 * (1.0 - cl0 + cl1) - kLeeMin) / (kLeeMax - kLeeMin));
    }
    return env * (profile - 0.34);
}

// World-class asymmetric wind-swept erg sand dunes on the sphere: broad sweeping longitudinal/seif
// S-curve chains cross-fading naturally into crescentic barchan seas and gentle oblique star-dune
// spurs (all calibrated so peak leeward slip faces stay at physically realistic 25..33 deg angle
// of repose), plus silky micro wind ripples, cleanly LOD-gated via terrainOctaveWeight.
double desertDunesAt(const TerrainParams& p, const Vec3d& unitDir, double duneProvince, double minWavelengthM) {
    if (p.duneAmplitudeM <= 0.0 || p.duneWavelengthM <= 0.0 || duneProvince <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    const double scaleRatio = p.duneWavelengthM / 410.0;
    const double seifWl = 410.0 * scaleRatio;
    const double barchanWl = 265.0 * scaleRatio;
    const double starWl = 195.0 * scaleRatio;

    const double seifWeight = terrainOctaveWeight(seifWl * 0.35, minWavelengthM);
    if (seifWeight <= 0.0) {
        return 0.0;
    }

    // Prevailing planetary trade winds gently swirled around erg basins along organic flowlines.
    const Vec3d windPole = normalized(Vec3d(0.18, -0.11, 0.977));
    Vec3d alongWind = cross(unitDir, windPole);
    const double windLen = length(alongWind);
    if (windLen < 1.0e-5) {
        return 0.0;
    }
    alongWind = alongWind * (1.0 / windLen);
    const Vec3d crossWind = cross(unitDir, alongWind);
    const double swirl = 0.62 * gradientNoise3(unitDir * (r / 18000.0), p.seed + 7100u) +
                         0.22 * gradientNoise3(unitDir * (r / 5200.0), p.seed + 7106u);
    const Vec3d windDir = normalized(alongWind * std::cos(swirl) + crossWind * std::sin(swirl));
    const Vec3d perpDir = cross(unitDir, windDir);
    const double polarFade = smoothstep(0.04, 0.30, windLen);

    // Sub-erg regime variation: cross-fade smoothly between sweeping longitudinal/seif waves and
    // curved barchan crescents so scales never double-stack into unrealistic >36 deg cliffs.
    const double regimeNoise = gradientNoise3(unitDir * (r / 4800.0), p.seed + 7126u);
    const double barchanMask = smoothstep(-0.26, 0.30, regimeNoise);
    const double starMask = smoothstep(0.04, 0.48, gradientNoise3(unitDir * (r / 3400.0), p.seed + 7148u));

    // 1) Primary longitudinal / seif sweeping S-curve dune chains with graceful sinuous crests.
    Vec3d seifWarp = bentDirection(unitDir, r, seifWl * 4.0, seifWl * 0.42, p.seed + 7130u);
    seifWarp = bentDirection(seifWarp, r, seifWl * 2.0, seifWl * 0.10, p.seed + 7134u);
    const Vec3d seifDir = normalized(windDir * 0.92 + perpDir * 0.39);
    const double seifWaveLen = 1.40;
    const GullySample seifSample = gullyNoise(seifWarp * (r / (seifWl * seifWaveLen)), seifDir * seifWaveLen, p.seed + 7140u);
    const double seifProf = asymmetricDuneProfile(seifSample, seifDir, seifWaveLen, 0.30);
    const double seifBlend = lerpd(1.0, 0.24, barchanMask);
    double h = seifWeight * p.duneAmplitudeM * 1.04 * seifBlend * seifProf;

    // 2) Secondary curved barchan crescents with crisp ~26..33 deg downwind slip-faces.
    const double barchanWeight = terrainOctaveWeight(barchanWl * 0.35, minWavelengthM);
    if (barchanWeight > 0.0) {
        Vec3d barchanWarp = bentDirection(unitDir, r, barchanWl * 3.8, barchanWl * 0.40, p.seed + 7150u);
        barchanWarp = bentDirection(barchanWarp, r, barchanWl * 1.9, barchanWl * 0.09, p.seed + 7153u);
        const double barchanWaveLen = 1.25;
        const GullySample barchanSample =
            gullyNoise(barchanWarp * (r / (barchanWl * barchanWaveLen)), windDir * barchanWaveLen, p.seed + 7156u);
        const double barchanProf = asymmetricDuneProfile(barchanSample, windDir, barchanWaveLen, 0.30);
        const double barchanBlend = lerpd(0.14, 0.88, barchanMask);
        h += barchanWeight * p.duneAmplitudeM * 0.72 * barchanBlend * barchanProf;
    }

    // 3) Tertiary star-dune secondary spurs radiating obliquely off primary dune spines.
    const double starWeight = terrainOctaveWeight(starWl * 0.35, minWavelengthM);
    if (starWeight > 0.0 && starMask > 0.0) {
        const Vec3d starWarp = bentDirection(unitDir, r, starWl * 3.8, starWl * 0.36, p.seed + 7170u);
        const Vec3d spurDir = normalized(windDir * 0.42 + perpDir * 0.907);
        const double starWaveLen = 1.15;
        const GullySample starSample =
            gullyNoise(starWarp * (r / (starWl * starWaveLen)), spurDir * starWaveLen, p.seed + 7176u);
        const double starProf = asymmetricDuneProfile(starSample, spurDir, starWaveLen, 0.32);
        h += starWeight * p.duneAmplitudeM * 0.16 * starMask * starProf;
    }

    // 4) Subtle silky wind-blown sand ripples across dune flanks at close range (< 2 deg tilt).
    const double rippleWl = 18.0 * scaleRatio;
    const double rippleWeight = terrainOctaveWeight(rippleWl * 0.45, minWavelengthM);
    if (rippleWeight > 0.0) {
        const GullySample rip = gullyNoise(unitDir * (r / (rippleWl * 1.4)), windDir * 1.4, p.seed + 7184u);
        h += rippleWeight * (p.duneAmplitudeM * 0.0055) * rip.value;
    }

    return h * duneProvince * polarFade;
}

// Tectonic double-lipped ice fracture ridges and crevasses (Europa / Enceladus style).
double iceFracturesAt(const TerrainParams& p, const Vec3d& unitDir, double minWavelengthM) {
    if (p.fractureAmplitudeM <= 0.0 || p.fractureWavelengthM <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    double sum = 0.0;
    const double bandMult[3] = {1.0, 0.52, 0.22};
    const double bandScale[3] = {1.0, 0.45, 0.22};
    for (int band = 0; band < 3; ++band) {
        const double wl = p.fractureWavelengthM * bandMult[band];
        const double weight = terrainOctaveWeight(wl * 0.14, minWavelengthM);
        if (weight <= 0.0) {
            continue;
        }
        const uint32_t s = p.seed + 7400u + static_cast<uint32_t>(band) * 67u;
        const Vec3d bent = bentDirection(unitDir, r, wl * 0.8, wl * 0.14, s);
        const double n = std::fabs(gradientNoise3(bent * (r / wl), s + 17u));
        // Double raised pressure lips at |n| ~ 0.055 flanking a narrow sharp crevasse at |n| = 0.
        const double lipDist = (n - 0.055) / 0.036;
        const double lips = std::exp(-lipDist * lipDist);
        const double crackDist = n / 0.020;
        const double crack = std::exp(-crackDist * crackDist);
        sum += weight * p.fractureAmplitudeM * bandScale[band] * (0.72 * lips - 0.85 * crack);
    }
    return sum;
}

// Eroded canyons, volcanic lava fissures, or glacial/ice crevasses carved as narrow sinuous troughs.
double canyonsAt(const TerrainParams& p, const Vec3d& unitDir, double minWavelengthM) {
    if (p.canyonDepthM <= 0.0 || p.canyonWavelengthM <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    const double weight = terrainOctaveWeight(p.canyonWavelengthM * 0.14, minWavelengthM);
    if (weight <= 0.0) {
        return 0.0;
    }
    const Vec3d bent = bentDirection(unitDir, r, p.canyonWavelengthM * 0.42, p.canyonWavelengthM * 0.18, p.seed + 7500u);
    const double n = std::fabs(gradientNoise3(bent * (r / p.canyonWavelengthM), p.seed + 7520u) +
                               0.18 * gradientNoise3(bent * (r / (p.canyonWavelengthM * 0.35)), p.seed + 7540u));
    const double width = p.terrainKind == EPlanetTerrainKind::Volcanic ? 0.072 : p.terrainKind == EPlanetTerrainKind::IceMoon ? 0.056 : 0.11;
    // Box/slot canyon wall profile: flat canyon floor inside 30% width, steep rocky walls up to rim.
    double profile = 0.0;
    if (p.terrainKind == EPlanetTerrainKind::Desert || p.terrainKind == EPlanetTerrainKind::Alpine) {
        profile = 1.0 - smoothstep(width * 0.28, width, n);
        profile = profile * (0.65 + 0.35 * profile);
    } else if (p.terrainKind == EPlanetTerrainKind::IceMoon) {
        const double trough = 1.0 - smoothstep(0.0, width, n);
        profile = trough * (0.45 + 0.55 * trough);
    } else {
        const double trough = 1.0 - smoothstep(0.0, width, n);
        profile = trough * trough;
    }
    const double mask = smoothstep(-0.15, 0.35, fbmOnSphere(unitDir, r, p.canyonWavelengthM * 2.4, 2, p.seed + 7560u, minWavelengthM));
    return weight * p.canyonDepthM * profile * mask;
}

// Sinuous lunar rilles, icy tectonic crevasse rilles, and volcanic lava channels: narrow meandering trenches.
double rillesAt(const TerrainParams& p, const Vec3d& unitDir, double minWavelengthM) {
    if (p.rilleDepthM <= 0.0 || p.rilleWavelengthM <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    const double weight = terrainOctaveWeight(p.rilleWavelengthM * 0.11, minWavelengthM);
    if (weight <= 0.0) {
        return 0.0;
    }
    const Vec3d bent = bentDirection(unitDir, r, p.rilleWavelengthM * 0.28, p.rilleWavelengthM * 0.16, p.seed + 7620u);
    const double n = std::fabs(gradientNoise3(bent * (r / p.rilleWavelengthM), p.seed + 7640u));
    const double trough = 1.0 - smoothstep(0.0, 0.044, n);
    const bool richRilles = p.terrainKind == EPlanetTerrainKind::Moon || p.terrainKind == EPlanetTerrainKind::IceMoon;
    const double mask = smoothstep(richRilles ? -0.04 : 0.05, richRilles ? 0.36 : 0.45,
                                   fbmOnSphere(unitDir, r, p.rilleWavelengthM * 3.0, 2, p.seed + 7660u, minWavelengthM));
    double cut = weight * p.rilleDepthM * trough * trough * mask;

    // Secondary finer sinuous branch rilles on lunar plains and frozen ice worlds.
    if (richRilles && mask > 0.0) {
        const double subWl = p.rilleWavelengthM * 0.48;
        const double subWeight = terrainOctaveWeight(subWl * 0.11, minWavelengthM);
        if (subWeight > 0.0) {
            const Vec3d subBent = bentDirection(unitDir, r, subWl * 0.30, subWl * 0.18, p.seed + 7675u);
            const double subN = std::fabs(gradientNoise3(subBent * (r / subWl), p.seed + 7685u));
            const double subTrough = 1.0 - smoothstep(0.0, 0.036, subN);
            cut += subWeight * (p.rilleDepthM * 0.45) * subTrough * subTrough * mask;
        }
    }
    return cut;
}

// Closer meso-scale jagged ridges and rocky valley walls (3.5..9 km), gated by a regional
// landform/province field so sweeping gentle valley floors sit right beside dramatic peaks.
struct MesoRidgeSample {
    double heightM = 0.0;
    double peak = 0.0;    // 0 on flat valley floor .. 1 on high jagged ridge crests
    double flank = 0.0;   // 0 on flat ground .. 1 on steep ridge flanks (drives escarpment strata)
};

MesoRidgeSample mesoRidgesAt(const TerrainParams& p, const Vec3d& unitDir, double landness, double minWavelengthM) {
    MesoRidgeSample out;
    if (p.mesoRidgeAmplitudeM <= 0.0 || p.mesoRidgeWavelengthM <= 0.0 || landness <= 0.0) {
        return out;
    }
    const double r = p.radiusM;
    const double wl = p.mesoRidgeWavelengthM;
    // Regional landform province mask (18..42 km): creates wide valley basins separated by dramatic
    // foothill & ridge provinces so you regularly stand in a gentle meadow facing towering peaks.
    const double provWl = r * 0.26 < 38000.0 ? r * 0.26 : 38000.0;
    const double provNoise = fbmOnSphere(unitDir, r, provWl, 2, p.seed + 7940u, minWavelengthM);
    const double provLow = p.terrainKind == EPlanetTerrainKind::Alpine ? -0.30 : -0.18;
    const double provHigh = p.terrainKind == EPlanetTerrainKind::Alpine ? 0.22 : 0.34;
    const double province = landness * smoothstep(provLow, provHigh, provNoise);
    if (province <= 0.0) {
        return out;
    }

    // Domain-warp the ridges so spines sweep in organic arcs rather than straight lines.
    const Vec3d bent = bentDirection(unitDir, r, wl * 1.9, wl * 0.36, p.seed + 7960u);
    double sum = 0.0;
    double total = 0.0;
    double amp = 1.0;
    double curWl = wl;
    double carry = 1.0;
    const bool sharpWorld = p.terrainKind == EPlanetTerrainKind::Earthlike ||
                            p.terrainKind == EPlanetTerrainKind::Alpine ||
                            p.terrainKind == EPlanetTerrainKind::Ocean ||
                            p.terrainKind == EPlanetTerrainKind::Volcanic ||
                            p.terrainKind == EPlanetTerrainKind::IceMoon ||
                            p.terrainKind == EPlanetTerrainKind::Moon;
    const double crestRound = sharpWorld ? 0.045 : 0.09;
    const int octaves = sharpWorld ? 6 : 4;
    for (int i = 0; i < octaves; ++i) {
        const double weight = terrainOctaveWeight(curWl, minWavelengthM);
        double shape = kRidgedMean;
        if (weight > 0.0) {
            const double n = gradientNoise3(bent * (r / curWl), octaveSeed(p.seed + 7980u, i));
            const double ridge = 1.0 + crestRound - std::sqrt(n * n + crestRound * crestRound);
            shape = lerpd(kRidgedMean, ridge * ridge, weight);
        }
        const double sig = shape * carry;
        sum += amp * sig;
        total += amp;
        carry = clampd(0.28 + sig * 1.42, 0.0, 1.0);
        amp *= sharpWorld ? 0.50 : 0.48;
        curWl *= 0.5;
    }
    double raw = sum / total;

    // Cross-ridge interference breaks long uniform walls into distinct jagged alpine peaks,
    // saddles, cols, and sharp protruding rocky buttresses along the skyline.
    if (sharpWorld) {
        const Vec3d crossBent = bentDirection(unitDir, r, wl * 1.15, wl * 0.24, p.seed + 8020u);
        double cSum = 0.0;
        double cTotal = 0.0;
        double cAmp = 1.0;
        double cWl = wl * 0.58;
        for (int i = 0; i < 4; ++i) {
            const double w = terrainOctaveWeight(cWl, minWavelengthM);
            double s = kRidgedMean;
            if (w > 0.0) {
                const double n = gradientNoise3(crossBent * (r / cWl), octaveSeed(p.seed + 8040u, i));
                const double rdg = 1.0 + 0.035 - std::sqrt(n * n + 0.035 * 0.035);
                s = lerpd(kRidgedMean, rdg * rdg, w);
            }
            cSum += cAmp * s;
            cTotal += cAmp;
            cAmp *= 0.54;
            cWl *= 0.5;
        }
        const double crossRaw = cSum / cTotal;
        raw = raw * (0.64 + 0.54 * crossRaw);
    }

    // Concave-up sharp alpine ramp: smooth transition off flat valley floors, sharpening all
    // the way to razor crests (never flattened into rounded potato domes by smoothstep).
    const double valleyStart = p.terrainKind == EPlanetTerrainKind::Alpine ? 0.24 : 0.34;
    const double baseBlend = smoothstep(valleyStart, valleyStart + 0.14, raw);
    const double excess = saturate((raw - valleyStart) / (1.0 - valleyStart));
    const double shaped = province * baseBlend * std::pow(excess, 1.28);
    out.peak = saturate(shaped * 1.25);
    out.flank = province * smoothstep(valleyStart - 0.04, valleyStart + 0.18, raw);
    out.heightM = p.mesoRidgeAmplitudeM * shaped;
    return out;
}

// High-frequency faceted alpine rock crags, sharp arête spurs, and deeply incised erosion
// chutes (40 m .. 1,400 m) sculpted across BOTH macro mountain belts and meso-ridges so
// mountain flanks read as crisp, jagged, shadowed rocky cliffs rather than smooth mounds.
double alpineCragsAt(const TerrainParams& p, const Vec3d& unitDir, double mountain, double minWavelengthM) {
    if (mountain <= 0.03) {
        return 0.0;
    }
    const bool hasCrags = p.terrainKind == EPlanetTerrainKind::Earthlike ||
                          p.terrainKind == EPlanetTerrainKind::Alpine ||
                          p.terrainKind == EPlanetTerrainKind::Ocean ||
                          p.terrainKind == EPlanetTerrainKind::Volcanic ||
                          p.terrainKind == EPlanetTerrainKind::IceMoon ||
                          p.terrainKind == EPlanetTerrainKind::Moon;
    if (!hasCrags) {
        return 0.0;
    }
    const double r = p.radiusM;
    const double shrink = clampd(r / 320000.0, 0.42, 1.0);
    const double baseAmp = (p.terrainKind == EPlanetTerrainKind::Alpine ? 412.0 :
                            p.terrainKind == EPlanetTerrainKind::Volcanic ? 336.0 :
                            p.terrainKind == EPlanetTerrainKind::IceMoon ? 285.0 :
                            p.terrainKind == EPlanetTerrainKind::Ocean ? 175.0 :
                            p.terrainKind == EPlanetTerrainKind::Moon ? 195.0 : 296.0) * shrink;
    const double mask = smoothstep(0.11, 0.44, mountain);
    if (mask <= 0.0) {
        return 0.0;
    }

    const Vec3d warped = bentDirection(unitDir, r, 1800.0, 310.0, p.seed + 8110u);
    double cragSum = 0.0;
    double cragTotal = 0.0;
    double amp = 1.0;
    double wl = 1400.0;
    double carry = 1.0;
    for (int i = 0; i < 5; ++i) {
        const double w = terrainOctaveWeight(wl, minWavelengthM);
        double s = kRidgedMean;
        if (w > 0.0) {
            const double n = gradientNoise3(warped * (r / wl), octaveSeed(p.seed + 8130u, i));
            const double ridge = 1.0 + 0.032 - std::sqrt(n * n + 0.032 * 0.032);
            s = lerpd(kRidgedMean, ridge * ridge, w);
        }
        const double sig = s * carry;
        cragSum += amp * sig;
        cragTotal += amp;
        carry = clampd(0.30 + sig * 1.40, 0.0, 1.0);
        amp *= 0.50;
        wl *= 0.5;
    }
    const double crags = cragSum / cragTotal - kRidgedMean;

    // Deep V-shaped vertical erosion chutes / glacial cirque couloirs carving crisp shadowed
    // channels straight down steep mountain faces (880 m down to 40 m).
    const Vec3d chuteWarp = bentDirection(unitDir, r, 1250.0, 210.0, p.seed + 8165u);
    const double chuteWls[5] = {880.0, 410.0, 190.0, 88.0, 40.0};
    double chuteSum = 0.0;
    double chuteTotal = 0.0;
    double cAmp = 1.0;
    for (int i = 0; i < 5; ++i) {
        const double w = terrainOctaveWeight(chuteWls[i], minWavelengthM);
        double notch = 0.26;
        if (w > 0.0) {
            const double n = gradientNoise3(chuteWarp * (r / chuteWls[i]), octaveSeed(p.seed + 8180u, i));
            const double absN = std::sqrt(n * n + 0.0009);
            const double vCut = saturate(1.0 - absN / 0.40);
            const double vChannel = vCut * vCut * (2.0 - vCut);
            notch = lerpd(0.26, vChannel, w);
        }
        chuteSum += cAmp * notch;
        chuteTotal += cAmp;
        cAmp *= 0.50;
    }
    const double chutes = chuteSum / chuteTotal - 0.26;
    const double chuteWeight = p.terrainKind == EPlanetTerrainKind::Moon ? 0.25 : 0.88;

    return mask * baseAmp * (crags * 1.10 - chutes * chuteWeight);
}

// Multi-scale 3D angular granite buttresses, intersecting cleavage facets, and glacial cirque
// couloirs (1,080 m down to 18 m) sculpted directly into steep mountain faces and upper ridges.
// Strictly zero on gentle valley floors and lower foothills (mountain < 0.12) so macro mountain
// ranges taper organically down into wide rolling valleys without boxy bases.
double rockButtressesAt(const TerrainParams& p, const Vec3d& unitDir, double mountain, double mesoFlank,
                        double minWavelengthM) {
    if (mountain <= 0.12) {
        return 0.0;
    }
    const bool hasButtresses = p.terrainKind == EPlanetTerrainKind::Earthlike ||
                               p.terrainKind == EPlanetTerrainKind::Alpine ||
                               p.terrainKind == EPlanetTerrainKind::Ocean ||
                               p.terrainKind == EPlanetTerrainKind::Volcanic ||
                               p.terrainKind == EPlanetTerrainKind::IceMoon ||
                               p.terrainKind == EPlanetTerrainKind::Moon;
    if (!hasButtresses) {
        return 0.0;
    }
    const double mtnMask = smoothstep(0.14, 0.45, mountain);
    const double flankMask = smoothstep(0.14, 0.42, mountain) * smoothstep(0.34, 0.76, mesoFlank);
    const double mask = mtnMask > flankMask ? mtnMask : flankMask;
    if (mask <= 0.0) {
        return 0.0;
    }
    // Skip entirely when coarse LOD cannot resolve even the broadest macro buttress octave.
    if (terrainOctaveWeight(1080.0, minWavelengthM) <= 0.0) {
        return 0.0;
    }

    const double r = p.radiusM;
    const double shrink = clampd(r / 300000.0, 0.46, 1.0);
    const double kindScale = p.terrainKind == EPlanetTerrainKind::Alpine ? 1.18 :
                             p.terrainKind == EPlanetTerrainKind::Volcanic ? 1.08 :
                             p.terrainKind == EPlanetTerrainKind::IceMoon ? 0.96 :
                             p.terrainKind == EPlanetTerrainKind::Ocean ? 0.52 :
                             p.terrainKind == EPlanetTerrainKind::Moon ? 0.72 : 1.0;
    const Vec3d macroWarped = bentDirection(unitDir, r, 1250.0, 175.0, p.seed + 8230u);
    const Vec3d warped = bentDirection(unitDir, r, 520.0, 72.0, p.seed + 8240u);

    // 6 octaves of intersecting faceted cleavage planes + sharp protruding buttress ribs,
    // including a macro 1,080 m octave and bold 480 m octave that stay crisp from 5-10 km away.
    const double buttressWls[6] = {1080.0, 480.0, 210.0, 95.0, 42.0, 18.0};
    const double buttressAmps[6] = {84.0, 59.0, 24.0, 11.5, 5.0, 1.9};
    double ribSum = 0.0;
    double carry = 1.0;
    for (int idx = 0; idx < 6; ++idx) {
        const double w = terrainOctaveWeight(buttressWls[idx], minWavelengthM);
        if (w <= 0.0) {
            continue;
        }
        const Vec3d& bDir = idx == 0 ? macroWarped : warped;
        const uint32_t seedA = idx == 0 ? (p.seed + 8245u) : octaveSeed(p.seed + 8260u, idx - 1);
        const uint32_t seedB = idx == 0 ? (p.seed + 8295u) : octaveSeed(p.seed + 8310u, idx - 1);
        const Vec3d q = bDir * (r / buttressWls[idx]);
        const double na = gradientNoise3(q, seedA);
        const double nb = gradientNoise3(q * 1.13 + Vec3d(17.3, -9.1, 5.7), seedB);
        const double fa = 1.0 - std::sqrt(na * na + 0.0014);
        const double fb = 1.0 - std::sqrt(nb * nb + 0.0014);
        // Smooth-min creates angular pyramidal granite blocks with flat planar faces & crisp edges.
        const double diff = fa - fb;
        const double facet = 0.5 * (fa + fb - std::sqrt(diff * diff + 0.0064));
        const double spine = fa * fa;
        const double shape = 0.56 * facet + 0.44 * spine;
        ribSum += w * buttressAmps[idx] * carry * (shape - 0.50);
        carry = lerpd(carry, clampd(0.45 + 0.80 * facet, 0.30, 1.20), w);
    }

    // Macro glacial cirques down to fine V-shaped rock couloirs carving deep shadowed notches
    // between buttress spurs (620 m down to 20 m).
    const double couloirWls[5] = {620.0, 260.0, 110.0, 46.0, 20.0};
    const double couloirDepths[5] = {48.0, 31.0, 13.5, 6.0, 2.3};
    double couloirSum = 0.0;
    for (int idx = 0; idx < 5; ++idx) {
        const double w = terrainOctaveWeight(couloirWls[idx], minWavelengthM);
        if (w <= 0.0) {
            continue;
        }
        const Vec3d& cDir = idx == 0 ? macroWarped : warped;
        const uint32_t cSeed = idx == 0 ? (p.seed + 8345u) : octaveSeed(p.seed + 8360u, idx - 1);
        const double n = gradientNoise3(cDir * (r / couloirWls[idx]), cSeed);
        const double absN = std::sqrt(n * n + 0.0009);
        const double vCut = saturate(1.0 - absN / 0.36);
        const double vChannel = vCut * vCut * (2.0 - vCut);
        couloirSum += w * couloirDepths[idx] * (vChannel - 0.23);
    }

    return mask * shrink * kindScale * (ribSum - couloirSum);
}

// Jagged faceted rock ribs and vertical sea-cliff clefts sculpted into coastal headland faces.
double coastalCliffReliefAt(const TerrainParams& p, const Vec3d& unitDir, double minWavelengthM) {
    if (terrainOctaveWeight(210.0, minWavelengthM) <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    const Vec3d warped = bentDirection(unitDir, r, 340.0, 48.0, p.seed + 8420u);
    const double cliffWls[4] = {210.0, 92.0, 40.0, 18.0};
    const double cliffAmps[4] = {19.0, 9.5, 4.4, 1.7};
    double relief = 0.0;
    for (int idx = 0; idx < 4; ++idx) {
        const double w = terrainOctaveWeight(cliffWls[idx], minWavelengthM);
        if (w <= 0.0) {
            continue;
        }
        const Vec3d q = warped * (r / cliffWls[idx]);
        const double na = gradientNoise3(q, octaveSeed(p.seed + 8440u, idx));
        const double nb = gradientNoise3(q * 1.17 + Vec3d(-11.4, 8.2, -6.5), octaveSeed(p.seed + 8470u, idx));
        const double fa = 1.0 - std::sqrt(na * na + 0.0014);
        const double fb = 1.0 - std::sqrt(nb * nb + 0.0014);
        const double diff = fa - fb;
        const double facet = 0.5 * (fa + fb - std::sqrt(diff * diff + 0.0064));
        const double cleftAbs = std::sqrt(nb * nb + 0.0012);
        const double cleft = saturate(1.0 - cleftAbs / 0.34);
        relief += w * cliffAmps[idx] * ((facet - 0.50) * 1.15 - (cleft * cleft - 0.22) * 0.75);
    }
    return relief;
}

// 0 in sheltered sandy bays .. 1 on exposed headlands and mountain sea cliffs.
double coastalCliffMask(const TerrainParams& p, const Vec3d& unitDir, double mountain, double minWavelengthM) {
    if (p.coastalCliffStrength <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    const double wl = r * 0.09 < 18000.0 ? r * 0.09 : 18000.0;
    const double headland = smoothstep(-0.06, 0.26, fbmOnSphere(unitDir, r, wl, 2, p.seed + 7910u, minWavelengthM));
    const double ridgeCoast = smoothstep(0.08, 0.34, mountain);
    const double combined = headland > ridgeCoast ? headland : ridgeCoast;
    return saturate(p.coastalCliffStrength * combined);
}

// Stark jagged spires for Toxic / alien worlds.
double spiresAt(const TerrainParams& p, const Vec3d& unitDir, double minWavelengthM) {
    if (p.spireAmplitudeM <= 0.0 || p.spireWavelengthM <= 0.0) {
        return 0.0;
    }
    const double r = p.radiusM;
    const double weight = terrainOctaveWeight(p.spireWavelengthM * 0.25, minWavelengthM);
    if (weight <= 0.0) {
        return 0.0;
    }
    const double cluster = smoothstep(0.05, 0.42, fbmOnSphere(unitDir, r, p.spireWavelengthM * 6.5, 2, p.seed + 7800u, minWavelengthM));
    if (cluster <= 0.0) {
        return 0.0;
    }
    const double a = 1.0 - std::fabs(gradientNoise3(unitDir * (r / p.spireWavelengthM), p.seed + 7820u));
    const double b = 1.0 - std::fabs(gradientNoise3(unitDir * (r / (p.spireWavelengthM * 0.55)), p.seed + 7840u));
    const double peak = a * a * a * b * b;
    return weight * p.spireAmplitudeM * cluster * peak;
}

// Planet-wide tropical coral archipelagoes for Ocean worlds (Pelagos):
//   - Broad luminous shallow turquoise lagoon reef shelves (-5.5 m .. -0.8 m underwater) around
//     every island cluster and coastal shoal
//   - 3 realistic tropical island scales blended cleanly with smooth LOD weights:
//       1) Larger buildable islands (550..900 m): gentle flat-to-rolling coastal terraces (+2..+18 m,
//          3..12 deg beaches/flats for bases) crowned by natural rounded lush tropical hills (+28..+78 m)
//       2) Medium tropical islands (220..320 m): +8..+32 m soft vegetated mounds ringed by white beaches
//       3) Tiny sandy cays & curving sand spits (65..120 m): +1.2..+8 m low gentle sandbars & cays
//   - Occasional natural domed tropical peaks / broad craggy volcanic hills (+35..+95 m) with gentle
//     base taper — zero unrealistic needle spikes
double archipelagoIsletsAt(const TerrainParams& p, const Vec3d& unitDir, double oceanFloorH, double minWavelengthM) {
    if (oceanFloorH > 45.0) {
        return oceanFloorH;
    }
    const double r = p.radiusM;
    const double beltWl = clampd(r * 0.055, 14000.0, 32000.0);
    const Vec3d beltDir = bentDirection(unitDir, r, beltWl * 1.4, beltWl * 0.34, p.seed + 7730u);
    const double beltRidge = 1.0 - std::fabs(gradientNoise3(beltDir * (r / beltWl), p.seed + 7735u));
    const double beltPatch = 0.5 + 0.5 * fbmOnSphere(beltDir, r, beltWl * 0.85, 2, p.seed + 7740u, minWavelengthM);
    const double beltChain = smoothstep(0.42, 0.82, beltRidge) * smoothstep(0.18, 0.52, beltPatch);

    const double atollWl = r * 0.06 < 4400.0 ? r * 0.06 : 4400.0;
    const Vec3d atollDir = bentDirection(unitDir, r, atollWl * 1.25, atollWl * 0.28, p.seed + 7746u);
    const double atollFbm = fbmOnSphere(atollDir, r, atollWl, 3, p.seed + 7752u, minWavelengthM);
    const double atollRing = 1.0 - std::fabs(gradientNoise3(atollDir * (r / (atollWl * 0.72)), p.seed + 7758u));
    const double atollMask = smoothstep(-0.30, 0.14, atollFbm) * (0.58 + 0.42 * smoothstep(0.56, 0.88, atollRing));

    // Broaden shallow turquoise shoals around major volcanic islands with satellite coral islets.
    const double coastalShoal = smoothstep(-160.0, -18.0, oceanFloorH) * (1.0 - smoothstep(4.0, 32.0, oceanFloorH));
    const double localReef = smoothstep(-0.26, 0.22, fbmOnSphere(unitDir, r, atollWl, 2, p.seed + 7760u, minWavelengthM));
    const double province = saturate(beltChain * atollMask * 2.45 + coastalShoal * localReef * 0.90);
    if (province <= 0.001) {
        return oceanFloorH;
    }

    // Raise a broad, glowing shallow turquoise lagoon reef shelf (-5.5 m .. -0.8 m underwater)
    // from the seabed without lowering any existing island land already above the reef shelf.
    const double shelfRise = smoothstep(0.03, 0.30, province);
    const double lagoonNoise = 0.5 + 0.5 * fbmOnSphere(atollDir, r, 780.0, 2, p.seed + 7766u, minWavelengthM);
    const double reefShelfH = lerpd(-5.5, -0.8, saturate(lagoonNoise * 1.20 - 0.10));
    double h = oceanFloorH;
    if (h < reefShelfH) {
        h = lerpd(h, reefShelfH, shelfRise);
    }

    // Sculpt 3 smooth tropical island scales plus broad natural domed tropical hills on the reef shelf.
    const double isletEnv = smoothstep(0.14, 0.48, province) * (1.0 - smoothstep(6.0, 34.0, oceanFloorH));
    if (isletEnv <= 0.0) {
        return h;
    }

    const double wLarge = terrainOctaveWeight(360.0, minWavelengthM);
    const double wMed = terrainOctaveWeight(160.0, minWavelengthM);
    const double wCay = terrainOctaveWeight(85.0, minWavelengthM);
    const double wDome = terrainOctaveWeight(280.0, minWavelengthM);
    if (wLarge <= 0.0 && wMed <= 0.0 && wCay <= 0.0 && wDome <= 0.0) {
        return h;
    }

    // Gentle winding turquoise channels separating medium islets and sand cays while keeping larger
    // buildable islands cohesive and easing all shorelines smoothly into wide sandy beaches (never
    // slicing steep dark bluffs straight into the water).
    const Vec3d medWarp = bentDirection(unitDir, r, 460.0, 68.0, p.seed + 7782u);
    const double chNoise = std::fabs(gradientNoise3(medWarp * (r / 360.0), p.seed + 7788u));
    const double channelCut = 0.28 + 0.72 * smoothstep(0.03, 0.30, chNoise);

    // 1) Larger buildable tropical islands (550..900 m wavelength): gentle coastal terraces (+2..+18 m,
    //    3..12 deg beaches/flats for bases) crowned by natural rounded lush tropical hills (+32..+78 m).
    //    Channel recession is applied to the base field before terrace shaping so channels carve
    //    natural sandy coves instead of vertical cliff walls.
    double largeLift = 0.0;
    if (wLarge > 0.0) {
        const Vec3d largeWarp = bentDirection(unitDir, r, 1100.0, 190.0, p.seed + 7768u);
        const double largeBase = fbmOnSphere(largeWarp, r, 760.0, 3, p.seed + 7770u, minWavelengthM);
        const double largeEff = largeBase - 0.11 * (1.0 - channelCut);
        const double terrace = smoothstep(0.05, 0.30, largeEff);
        const double hillCore = smoothstep(0.24, 0.62, largeEff);
        const double hillVar = 0.55 + 0.45 * (0.5 + 0.5 * gradientNoise3(largeWarp * (r / 1800.0), p.seed + 7775u));
        const double terraceRoll = 0.5 + 0.5 * gradientNoise3(largeWarp * (r / 280.0), p.seed + 7778u);
        largeLift = wLarge * (terrace * (13.0 + 5.5 * terraceRoll) + hillCore * hillCore * (36.0 + 38.0 * hillVar));
    }

    // 2) Medium tropical islands (280..360 m wavelength): +8..+26 m soft vegetated domes ringed by
    //    wide curving white sandy beaches with gentle shoreline slopes (< 22 deg).
    double medLift = 0.0;
    if (wMed > 0.0) {
        const double medNoise = fbmOnSphere(medWarp, r, 310.0, 2, p.seed + 7792u, minWavelengthM);
        const double medEff = medNoise - 0.22 * (1.0 - channelCut);
        const double medBody = smoothstep(0.14, 0.60, medEff);
        const double medVar = 0.60 + 0.40 * (0.5 + 0.5 * gradientNoise3(medWarp * (r / 680.0), p.seed + 7798u));
        medLift = wMed * (medBody * (10.5 + 17.5 * medBody * medVar));
    }

    // 3) Tiny sandy cays & curving sand spits (65..120 m wavelength): +1.2..+7.5 m low gentle cays & sandbars.
    double cayLift = 0.0;
    double channelDrop = 0.0;
    if (wCay > 0.0) {
        const Vec3d cayWarp = bentDirection(unitDir, r, 165.0, 32.0, p.seed + 7822u);
        const double cayNoise = gradientNoise3(cayWarp * (r / 105.0), p.seed + 7830u);
        const double cayBody = smoothstep(0.28, 0.74, cayNoise);
        const double spitRidge = 1.0 - std::fabs(gradientNoise3(cayWarp * (r / 225.0), p.seed + 7842u));
        const double spitGate = smoothstep(0.05, 0.45, gradientNoise3(cayWarp * (r / 520.0), p.seed + 7848u));
        const double spit = smoothstep(0.80, 0.97, spitRidge) * spitGate;
        cayLift = wCay * (cayBody * 8.8 + spit * 5.8) * (0.40 + 0.60 * channelCut);
        channelDrop = 1.2 * (1.0 - channelCut) * wCay * (1.0 - smoothstep(0.0, 6.0, largeLift));
    }

    const double islandLift =
        largeLift +
        medLift * (1.0 - 0.55 * smoothstep(0.0, 12.0, largeLift)) +
        cayLift * (1.0 - 0.70 * smoothstep(0.0, 8.0, largeLift + medLift));

    // Occasional natural domed tropical peaks / broad rolling volcanic hills (+32..+84 m) with wide
    // footprints and gentle quadratic base tapers — lush forested domes without sheer coastal cliffs.
    double domeLift = 0.0;
    if (wDome > 0.0) {
        const Vec3d domeWarp = bentDirection(unitDir, r, 800.0, 110.0, p.seed + 7892u);
        const double domeGate = smoothstep(0.10, 0.48, gradientNoise3(domeWarp * (r / 2200.0), p.seed + 7901u));
        if (domeGate > 0.0) {
            const double domeN = fbmOnSphere(domeWarp, r, 660.0, 2, p.seed + 7905u, minWavelengthM);
            const double domeCore = smoothstep(0.20, 0.72, domeN) * domeGate;
            if (domeCore > 0.0) {
                const double domeVar = 0.5 + 0.5 * gradientNoise3(domeWarp * (r / 1200.0), p.seed + 7913u);
                double ridgeMod = 1.0;
                const double wRidge = terrainOctaveWeight(140.0, minWavelengthM);
                if (wRidge > 0.0) {
                    const double rn = 1.0 - std::fabs(gradientNoise3(domeWarp * (r / 165.0), p.seed + 7917u));
                    ridgeMod += wRidge * 0.10 * (rn * rn - 0.45);
                }
                const double domeShaped = domeCore * domeCore;
                domeLift = wDome * domeShaped * (32.0 + 52.0 * domeVar) * ridgeMod;
            }
        }
    }

    return h + isletEnv * (islandLift + domeLift - channelDrop);
}

} // namespace

TerrainModel::Land TerrainModel::landAt(const Vec3d& unitDir, double minWavelengthM, bool wholeBluffs) const {
    const TerrainParams& p = Params;
    const double r = p.radiusM;

    // Continents, with the coastline bent at two sizes.
    Vec3d shore = bentDirection(unitDir, r, p.continentWavelengthM * 0.35, p.continentWavelengthM * 0.07, p.seed + 100u);
    if (terrainOctaveWeight(p.continentWavelengthM * 0.05, minWavelengthM) > 0.0) {
        shore = bentDirection(shore, r, p.continentWavelengthM * 0.05, p.continentWavelengthM * 0.008, p.seed + 110u);
    }
    const double continent = fbmOnSphere(shore, r, p.continentWavelengthM, 7, p.seed, minWavelengthM);
    const double e = clampd(2.2 * continent + p.seaBias, -kContinentClamp, kContinentClamp);

    // Land rises as e^1.5, which is flat at the shoreline and steepens inland.
    // On exposed headland coasts, landness ramps rapidly right from sea level so mountains and
    // rocky cliffs march straight into the surf; in sheltered bays it ramps gently for wide beaches.
    const double headlandCoast = coastalCliffMask(p, unitDir, 0.0, minWavelengthM);
    double base = e >= 0.0 ? p.landScaleM * e * std::sqrt(e) + 16.0 * smoothstep(0.0, 0.035, e) : p.oceanScaleM * e;
    const double shoreStart = lerpd(0.02, 0.001, headlandCoast);
    const double shoreEnd = lerpd(0.25, 0.035, headlandCoast);
    double landness = smoothstep(shoreStart, shoreEnd, e);

    // Ocean worlds: add curved volcanic island archipelagos and wide shallow coastal shelves.
    if (p.terrainKind == EPlanetTerrainKind::Ocean) {
        const Vec3d arcDir = bentDirection(unitDir, r, r * 0.28, r * 0.065, p.seed + 7700u);
        const double arcLine = 1.0 - std::fabs(gradientNoise3(arcDir * (r / (r * 0.38)), p.seed + 7710u));
        const double arcMask = smoothstep(0.68, 0.94, arcLine);
        const double beads = 0.5 + 0.5 * fbmOnSphere(arcDir, r, r * 0.09, 4, p.seed + 7720u, minWavelengthM);
        const double island = arcMask * smoothstep(0.42, 0.85, beads);
        if (island > 0.0) {
            const double volcano = island * island * (700.0 + 650.0 * smoothstep(0.45, 0.9, beads));
            base = base + volcano;
            landness = landness > island ? landness : island;
        }
        // Broad shallow turquoise coastal shelves around islands (-160 m .. +14 m).
        if (base > -160.0 && base < 14.0) {
            const double shelf = smoothstep(-160.0, -14.0, base) * (1.0 - smoothstep(-4.0, 14.0, base));
            base = lerpd(base, -4.5, 0.65 * shelf);
        }
    }

    // How rough this region is: plains at 0, broken uplands at 1.
    const double roughness =
        smoothstep(-0.35, 0.45, fbmOnSphere(unitDir, r, p.roughnessWavelengthM, 2, p.seed + 500u, minWavelengthM));

    // Smooth macro mountain-belt mask (95..145 km) and Desert erg sand-sea province mask.
    double macroRange = 0.0;
    if (landness > 0.0) {
        const double maskNoise = fbmOnSphere(unitDir, r, p.mountainMaskWavelengthM, 3, p.seed + 1000u, minWavelengthM);
        const double maskLow = p.terrainKind == EPlanetTerrainKind::Alpine ? -0.10 : 0.0;
        const double maskHigh = p.terrainKind == EPlanetTerrainKind::Alpine ? 0.24 : 0.34;
        macroRange = landness * smoothstep(maskLow, maskHigh, maskNoise);
    }
    const double duneProvince =
        p.duneAmplitudeM > 0.0 ? desertDuneProvinceAt(p, unitDir, minWavelengthM) : 0.0;

    // Tier 1 Real-Lidar spherical geography replacement (Arden, Kharis, Vesper, Cinder).
    // When a planet has an active Real-Lidar stamp bank, 100% of its geography uses the smooth
    // broad continental/province pedestal + true Real-Lidar stamps (NEVER mixing back to old
    // procedural Perlin peaks in overlap dips, which guarantees ZERO vertical monolith spikes
    // AND skips all redundant procedural mountain/crag/buttress/gully synthesis!).
    // When disabled (-NoLidarStamps / r.SpaceGame.LidarStamps 0) or on unstamped worlds, the
    // exact procedural baseline runs bit-for-bit unchanged.
    if (hasActiveStamps()) {
        const double shrink = clampd(r / 340000.0, 0.36, 1.0);
        const double provWl = r * 0.26 < 38000.0 ? r * 0.26 : 38000.0;
        const double provNoise = fbmOnSphere(unitDir, r, provWl, 2, p.seed + 7940u, minWavelengthM);
        const double provLow = p.terrainKind == EPlanetTerrainKind::Alpine ? -0.30 : -0.18;
        const double provHigh = p.terrainKind == EPlanetTerrainKind::Alpine ? 0.22 : 0.34;
        const double broadUpland = landness * smoothstep(provLow, provHigh, provNoise);
        const double smoothProvince = saturate(macroRange * 0.85 + broadUpland * 0.65);

        const double gentleHillAmp =
            lerpd(p.hillAmplitudeMinM * 0.45, p.hillAmplitudeMaxM * 0.18, roughness) *
            (0.04 + 0.96 * landness * landness) * (1.0 - 0.72 * duneProvince);
        const double gentleHills =
            gentleHillAmp * fbmOnSphere(unitDir, r, p.hillWavelengthM, 3, p.seed + 3000u, minWavelengthM);

        const double smoothCoastCliff = coastalCliffMask(p, unitDir, smoothProvince * 0.5, minWavelengthM);
        const bool hasOcean = p.living && (p.terrainKind != EPlanetTerrainKind::Desert) &&
                              (p.terrainKind != EPlanetTerrainKind::Volcanic) &&
                              (p.terrainKind != EPlanetTerrainKind::Moon) &&
                              (p.terrainKind != EPlanetTerrainKind::IceMoon);

        double smoothEnvelopeM = base;
        if (p.terrainKind == EPlanetTerrainKind::Earthlike) {
            smoothEnvelopeM = base + macroRange * (1250.0 * shrink) +
                              macroRange * macroRange * (520.0 * shrink) +
                              broadUpland * (220.0 * shrink) + gentleHills;
        } else if (p.terrainKind == EPlanetTerrainKind::Alpine) {
            smoothEnvelopeM = base + macroRange * (860.0 * shrink) +
                              broadUpland * (280.0 * shrink) + gentleHills;
        } else if (p.terrainKind == EPlanetTerrainKind::Desert) {
            const double mesaProv = 1.0 - smoothstep(0.22, 0.62, duneProvince);
            smoothEnvelopeM = base + (macroRange * 360.0 + broadUpland * 190.0) * shrink * mesaProv +
                              gentleHills * 0.65;
        } else if (p.terrainKind == EPlanetTerrainKind::Volcanic) {
            smoothEnvelopeM = base + (macroRange * 520.0 + broadUpland * 220.0) * shrink +
                              gentleHills * 0.70;
        } else {
            smoothEnvelopeM = base + macroRange * (420.0 * shrink) + gentleHills;
        }

        RangeShape range{unitDir};
        if (p.regionalRelief && p.terrainKind == EPlanetTerrainKind::Earthlike) {
            // Keep the floodplain and the sill holding up Valehaven Lake.
            const double weight = isArdenSurvey(p)
                ? smoothstep(kCatchmentRadiusM, kCatchmentRadiusM + kCatchmentBlendM, length(unitDir - kArdenValley) * r) : 1.;
            range = shapeRange(unitDir, r, smoothProvince, minWavelengthM, p.seed + 12481u, weight);
            smoothEnvelopeM += (smoothEnvelopeM - base - gentleHills) * (range.elevation - 1.0);
            // Long, low undulations between basins are resolved by the
            // drainage survey. The ordinary 3.8 km hills vanish at that
            // sample spacing and leave continuous diagonal plane slopes.
            const double piedmont = weight * smoothstep(16., 55., base)
                                   * (1. - smoothstep(.04, .64, smoothProvince));
            if (piedmont > 0.) {
                const double swale = fbmOnSphere(unitDir, r, 17300., 3, p.seed + 12438u, minWavelengthM);
                smoothEnvelopeM += (26. + 22. * roughness) * swale * piedmont * shrink;
            }
        }

        StampEvalContext sctx;
        sctx.landness = landness;
        sctx.mountain = smoothProvince;
        sctx.province = smoothProvince;
        sctx.baseHeightM = smoothEnvelopeM;
        sctx.coastalCliff = smoothCoastCliff;
        sctx.duneProvince = duneProvince;
        sctx.latitude = std::fabs(unitDir.z);
        sctx.roughness = roughness;
        sctx.terrainKind = static_cast<uint8_t>(p.terrainKind);
        sctx.hasOcean = hasOcean;

        const StampSample lidarStamp = Params.stampBank->evaluateAt(
            range.sampleDirection, r, p.seed, minWavelengthM, sctx, Params.stampParams);

        Land land;
        land.heightM = smoothEnvelopeM + lidarStamp.deltaHeightM * range.detail;
        // Exposed coastal headlands rise cleanly out of the surf (72..116 m sea bluffs sculpted by
        // real Big Sur / Acadia Lidar stamps), while sheltered bays ease into broad sandy coves.
        if (smoothCoastCliff > 0.20 && land.heightM > 0.0 && hasOcean) {
            const double cliffWeight = wholeBluffs ? 1.0 : terrainOctaveWeight(210.0, minWavelengthM); // (it lifts all the land behind the cliff, not the cliff alone)
            const double bluffScale = clampd(r / 300000.0, 0.48, 1.0);
            const double cliffScaleM = 0.95 + 0.95 * (0.5 + 0.5 * gradientNoise3(unitDir * (r / 320.0), p.seed + 7915u));
            const double x = land.heightM / cliffScaleM;
            const double cliffRise = 1.0 - std::exp(-x * x * 1.30);
            const double headlandStrength = smoothstep(0.20, 0.68, smoothCoastCliff);
            const double bluffHeightM =
                (72.0 + 44.0 * (0.5 + 0.5 * gradientNoise3(unitDir * (r / 950.0), p.seed + 7918u))) * bluffScale;
            land.heightM += cliffRise * headlandStrength * bluffHeightM * cliffWeight;
        }

        const double nearSea = std::fabs(land.heightM);
        const double beachFlatten = 1.0 - smoothCoastCliff;
        if (nearSea < 15.0 && beachFlatten > 0.0 && p.terrainKind != EPlanetTerrainKind::Alpine) {
            const double flatFactor = 0.26 + 0.74 * smoothstep(0.0, 15.0, nearSea);
            land.heightM *= lerpd(1.0, flatFactor, beachFlatten);
        }

        const double lidarRelief = saturate((lidarStamp.deltaHeightM + 60.0) / 520.0);
        double lidarMtn = saturate(
            smoothProvince * 0.34 +
            lidarRelief * (0.48 + 0.52 * smoothProvince));
        if (range.coverage > 0.) {
            // Carry the actual crest network into forest, snow and scree placement.
            // A large positive outcrop in the source tile may now be a floor.
            const double exposed = smoothstep(180., 1760., smoothEnvelopeM - base - gentleHills);
            const double local = saturate((lidarStamp.deltaHeightM * range.detail + 45.) / 490.);
            const double alpine = .07 * smoothProvince + .64 * exposed + .50 * local;
            lidarMtn = lerpd(lidarMtn, saturate(alpine), range.coverage);
        }
        if (p.terrainKind == EPlanetTerrainKind::Desert) {
            // Keep pure golden sand-dune erg basins clean of rock/mesa prominence.
            lidarMtn *= 1.0 - 0.85 * smoothstep(0.28, 0.65, duneProvince);
        }

        land.landness = landness;
        land.mountain = lidarMtn;
        land.range = macroRange;
        land.roughness = roughness;
        land.flowMask = lidarStamp.flowMask;
        land.talusMask = lidarStamp.talusMask;
        land.wearMask = lidarStamp.wearMask;
        land.strataMask = lidarStamp.strataMask;
        land.stampWeight = lidarStamp.weight;
        return land;
    }

    double mountain = 0.0;
    double range = macroRange;
    double carved = 0.0; // metres taken off mountain flanks by gullies
    if (macroRange > 0.0) {
        const Vec3d bent = bentDirection(unitDir, r, p.mountainWavelengthM * 2.6, p.mountainWavelengthM * 0.38, p.seed + 1500u);
        const double relief = std::pow(macroRange, p.terrainKind == EPlanetTerrainKind::Alpine ? 1.05 : 1.2);
        mountain = relief * mountainsOnSphere(bent, r, p.mountainWavelengthM, kMountainOctaves, p.seed + 2000u, minWavelengthM);
        carved = gulliesAt(unitDir, relief, mountain, minWavelengthM);
    }

    const MesoRidgeSample meso = mesoRidgesAt(p, unitDir, landness, minWavelengthM);
    const double mesoContrib = meso.peak * 0.90 + mountain * 0.45;
    double combinedMountain = saturate(mountain > mesoContrib ? mountain : mesoContrib);
    if (meso.peak * 0.72 > range) {
        range = meso.peak * 0.72;
    }

    const double ergSmooth = duneProvince * (1.0 - smoothstep(0.10, 0.36, combinedMountain));
    const double ergCalm = 1.0 - 0.92 * ergSmooth;
    const double ergHillCalm = 1.0 - 0.68 * ergSmooth;

    const double hillAmplitude =
        lerpd(p.hillAmplitudeMinM, p.hillAmplitudeMaxM, saturate(roughness * 0.72 + combinedMountain * 0.85)) *
        (0.04 + 0.96 * landness * landness) * ergHillCalm;
    const double hills = hillAmplitude * fbmOnSphere(unitDir, r, p.hillWavelengthM, 5, p.seed + 3000u, minWavelengthM);
    const double mounds = p.moundAmplitudeM * (0.35 + 0.65 * roughness + combinedMountain) * (0.12 + 0.88 * landness) *
                          ergCalm * fbmOnSphere(unitDir, r, p.moundWavelengthM, 4, p.seed + 3500u, minWavelengthM);

    const double crags = alpineCragsAt(p, unitDir, combinedMountain, minWavelengthM);
    const double buttresses = rockButtressesAt(p, unitDir, combinedMountain, meso.flank, minWavelengthM);
    double h = base + p.mountainAmplitudeM * mountain - carved + meso.heightM + crags + buttresses + hills + mounds;

    // Stratified cliff escarpments: localized organic rock-ledge benches & bold cliff faces on
    // mountain flanks and meso-ridge walls, modulated by a cluster mask so cliffs never read as
    // uniform parallel stripes.
    if (p.escarpmentStrength > 0.0 && p.escarpmentStepM > 1.0 && landness > 0.05) {
        const double escWeight = terrainOctaveWeight(p.escarpmentStepM * 2.5, minWavelengthM);
        const double flank = saturate(meso.flank * 0.95 + smoothstep(0.14, 0.45, mountain));
        const double ledgeMask = smoothstep(-0.12, 0.48,
                                            gradientNoise3(unitDir * (r / (p.escarpmentStepM * 26.0)), p.seed + 7937u));
        if (escWeight > 0.0 && flank > 0.0 && ledgeMask > 0.0) {
            const double strataWl = p.escarpmentStepM * 36.0;
            const double strataWarp = p.escarpmentStepM * 1.15 *
                                      gradientNoise3(unitDir * (r / strataWl), p.seed + 7925u);
            const double hs = h + strataWarp;
            const double q = hs / p.escarpmentStepM;
            const double band = std::floor(q);
            const double frac = q - band;
            const double stepped = (band + smoothstep(0.14, 0.48, frac)) * p.escarpmentStepM - strataWarp;
            h = lerpd(h, stepped, p.escarpmentStrength * ledgeMask * flank * escWeight * landness * (1.0 - smoothstep(0.15, 0.55, duneProvince)));
        }
    }

    // Terraced sandstone mesas/buttes, basalt plateaus, or acid flats.
    if (p.mesaStrength > 0.0 && p.mesaStepM > 1.0 && landness > 0.1) {
        const double mesaWeight = terrainOctaveWeight(p.mesaStepM * 3.0, minWavelengthM);
        if (mesaWeight > 0.0) {
            const double rawMesaMask =
                smoothstep(0.02, 0.44, fbmOnSphere(unitDir, r, p.continentWavelengthM * 0.14, 3, p.seed + 7300u, minWavelengthM));
            const double mesaMask = rawMesaMask * (1.0 - smoothstep(0.15, 0.55, duneProvince));
            const double q = h / p.mesaStepM;
            const double band = std::floor(q);
            const double frac = q - band;
            const double terraced = (band + smoothstep(0.14, 0.34, frac)) * p.mesaStepM;
            h = lerpd(h, terraced, p.mesaStrength * mesaMask * mesaWeight * landness);
        }
    }

    // Archetype landscape features.
    double canyonCut = 0.0;
    if (p.canyonDepthM > 0.0) {
        canyonCut = canyonsAt(p, unitDir, minWavelengthM);
        const double canyonScale =
            p.terrainKind == EPlanetTerrainKind::Alpine ? (0.35 + 0.65 * landness) :
            p.terrainKind == EPlanetTerrainKind::Desert ? (1.0 - smoothstep(0.15, 0.55, duneProvince)) : 1.0;
        canyonCut *= canyonScale;
        h -= canyonCut;
    }
    if (p.rilleDepthM > 0.0) {
        const double rille = rillesAt(p, unitDir, minWavelengthM);
        h -= rille * (1.0 - 0.78 * smoothstep(0.15, 0.48, combinedMountain));
    }
    if (p.duneAmplitudeM > 0.0 && duneProvince > 0.0) {
        const double dune = desertDunesAt(p, unitDir, duneProvince, minWavelengthM);
        const double rockFade = (1.0 - smoothstep(0.12, 0.42, combinedMountain)) *
                                (1.0 - 0.85 * smoothstep(0.18, 0.55, meso.flank)) *
                                (1.0 - smoothstep(18.0, 75.0, canyonCut));
        h += dune * rockFade;
    }
    if (p.fractureAmplitudeM > 0.0) {
        h += iceFracturesAt(p, unitDir, minWavelengthM);
    }
    if (p.calderaDepthM > 0.0) {
        const double caldera = calderaField(p, unitDir, minWavelengthM);
        h += caldera * (p.terrainKind == EPlanetTerrainKind::Ocean ? landness : 1.0);
    }
    if (p.spireAmplitudeM > 0.0) {
        h += spiresAt(p, unitDir, minWavelengthM);
    }

    // Ocean worlds (Pelagos): planet-wide tiny-islet coral archipelagoes, glowing shallow turquoise
    // reef shelves, and dramatic volcanic sea-stack islands scattered across open ocean basins.
    bool onArchipelagoIslet = false;
    if (p.terrainKind == EPlanetTerrainKind::Ocean) {
        const double preArchH = h;
        h = archipelagoIsletsAt(p, unitDir, h, minWavelengthM);
        onArchipelagoIslet = (h > preArchH + 0.25) && (preArchH < 10.0);
        if (onArchipelagoIslet) {
            if (h > 0.0) {
                const double islLand = smoothstep(0.0, 18.0, h);
                if (islLand > landness) {
                    landness = islLand;
                }
            }
            if (h > 65.0) {
                const double domeMtn = smoothstep(65.0, 220.0, h) * 0.45;
                if (domeMtn > combinedMountain) {
                    combinedMountain = domeMtn;
                }
            }
        }
    }

    // Coastal variety: sheltered bays flatten into broad sandy beaches & coastal dunes, while
    // exposed headlands and mountain coasts rise sharply (30..95 m) with jagged faceted rock
    // ribs, vertical sea-clefts, and stepped wave-cut ledges (C-infinity shoulder at the waterline).
    const double cliffMask = onArchipelagoIslet ? 0.0 : coastalCliffMask(p, unitDir, combinedMountain, minWavelengthM);
    if (cliffMask > 0.20 && h > 0.0 && p.living) {
        const double cliffWeight = wholeBluffs ? 1.0 : terrainOctaveWeight(210.0, minWavelengthM); // (it lifts all the land behind the cliff, not the cliff alone)
        const double bluffScale = clampd(r / 300000.0, 0.48, 1.0);
        const double cliffScaleM = 0.95 + 0.95 * (0.5 + 0.5 * gradientNoise3(unitDir * (r / 320.0), p.seed + 7915u));
        const double x = h / cliffScaleM;
        const double cliffRise = 1.0 - std::exp(-x * x * 1.30);
        const double headlandStrength = smoothstep(0.20, 0.68, cliffMask);
        const double bluffHeightM =
            (72.0 + 44.0 * (0.5 + 0.5 * gradientNoise3(unitDir * (r / 950.0), p.seed + 7918u))) * bluffScale;
        const double origH = h;
        h += cliffRise * headlandStrength * bluffHeightM * cliffWeight;

        const double headlandBand = cliffRise * headlandStrength * (1.0 - smoothstep(140.0, 300.0, origH));
        if (headlandBand > 0.0) {
            const double coastalCrag = coastalCliffReliefAt(p, unitDir, minWavelengthM) * bluffScale;
            h += headlandBand * coastalCrag;
            if (h < origH * 0.35) {
                h = origH * 0.35;
            }
        }
    }

    Land land;
    land.heightM = h;

    const double nearSea = std::fabs(land.heightM);
    const double beachFlatten = 1.0 - cliffMask;
    if (!onArchipelagoIslet && nearSea < 15.0 && beachFlatten > 0.0 && p.terrainKind != EPlanetTerrainKind::Alpine) {
        // Smooth C1 cubic Hermite blend into coastal hills so sheltered beaches never show a sharp contour kink.
        const double flatFactor = 0.26 + 0.74 * smoothstep(0.0, 15.0, nearSea);
        land.heightM *= lerpd(1.0, flatFactor, beachFlatten);
    }
    land.landness = landness;
    land.mountain = combinedMountain;
    land.range = range;
    land.roughness = roughness;
    return land;
}

double TerrainModel::gulliesAt(const Vec3d& unitDir, double relief, double mountain, double minWavelengthM) const {
    const TerrainParams& p = Params;
    const double r = p.radiusM;
    if (p.gullyDepth <= 0.0) {
        return 0.0;
    }
    // Low ground keeps its shape: a gully cannot cut deeper than there is mountain to cut.
    const double standing = p.mountainAmplitudeM * mountain;
    const double room = smoothstep(40.0, 700.0, standing);
    if (room <= 0.0) {
        return 0.0;
    }

    // Which way is downhill, on the mountains' broad shape (what stood before the gullies).
    // Sample with a centered finite difference on a broad smoothing scale so zero-gradient ridge
    // crests and gentle valley aprons never inject parasitic high-frequency wave reversals.
    const double broadFloor = p.gullyWavelengthM * 1.35;
    const double broadM = minWavelengthM > broadFloor ? minWavelengthM : broadFloor;
    const Vec3d helper = std::fabs(unitDir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d t1 = normalized(cross(helper, unitDir));
    const Vec3d t2 = cross(unitDir, t1);
    const double stepM = 0.04 * p.gullyWavelengthM;
    const auto broadHeight = [&](const Vec3d& dir) {
        const Vec3d bent = bentDirection(dir, r, p.mountainWavelengthM * 2.6, p.mountainWavelengthM * 0.38, p.seed + 1500u);
        return p.mountainAmplitudeM * relief * mountainsOnSphere(bent, r, p.mountainWavelengthM, kMountainOctaves, p.seed + 2000u, broadM);
    };
    const double h1p = broadHeight(normalized(unitDir + t1 * (stepM / r)));
    const double h1m = broadHeight(normalized(unitDir - t1 * (stepM / r)));
    const double h2p = broadHeight(normalized(unitDir + t2 * (stepM / r)));
    const double h2m = broadHeight(normalized(unitDir - t2 * (stepM / r)));
    Vec3d uphill = t1 * ((h1p - h1m) / (2.0 * stepM)) + t2 * ((h2p - h2m) / (2.0 * stepM)); // rise over run

    // Erosion gullies only incise real mountain flanks (> ~5 deg broad slope). Fading amplitude
    // cleanly to zero on gentle valley aprons and ridge-crest zero-gradient lines prevents gullyNoise's
    // cos(2*pi*dot(from, wave)) from snapping to +1.0 at wave=0 and raising razor-thin sawtooth walls.
    const double broadSteepness = length(uphill);
    const double slopeFade = smoothstep(0.09, 0.30, broadSteepness);
    if (slopeFade <= 0.0) {
        return 0.0;
    }

    double depth = 0.0;
    double amplitude = p.gullyDepth * p.mountainAmplitudeM * relief * room * slopeFade;
    double wavelength = p.gullyWavelengthM;
    for (int i = 0; i < p.gullyOctaves; ++i) {
        // Steeper ground carries more, narrower channels, up to what the lattice can draw.
        // Channels form on quite gentle ground and crowd closer as it steepens, up to what the
        // lattice can draw. Dead level ground has none.
        const Vec3d across = cross(unitDir, uphill);
        const double steepness = length(across);
        const Vec3d wave = across * (p.gullyCrowding / (steepness + p.gullyGentleSlope));
        // (A channel is about half a pattern cell across, and where the slope turns sharply the
        // pattern is squeezed tighter still. A mesh shows it only once it has some eight cells
        // to a channel: any fewer and ribs come out as saw teeth along every crest.)
        const double weight = terrainOctaveWeight(wavelength * 0.15, minWavelengthM);
        // Where neighbouring wave trains agree (level ground) the value is 1; where they do not
        // it averages kGullyMean. A mesh too coarse to show this size of channel gets that
        // average in its place.
        const double agreement = gullyAgreement(wave);
        const double mean = lerpd(kGullyMean, 1.0, agreement);
        double value = mean;
        if (weight > 0.0) {
            // Organic 3D domain warping bends erosion gullies naturally down mountain flanks so
            // periodic cosine waves never read as faint mechanical parallel stripes from afar.
            const Vec3d gullyDir =
                bentDirection(unitDir, r, wavelength * 1.4, wavelength * 0.28, octaveSeed(p.seed + 2530u, i));
            const GullySample g = gullyNoise(gullyDir * (r / wavelength), wave, octaveSeed(p.seed + 2600u, i));
            // Ribs are pinched to a crisp ridge (with finite crest rounding to avoid mesh sawtooth
            // aliasing) and channel floors left round.
            const double low = saturate(0.5 - 0.5 * g.value);
            constexpr double kPinchEps = 0.004;
            constexpr double kPinchBase = 0.0632455532;  // sqrt(0.004)
            constexpr double kPinchSpan = 0.9387524488;  // sqrt(1.004) - sqrt(0.004)
            const double rawRoot = std::sqrt(low + kPinchEps);
            const double root = (rawRoot - kPinchBase) / kPinchSpan;
            const double pinched = lerpd(g.value, 1.0 - 2.0 * root, kGullyPinch);
            const double steeper = lerpd(1.0, 0.5 / (rawRoot * kPinchSpan) < 2.5 ? 0.5 / (rawRoot * kPinchSpan) : 2.5, kGullyPinch);
            value = lerpd(mean, pinched, weight);
            // Finer channels run down the sides of the coarser ones.
            uphill = uphill + g.change * (steeper * weight * amplitude / wavelength);
        }
        depth += amplitude * (mean - value);
        amplitude *= p.gullyGain;
        wavelength *= 0.5;
    }
    // A channel never cuts through the bottom of its mountain (which could let the sea in).
    const double most = 0.9 * standing;
    return depth > 0.0 ? most * std::tanh(depth / most) : depth;
}

#include "PlanetCharts.inl"

namespace {
double riverPresence(double range) { return 1.0 - smoothstep(0.03, 0.15, range); }
} // namespace

double TerrainModel::riverPresenceAt(const Vec3d& unitDir) const {
    if (Vec3d then; chartAt(unitDir, then) > 0.5 && !(Nature && wildAt(unitDir) > 0.5)) { return Built->land->riverPresenceAt(then); }
    if (Nature && wildAt(unitDir) > 0.5) { return sampleWild(unitDir, 0.0).heightM > -3.0 ? 1.0 : 0.0; }
    const Land land = landAt(unitDir, 0.0);
    double presence = riverPresence(land.range);
    if (Water.isBuilt() && presence > 0.0) {
        const double uncut = land.heightM + Water.fillAt(unitDir);
        presence *= smoothstep(-3.0, 1.0, uncut);
        if (presence > 0.0) {
            const RiverSample river = Water.riverAt(unitDir);
            if (river.found) {
                presence *= 1.0 - smoothstep(14.0, 38.0, river.waterHeightM - uncut);
            }
        }
    }
    return presence;
}

// Ground made level for something built on it. Leaves in siteKeep how much of the wild ground remains.
void TerrainModel::gradeSites(const Vec3d& unitDir, const Vec3d& groundM, double& height, double& siteKeep, bool& inPit, double& bankShare) const {
    const TerrainParams& p = Params;
    const double r = p.radiusM;
    for (const Site& site : Sites) {
        const double d = length(unitDir - site.dir) * r;
        const double maxReach = (site.gradeMode == ESiteGradeMode::TerracedCityField && site.terraceMaxReachM > 0.0)
            ? site.terraceMaxReachM
            : (site.radiusM + site.blendM * 1.20);
        if (d < maxReach) {
            // Spherical curvature compensation: rigid UE site actors lie on the tangent plane at site.dir,
            // so radial terrain height rises by +d^2/(2*R0) outward from site center to stay flush to < 1 mm!
            const double R0 = std::max(1.0, r + site.heightM);
            const double e = dot(unitDir, site.east) * R0;
            const double n = dot(unitDir, site.north) * R0;
            const double d2 = e * e + n * n;
            const double curvM = d2 / (2.0 * R0);

            auto applyPadPatches = [&](const std::vector<SitePadPatch>& patches) {
                double maxW = 0.0;
                double sumW = 0.0;
                double sumWH = 0.0;
                bool hasHardGuard = false;
                double hardGuardCeiling = 1.0e18;
                double softGuardWeight = 0.0;
                double softGuardCeiling = 1.0e18;

                for (const SitePadPatch& patch : patches) {
                    const double dx = e - patch.centerEastM;
                    const double dy = n - patch.centerNorthM;
                    const double effBlend = std::max(0.5, patch.blendM);
                    const double guardOuter = patch.bInteriorCutGuard ? 3.7 : 0.0;
                    const double patchMargin = effBlend > guardOuter ? effBlend : guardOuter;
                    const double cornerR = std::sqrt(patch.halfX * patch.halfX + patch.halfY * patch.halfY);
                    const double patchReach = cornerR + patchMargin + 1.0;
                    if (dx * dx + dy * dy > patchReach * patchReach) {
                        continue;
                    }
                    const double lx = dx * patch.cosYaw + dy * patch.sinYaw;
                    const double ly = -dx * patch.sinYaw + dy * patch.cosYaw;
                    const double qx = std::abs(lx) - patch.halfX;
                    const double qy = std::abs(ly) - patch.halfY;
                    const double ox = qx > 0.0 ? qx : 0.0;
                    const double oy = qy > 0.0 ? qy : 0.0;
                    const double sd = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0);

                    const double patchTargetH = site.heightM + patch.floorRelM + curvM;
                    if (sd < effBlend) {
                        const double w = 1.0 - smoothstep(0.0, effBlend, sd);
                        if (w > maxW) {
                            maxW = w;
                        }
                        const double w2 = w * w;
                        const double powW = w2 * w2 + 1.0e-6 * w;
                        sumW += powW;
                        sumWH += powW * patchTargetH;
                    }
                    if (patch.bInteriorCutGuard && sd < 3.7) {
                        const double guardH = patchTargetH - 0.18;
                        if (sd <= 1.2) {
                            hasHardGuard = true;
                            if (guardH < hardGuardCeiling) {
                                hardGuardCeiling = guardH;
                            }
                        } else {
                            const double gw = 1.0 - smoothstep(1.2, 3.7, sd);
                            if (gw > softGuardWeight || (gw == softGuardWeight && guardH < softGuardCeiling)) {
                                softGuardWeight = gw;
                                softGuardCeiling = guardH;
                            }
                        }
                    }
                }

                if (sumW > 0.0 && maxW > 0.0) {
                    const double targetH = sumWH / sumW;
                    height = lerpd(height, targetH, maxW);
                    const double patchFade = 1.0 - maxW;
                    if (patchFade < siteKeep) {
                        siteKeep = patchFade;
                    }
                }
                if (hasHardGuard) {
                    if (height > hardGuardCeiling) {
                        height = hardGuardCeiling;
                    }
                } else if (softGuardWeight > 0.0 && height > softGuardCeiling) {
                    height = lerpd(height, softGuardCeiling, softGuardWeight);
                }
            };

            if (site.gradeMode == ESiteGradeMode::PerFootprintMicroGrade) {
                applyPadPatches(site.padPatches);
                continue;
            }

            if (site.gradeMode == ESiteGradeMode::TerracedCityField) {
                const SiteTerraceField& tf = site.terraceField;
                double gridH = 0.0;
                double maskW = 0.0;
                if (sampleTerraceFieldAt(tf, e, n, gridH, maskW)) {
                    double radialW = 1.0;
                    if (tf.weights.empty() && tf.innerRadiusM > 1.0 && d > tf.innerRadiusM) {
                        const double skirtWarp = gradientNoise3(groundM * (1.0 / 88.0), p.seed + 8821u);
                        const double effRadBlend = std::max(10.0, tf.blendM) * (0.86 + 0.28 * skirtWarp);
                        radialW = 1.0 - smoothstep(tf.innerRadiusM, tf.innerRadiusM + effRadBlend, d);
                    }
                    const double fieldW = saturate(maskW * radialW);
                    if (fieldW > 0.0) {
                        const double terraceTargetH = site.heightM + (gridH - tf.datumZM) + curvM;
                        height = lerpd(height, terraceTargetH, fieldW);
                        const double terraceFade = 1.0 - fieldW;
                        if (terraceFade < siteKeep) {
                            siteKeep = terraceFade;
                        }
                    }
                }
                if (tf.yards) {
                    const YardLevel bed = tf.yards->sample(e,n);
                    if (bed.share>0.) {
                        height = lerpd(height,site.heightM+curvM+bed.floor,bed.share);
                        siteKeep = std::min(siteKeep,1.-bed.share);
                    }
                }
                if (tf.rim) { height = tf.rim->raise(e, n, site.heightM + curvM, height); }
                if (tf.bank) { height = tf.bank->lay(e, n, height, siteKeep, &bankShare); }
                if (!site.padPatches.empty()) {
                    applyPadPatches(site.padPatches);
                }
                continue;
            }

            double fade = 0.0;
            if (d > site.radiusM) {
                // Keep the level building core 100% flat so zero foundations float, while organically
                // breaking up the outer cut-and-fill grading skirt so hillsides wrap naturally around the site.
                const double skirtWarp = gradientNoise3(groundM * (1.0 / 88.0), p.seed + 8821u);
                const double effBlend = site.blendM * (0.86 + 0.28 * skirtWarp);
                fade = smoothstep(site.radiusM, site.radiusM + effBlend, d);
            }
            double targetH = site.heightM + curvM;
            if (site.pitDepthM > 0.0 && site.pitOuterHalfM > 0.0 && d < site.pitOuterHalfM * 1.45) {
                const double cheb = std::max(std::abs(n), std::abs(e));
                if (cheb < site.pitOuterHalfM + 18.0) {
                    inPit = true;
                }
                if (cheb < site.pitOuterHalfM) {
                    const double span = std::max(1.0, site.pitOuterHalfM - site.pitInnerHalfM);
                    const double t = saturate((site.pitOuterHalfM - cheb) / span);
                    targetH -= site.pitDepthM * t;
                }
            }
            height = lerpd(targetH, height, fade);
            if (fade < siteKeep) {
                siteKeep = fade;
            }
        }
    }
}

#include "PlanetWildland.inl"

TerrainSample TerrainModel::sampleOlder(const Vec3d& unitDir, double minWavelengthM, const TerrainModel& graded, const Vec3d& gradeDir, bool drawn) const {
    const TerrainParams& p = Params;
    const double r = p.radiusM;
    const Land land = landAt(unitDir, minWavelengthM, drawn);

    TerrainSample s;
    s.landness = land.landness;
    s.mountain = land.mountain;
    double height = land.heightM;
    // (Only where the world has grown: at its first size the settlements stand on this very ground.)
    double quiet = 1.0;
    if (graded.Built && graded.Nature && graded.Nature->p.shores > 0.0 && p.living && std::fabs(height) < 5.6) {
        const double slope = ringSlope(unitDir, r, [&](const Vec3d& at) { return landAt(at, std::max(200.0, minWavelengthM)).heightM; });
        // (Before it falls away this land lies level within a hand's breadth of the sea for hundreds of metres: its shore is where it falls.)
        height += 0.10 * (1.0 - smoothstep(0.5, 3.0, std::fabs(height)));
        const double shelter = graded.shelterAt(gradeDir), marsh = (1.0 - smoothstep(0.02, 0.05, slope)) * smoothstep(-3.0, -1.5, height) * (1.0 - smoothstep(3.6, 5.6, height));
        if (shelter > 0.0 && marsh > 0.0) { height += marsh * strandAt(graded.Nature->p, graded.Nature->creeks.get(), gradeDir, height, height, shelter, minWavelengthM); }
        height = shoreForm(unitDir, height, slope, graded.Nature->p.shores * (1.0 - shelter), minWavelengthM, quiet);
    }
    double calm = 1.0; // 0 in a river channel, where fine bumps are smoothed away
    double bankFloor = kNoWaterM; // beside a river: the level the ground must stay above
    bool inRiverCorridor = false;

    if (Water.isBuilt()) {
        // Levelled-basin fill is C1-smooth everywhere and zero over open ocean; applying it
        // unconditionally (rather than behind a hard land.landness > 0.0 gate) prevents enclosed
        // inland basins whose fine coastline octaves dip landness to 0 from dropping vertically
        // by hundreds of metres along the landness == 0 contour.
        height += Water.fillAt(unitDir);
        const RiverSample river = Water.riverAt(unitDir);
        // The river network is planned on the broad shape of the land. Smoothly fade presence to
        // zero inside mountain belts, below sea level (ocean river mouths), or where uncut valleys
        // dip far below the coarse planned level (preventing elevated aqueducts or shore steps).
        const double aboveSea = smoothstep(-3.0, 1.0, height);
        const double valleyDrop = river.found ? (river.waterHeightM - height) : 0.0;
        const double presence = riverPresence(land.range) * aboveSea * (1.0 - smoothstep(14.0, 38.0, valleyDrop));
        inRiverCorridor = river.found && aboveSea > 0.0;
        if (river.found && presence > 0.0) {
            const double uncut = height;
            const double d = river.distanceM;
            // A coarse mesh cannot show a channel narrower than its own cells, and would draw the
            // river as a string of puddles. Seen from far off, then, the channel is widened to
            // what can be shown (within reason), as rivers are drawn wider than life on a map.
            const double widest = 9.0 * river.halfWidthM + 25.0;
            const double shown = 0.55 * minWavelengthM;
            const double baseHw = river.halfWidthM > shown ? river.halfWidthM : (shown < widest ? shown : widest);
            // Multi-scale organic width variation so rivers widen into natural pebble bars & pools
            // and narrow between bends instead of running as uniform straight canals.
            const double widthVar = 1.0 + 0.24 * gradientNoise3(unitDir * (r / 240.0), p.seed + 8710u) +
                                    0.12 * gradientNoise3(unitDir * (r / 75.0), p.seed + 8720u);
            const double minHw = baseHw * 0.82 > 1.5 ? baseHw * 0.82 : 1.5;
            const double maxHw = baseHw + 2.0;
            const double hw = clampd(baseHw * widthVar, minHw, maxHw);
            const double c = river.corridorM > hw * 2.0 ? river.corridorM : hw * 2.0;
            if (d <= hw) {
                // The channel: a shallow dish, deepest in the middle.
                const double across = d / hw;
                height = river.waterHeightM - river.depthM * (1.0 - across * across);
                calm = 0.0;
            } else {
                // Beside the river the land is cut down to a valley profile where it stood
                // higher: a soft organic bank, gently undulating flood plain, then rising valley walls.
                const double x = d - hw;
                // (The bank starts level with the water at the channel's edge, so there is no step.)
                const double lip = smoothstep(0.0, 8.5, x);
                const double bankNoise = 0.5 + 0.5 * gradientNoise3(unitDir * (r / 95.0), p.seed + 8730u);
                const double bankUndul =
                    (0.35 + 1.45 * bankNoise) * smoothstep(0.0, 18.0, x) * (1.0 - smoothstep(0.55 * c, c, d));
                const double valley = river.waterHeightM + 0.35 * lip + 0.015 * x + 0.00035 * x * x + bankUndul;
                const double cut = lerpd(height < valley ? height : valley, height, smoothstep(0.6 * c, c, d));
                // And held above the water where it stood lower, so the river keeps its banks.
                const double bank = river.waterHeightM + 0.25 * lip + 0.012 * x + 0.45 * bankUndul;
                const double held = cut > bank ? cut : bank;
                height = lerpd(held, cut, smoothstep(0.85 * c, c, d));
                calm = smoothstep(0.0, 28.0, x);
                // Keep the micro/detail bumps from dipping river banks under water out to where
                // s.waterHeightM drops underground (0.7*c..c), fading smoothly with zero vertical step.
                const double bankGuard = 1.0 - smoothstep(0.72 * c, 0.86 * c, d);
                if (bankGuard > 0.0) {
                    const double floorLip = smoothstep(0.0, 1.0, x);
                    const double targetFloor = river.waterHeightM + 0.08 * floorLip - 0.55 * (1.0 - floorLip);
                    bankFloor = lerpd(height - 4.0, targetFloor, bankGuard);
                }
            }
            // The river's level reaches across its whole corridor (under the banks), sinking
            // out of the way toward the edge.
            s.waterHeightM = river.waterHeightM - 8.0 * smoothstep(0.7 * c, c, d);
            s.riverDistanceM = d > hw ? d - hw : 0.0;
            if (presence < 1.0) {
                height = lerpd(uncut, height, presence);
                calm = lerpd(1.0, calm, presence);
                s.waterHeightM -= 60.0 * (1.0 - presence);
                bankFloor = kNoWaterM;
                if (s.waterHeightM < height - 3.0) {
                    // Well underground: as far as anything standing here can tell, no river.
                    s.waterHeightM = kNoWaterM;
                    s.riverDistanceM = TerrainSample().riverDistanceM;
                }
            }
        }
    }

    // Bumps of a few metres and less, everywhere — damped sharply inside Desert sand-dune ergs
    // so wind-sculpted dune faces stay silky smooth with zero rocky gravel bumps.
    double detailScale = 1.0;
    double microScale = 1.0;
    if (p.terrainKind == EPlanetTerrainKind::Desert && p.duneAmplitudeM > 0.0) {
        const double duneProv = desertDuneProvinceAt(p, unitDir, minWavelengthM);
        const double ergSmooth = smoothstep(0.30, 0.55, duneProv) *
                                 (1.0 - smoothstep(0.10, 0.34, land.mountain));
        detailScale = 1.0 - 0.98 * ergSmooth;
        microScale = 1.0 - 0.96 * ergSmooth;
    }
    const double fine = (0.35 + 0.65 * land.landness) * calm * quiet;
    height += p.detailAmplitudeM * detailScale * (0.6 + 0.8 * land.roughness + 2.0 * land.mountain) * fine *
              fbmOnSphere(unitDir, r, p.detailWavelengthM, 4, p.seed + 4000u, minWavelengthM);
    height += p.microAmplitudeM * microScale * (0.3 + 0.7 * calm) * quiet *
              fbmOnSphere(unitDir, r, p.microWavelengthM, 3, p.seed + 4500u, minWavelengthM);

    // The bumps must not dip a river bank under its own river: ground that would fall below
    // the water beside a channel is eased up onto a low, flat margin instead.
    if (bankFloor > kNoWaterM * 0.5 && height < bankFloor + 0.6) {
        height = bankFloor + 0.6 * smoothstep(-2.0, 0.6, height - bankFloor);
    }

    // A bare world's craters, and its ground lifted clear of the datum.
    if (p.craterDensity > 0.0) {
        height += craterField(p, unitDir, minWavelengthM);
    }
    height += p.baseLiftM;

    // Fine terrain can cut below a coarse spillway. Carry the bank up
    // to the lip of the basin, leaving the water plane perfectly level.
    // The submerged apron shelves gradually and the dry back slope blends
    // out before grading a settlement. The buried water table is separate.
    LakeSample lake;
    if (Water.isBuilt() && p.living && !inRiverCorridor && s.waterHeightM <= kNoWaterM * .5 &&
        (land.landness > 0. || height > 0.)) {
        lake = Water.lakeAt(unitDir);
        if (lake.levelM > 0.) {
            const double delta = lake.levelM - height;
            // Do not build a hanging basin over a deep ravine.
            lake.insideM = std::min(lake.insideM, (27.-delta)*13.);
            if (lake.insideM > -205. && lake.insideM < 260. && delta > -18.) {
                const double m = lake.insideM;
                const Vec3d pos = unitDir*r;
                const double ridge = gradientNoise3(pos*(1./152.),p.seed+15401u);
                const double bar = gradientNoise3(pos*(1./41.),p.seed+15402u);
                const double shingle = gradientNoise3(pos*(1./9.8),p.seed+15403u);
                const double rough = gradientNoise3(pos*(1./2.63),p.seed+15404u);
                const double grade = .069 + .042*ridge + .022*bar;
                const double slope = -std::max(m,-52.)*grade - .00064*std::max(m,0.)*std::max(m,0.);
                const double toe = std::max(-23.,slope+.83*bar+.26*shingle+.073*rough);
                const double floor = lake.levelM + toe;
                const double width = .86;
                const double blend = std::max(0.,width-std::abs(height-floor));
                const double supported = std::max(height,floor)+.25*blend*blend/width;
                const double weight = smoothstep(-205.,-66.,m)*(1.-smoothstep(212.,260.,m));
                height = lerpd(height,supported,weight);
            }
        }
    }

    // Ground made level for something built on it.
    double siteKeep = 1.0;
    bool inPit = false;
    graded.gradeSites(gradeDir, unitDir * r, height, siteKeep, inPit, s.bankShare);

    s.heightM = height;
    if (inPit) {
        // Active open-pit excavation mines are engineered dry quarries; prevent nearby river/lake
        // water sheets from flooding the stepped benches and bore chamber.
        s.waterHeightM = kNoWaterM;
        s.riverDistanceM = 1.0e6;
    }
    // Continue the plane below the beach for at least a few mesh
    // cells. A hidden edge may descend only on the dry side of the bank.
    if (!inPit && lake.levelM > 0.) {
        double water = lake.levelM;
        if (lake.insideM < -18.) {
            const double buried = std::min(height-5.,lake.groundWaterM > 0. ?
                lake.groundWaterM : lake.levelM-32.);
            water = lerpd(lake.levelM,buried,smoothstep(18.,76.,-lake.insideM));
            if (lake.insideM <= -76. && lake.groundWaterM <= 0.) water = kNoWaterM;
        }
        if (water > 0. && height - water < 45.) {
            s.waterHeightM = water;
            s.riverDistanceM = std::min(s.riverDistanceM,std::max(0.,height-water)*14.);
        }
    }
    if (!inPit && height < 0.0 && s.waterHeightM < 0.0 && p.living) {
        s.waterHeightM = 0.0; // the sea
    }

    // Carry Lidar erosion masks into TerrainSample with smooth 0.0 fade inside riverbeds
    // (riverDistanceM / calm), open ocean / submerged lakes, and settlement footprints (siteAt).
    if (land.stampWeight > 0.0f) {
        double maskKeep = calm * siteKeep;
        if (s.riverDistanceM < 32.0) {
            maskKeep *= smoothstep(0.0, 32.0, s.riverDistanceM);
        }
        if (p.living) {
            const double aboveWater = s.waterHeightM > kNoWaterM * 0.5 ? (height - s.waterHeightM) : height;
            maskKeep *= smoothstep(0.0, 3.0, aboveWater);
        }
        const float fk = static_cast<float>(saturate(maskKeep));
        s.flowMask = land.flowMask * fk;
        s.talusMask = land.talusMask * fk;
        s.wearMask = land.wearMask * fk;
        s.strataMask = land.strataMask * fk;
        s.stampWeight = land.stampWeight * fk;
    }
    return s;
}

const TerrainModel::Site& TerrainModel::addSite(const Vec3d& unitDir, double radiusM, double blendM,
                                                double pitOuterHalfM, double pitInnerHalfM, double pitDepthM) {
    Site site;
    site.dir = normalized(unitDir);
    const Vec3d pole = std::abs(site.dir.z) < 0.999 ? Vec3d{0.0, 0.0, 1.0} : Vec3d{1.0, 0.0, 0.0};
    site.east = normalized(cross(pole, site.dir));
    site.north = cross(site.dir, site.east);
    site.radiusM = radiusM;
    site.blendM = blendM;
    site.heightM = heightAt(site.dir);
    site.pitOuterHalfM = pitOuterHalfM;
    site.pitInnerHalfM = pitInnerHalfM;
    site.pitDepthM = pitDepthM;
    site.gradeMode = ESiteGradeMode::LegacyFlatDisc;
    Sites.push_back(site);
    return Sites.back();
}

const TerrainModel::Site& TerrainModel::addMicroGradedSite(const Vec3d& unitDir, const Vec3d& unitNorth,
                                                           double outerBoundRadiusM,
                                                           const std::vector<SitePadPatch>& patches) {
    Site site;
    site.dir = normalized(unitDir);
    const Vec3d nProj = unitNorth - site.dir * dot(unitNorth, site.dir);
    if (length(nProj) < 1.0e-6) {
        const Vec3d pole = std::abs(site.dir.z) < 0.999 ? Vec3d{0.0, 0.0, 1.0} : Vec3d{1.0, 0.0, 0.0};
        site.east = normalized(cross(pole, site.dir));
        site.north = cross(site.dir, site.east);
    } else {
        site.north = normalized(nProj);
        site.east = normalized(cross(site.north, site.dir));
    }
    site.gradeMode = ESiteGradeMode::PerFootprintMicroGrade;
    site.padPatches = patches;

    double maxBlendM = 12.0;
    double maxPatchReachM = outerBoundRadiusM > 1.0 ? outerBoundRadiusM : 1.0;
    for (const SitePadPatch& patch : patches) {
        if (patch.blendM > maxBlendM) {
            maxBlendM = patch.blendM;
        }
        const double centerDist = std::sqrt(patch.centerEastM * patch.centerEastM + patch.centerNorthM * patch.centerNorthM);
        const double cornerDist = std::sqrt(patch.halfX * patch.halfX + patch.halfY * patch.halfY);
        const double reach = centerDist + cornerDist + 6.0;
        if (reach > maxPatchReachM) {
            maxPatchReachM = reach;
        }
    }
    site.radiusM = maxPatchReachM;
    site.blendM = maxBlendM;
    site.heightM = heightAt(site.dir);
    Sites.push_back(std::move(site));
    return Sites.back();
}

bool TerrainModel::sampleTerraceFieldAt(const SiteTerraceField& field, double eastM, double northM,
                                        double& outHeightM, double& outMaskWeight) {
    outHeightM = 0.0;
    outMaskWeight = 0.0;
    if (field.gridW < 2 || field.gridH < 2 || field.gridResM <= 1.0e-3) {
        return false;
    }
    const size_t totalCells = static_cast<size_t>(field.gridW) * static_cast<size_t>(field.gridH);
    if (field.heightsM.size() < totalCells) {
        return false;
    }

    const double maxEastM = field.originEastM + static_cast<double>(field.gridW - 1) * field.gridResM;
    const double maxNorthM = field.originNorthM + static_cast<double>(field.gridH - 1) * field.gridResM;
    const double effBlend = std::max(10.0, field.blendM);

    const double dxOut = (eastM < field.originEastM) ? (field.originEastM - eastM)
                       : ((eastM > maxEastM) ? (eastM - maxEastM) : 0.0);
    const double dyOut = (northM < field.originNorthM) ? (field.originNorthM - northM)
                       : ((northM > maxNorthM) ? (northM - maxNorthM) : 0.0);
    const double boxDist = std::sqrt(dxOut * dxOut + dyOut * dyOut);
    if (boxDist >= effBlend) {
        return false;
    }

    const double u = clampd((eastM - field.originEastM) / field.gridResM, 0.0, static_cast<double>(field.gridW - 1));
    const double v = clampd((northM - field.originNorthM) / field.gridResM, 0.0, static_cast<double>(field.gridH - 1));
    const int32_t ix0 = std::min(static_cast<int32_t>(u), field.gridW - 2);
    const int32_t iy0 = std::min(static_cast<int32_t>(v), field.gridH - 2);
    const double fx = u - static_cast<double>(ix0);
    const double fy = v - static_cast<double>(iy0);

    const size_t row0 = static_cast<size_t>(iy0) * static_cast<size_t>(field.gridW);
    const size_t row1 = static_cast<size_t>(iy0 + 1) * static_cast<size_t>(field.gridW);
    const double h00 = static_cast<double>(field.heightsM[row0 + static_cast<size_t>(ix0)]);
    const double h10 = static_cast<double>(field.heightsM[row0 + static_cast<size_t>(ix0 + 1)]);
    const double h01 = static_cast<double>(field.heightsM[row1 + static_cast<size_t>(ix0)]);
    const double h11 = static_cast<double>(field.heightsM[row1 + static_cast<size_t>(ix0 + 1)]);
    outHeightM = lerpd(lerpd(h00, h10, fx), lerpd(h01, h11, fx), fy);

    double cellMask = 1.0;
    if (field.weights.size() >= totalCells) {
        const double w00 = static_cast<double>(field.weights[row0 + static_cast<size_t>(ix0)]) / 255.0;
        const double w10 = static_cast<double>(field.weights[row0 + static_cast<size_t>(ix0 + 1)]) / 255.0;
        const double w01 = static_cast<double>(field.weights[row1 + static_cast<size_t>(ix0)]) / 255.0;
        const double w11 = static_cast<double>(field.weights[row1 + static_cast<size_t>(ix0 + 1)]) / 255.0;
        cellMask = lerpd(lerpd(w00, w10, fx), lerpd(w01, w11, fx), fy);
    }
    const double boxW = 1.0 - smoothstep(0.0, effBlend, boxDist);
    outMaskWeight = saturate(cellMask * boxW);
    return true;
}

const TerrainModel::Site& TerrainModel::addTerracedCitySite(const Vec3d& unitDir, const Vec3d& unitNorth,
                                                            const SiteTerraceField& field,
                                                            const std::vector<SitePadPatch>& padPatches) {
    const Vec3d dirNorm = normalized(unitDir);
    Vec3d eastAxis;
    Vec3d northAxis;
    const Vec3d nProj = unitNorth - dirNorm * dot(unitNorth, dirNorm);
    if (length(nProj) < 1.0e-6) {
        const Vec3d pole = std::abs(dirNorm.z) < 0.999 ? Vec3d{0.0, 0.0, 1.0} : Vec3d{1.0, 0.0, 0.0};
        eastAxis = normalized(cross(pole, dirNorm));
        northAxis = cross(dirNorm, eastAxis);
    } else {
        northAxis = normalized(nProj);
        eastAxis = normalized(cross(northAxis, dirNorm));
    }

    const double maxEastM = field.originEastM + static_cast<double>(std::max(1, field.gridW - 1)) * std::max(0.1, field.gridResM);
    const double maxNorthM = field.originNorthM + static_cast<double>(std::max(1, field.gridH - 1)) * std::max(0.1, field.gridResM);
    const double farE = std::max(std::abs(field.originEastM), std::abs(maxEastM));
    const double farN = std::max(std::abs(field.originNorthM), std::abs(maxNorthM));
    double maxCornerR = std::sqrt(farE * farE + farN * farN);
    double maxBlendM = std::max(10.0, field.blendM);
    for (const SitePadPatch& patch : padPatches) {
        if (patch.blendM > maxBlendM) {
            maxBlendM = patch.blendM;
        }
        const double centerDist = std::sqrt(patch.centerEastM * patch.centerEastM + patch.centerNorthM * patch.centerNorthM);
        const double cornerDist = std::sqrt(patch.halfX * patch.halfX + patch.halfY * patch.halfY);
        const double reach = centerDist + cornerDist + 6.0;
        if (reach > maxCornerR) {
            maxCornerR = reach;
        }
    }

    const double siteRadiusM = field.innerRadiusM > 1.0 ? field.innerRadiusM : maxCornerR;
    const double siteMaxReachM = std::max(std::max(siteRadiusM, maxCornerR) + maxBlendM * 1.25,
                                         field.yards ? field.yards->reach()+1. : 0.);

    // Upgrade any co-located LegacyFlatDisc / earlier site in-place, preserving its anchor heightM
    // so an already-spawned city actor stays 100% locked to its datum while replacing the flat pancake!
    for (Site& existing : Sites) {
        if (length(existing.dir - dirNorm) * Params.radiusM < 120.0) {
            existing.dir = dirNorm;
            existing.east = eastAxis;
            existing.north = northAxis;
            existing.radiusM = siteRadiusM;
            existing.blendM = maxBlendM;
            existing.gradeMode = ESiteGradeMode::TerracedCityField;
            existing.terraceField = field;
            existing.padPatches = padPatches;
            existing.terraceMaxReachM = siteMaxReachM;
            markSteepShores();
            return existing;
        }
    }

    Site site;
    site.dir = dirNorm;
    site.east = eastAxis;
    site.north = northAxis;
    site.radiusM = siteRadiusM;
    site.blendM = maxBlendM;
    site.heightM = heightAt(site.dir);
    site.gradeMode = ESiteGradeMode::TerracedCityField;
    site.terraceField = field;
    site.padPatches = padPatches;
    site.terraceMaxReachM = siteMaxReachM;
    Sites.push_back(std::move(site));
    markSteepShores();
    return Sites.back();
}

void TerrainModel::markSteepShores() {
    Quays.nodes.clear();
    // (Down to nodes of 300 to 600 m: finer ones the usual rule asks for by itself.)
    int deepest = 0;
    while (deepest < 20 && nodeEdgeLengthM(NodeId{0, static_cast<uint8_t>(deepest + 1), 0, 0}, Params.radiusM) > 300.0) { ++deepest; }
    for (const Site& site : Sites) {
        const SiteTerraceField& f = site.terraceField;
        if (site.gradeMode != ESiteGradeMode::TerracedCityField || f.gridW < 2 || f.gridH < 2) { continue; }
        const double plate = Params.radiusM + site.heightM;
        for (int j = 0; j + 1 < f.gridH; ++j) {
            for (int i = 0; i + 1 < f.gridW; ++i) {
                const auto at = [&](int a, int b) { return static_cast<size_t>(j + b) * static_cast<size_t>(f.gridW) + static_cast<size_t>(i + a); };
                if (f.weights.size() == f.heightsM.size() && f.weights[at(0, 0)] < 128) { continue; }
                const double e = f.originEastM + (i + 0.5) * f.gridResM, n = f.originNorthM + (j + 0.5) * f.gridResM;
                double low = 1.e9, high = -1.e9;
                for (const size_t k : {at(0, 0), at(1, 0), at(0, 1), at(1, 1)}) { low = std::min(low, static_cast<double>(f.heightsM[k])); high = std::max(high, static_cast<double>(f.heightsM[k])); }
                const double sea = site.heightM - f.datumZM + (e * e + n * n) / (2.0 * plate); // (what the plate's own height adds: gradeSites)
                if (high - low < 0.13 * f.gridResM || low + sea > 2.0 || high + sea < -12.0) { continue; }
                NodeId node = nodeContaining(normalized(site.dir * plate + site.east * e + site.north * n), deepest);
                for (;; --node.level, node.x >>= 1, node.y >>= 1) { Quays.nodes.push_back(packNodeId(node)); if (node.level == 0) { break; } }
            }
        }
    }
    std::sort(Quays.nodes.begin(), Quays.nodes.end());
    Quays.nodes.erase(std::unique(Quays.nodes.begin(), Quays.nodes.end()), Quays.nodes.end());
}

double TerrainModel::siteAt(const Vec3d& unitDir) const {
    double most = 0.0;
    const double r = Params.radiusM;
    for (const Site& site : Sites) {
        const double d = length(unitDir - site.dir) * r;
        if (site.gradeMode == ESiteGradeMode::TerracedCityField && !site.terraceField.weights.empty()) {
            const double maxReach = site.terraceMaxReachM > 0.0 ? site.terraceMaxReachM : (site.radiusM + site.blendM * 1.20);
            if (d < maxReach) {
                const double R0 = std::max(1.0, r + site.heightM);
                const double e = dot(unitDir, site.east) * R0;
                const double n = dot(unitDir, site.north) * R0;
                double gridH = 0.0;
                double maskW = 0.0;
                if (site.terraceField.yards) {
                    most = std::max(most,site.terraceField.yards->sample(e,n).share);
                }
                if (sampleTerraceFieldAt(site.terraceField, e, n, gridH, maskW) && maskW > most) {
                    most = maskW;
                }
            }
            continue;
        }
        if (d < site.radiusM + site.blendM) {
            const double share = 1.0 - smoothstep(site.radiusM, site.radiusM + site.blendM * 0.4, d);
            most = share > most ? share : most;
        }
    }
    return most;
}

double TerrainModel::siteBlendAt(const Vec3d& unitDir) const {
    double most = 0.0;
    const double r = Params.radiusM;
    for (const Site& site : Sites) {
        const double d = length(unitDir - site.dir) * r;
        if (site.gradeMode == ESiteGradeMode::TerracedCityField) {
            const double maxReach = site.terraceMaxReachM > 0.0 ? site.terraceMaxReachM : (site.radiusM + site.blendM * 1.20);
            if (d < maxReach) {
                const double R0 = std::max(1.0, r + site.heightM);
                const double e = dot(unitDir, site.east) * R0;
                const double n = dot(unitDir, site.north) * R0;
                double gridH = 0.0;
                double maskW = 0.0;
                if (site.terraceField.yards) {
                    most = std::max(most,site.terraceField.yards->sample(e,n).share);
                }
                if (sampleTerraceFieldAt(site.terraceField, e, n, gridH, maskW)) {
                    double share = maskW;
                    if (site.terraceField.weights.empty() && site.terraceField.innerRadiusM > 1.0 && d > site.terraceField.innerRadiusM) {
                        share *= 1.0 - smoothstep(site.terraceField.innerRadiusM,
                                                  site.terraceField.innerRadiusM + std::max(10.0, site.terraceField.blendM), d);
                    }
                    if (share > most) {
                        most = share;
                    }
                }
            }
            continue;
        }
        if (site.gradeMode == ESiteGradeMode::PerFootprintMicroGrade) {
            if (d < site.radiusM + site.blendM * 1.20) {
                const double R0 = std::max(1.0, r + site.heightM);
                const double e = dot(unitDir, site.east) * R0;
                const double n = dot(unitDir, site.north) * R0;
                for (const SitePadPatch& patch : site.padPatches) {
                    const double dx = e - patch.centerEastM;
                    const double dy = n - patch.centerNorthM;
                    const double effBlend = std::max(0.5, patch.blendM);
                    const double patchReach = std::sqrt(patch.halfX * patch.halfX + patch.halfY * patch.halfY) + effBlend + 1.0;
                    if (dx * dx + dy * dy > patchReach * patchReach) {
                        continue;
                    }
                    const double lx = dx * patch.cosYaw + dy * patch.sinYaw;
                    const double ly = -dx * patch.sinYaw + dy * patch.cosYaw;
                    const double qx = std::abs(lx) - patch.halfX;
                    const double qy = std::abs(ly) - patch.halfY;
                    const double ox = qx > 0.0 ? qx : 0.0;
                    const double oy = qy > 0.0 ? qy : 0.0;
                    const double sd = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0);
                    if (sd < effBlend) {
                        const double share = 1.0 - smoothstep(0.0, effBlend, sd);
                        if (share > most) {
                            most = share;
                        }
                    }
                }
            }
            continue;
        }
        if (d < site.radiusM + site.blendM * 1.05) {
            const double share = 1.0 - smoothstep(site.radiusM * 0.80, site.radiusM + site.blendM * 0.95, d);
            most = share > most ? share : most;
        }
    }
    return most;
}

double TerrainModel::organicSiteAt(const Vec3d& unitDir, double innerFrac, double outerFrac) const {
    double most = 0.0;
    const double r = Params.radiusM;
    const uint32_t seed = Params.seed + 9871u;
    Vec3d then;
    const Vec3d groundM = chartAt(unitDir, then) > 0.5 ? then * Built->land->radiusM() : unitDir * r;
    for (const Site& site : Sites) {
        const double d = length(unitDir - site.dir) * r;
        const double maxReach = site.radiusM * (outerFrac + 0.48) + site.blendM * 0.55;
        if (d < maxReach) {
            // Directional + multi-octave spherical lobe warp (±36% radius variation) completely breaks up
            // circular clearing halos while leaving the inner compound core cleanly graded.
            const Vec3d delta = (unitDir - site.dir) * r;
            const double ang = std::atan2(dot(delta, site.north), dot(delta, site.east));
            const double dirLobe = 0.50 * std::sin(ang * 3.0 + static_cast<double>(seed & 31u)) +
                                   0.30 * std::cos(ang * 5.0 - static_cast<double>((seed >> 5) & 31u)) +
                                   0.20 * std::sin(ang * 7.0 + 1.3);
            const double spatial = 0.60 * gradientNoise3(groundM * (1.0 / 84.0), seed) +
                                   0.40 * gradientNoise3(groundM * (1.0 / 28.0), seed + 19u);
            const double warp = 1.0 + 0.22 * dirLobe + 0.24 * spatial;
            const double rIn = site.radiusM * innerFrac * clampd(warp, 0.58, 1.32);
            const double rOut = site.radiusM * outerFrac * clampd(warp, 0.62, 1.38) + site.blendM * 0.30;
            const double share = 1.0 - smoothstep(rIn, rOut, d);
            if (share > most) {
                most = share;
            }
        }
    }
    return most;
}

double TerrainModel::heightAt(const Vec3d& unitDir, double minWavelengthM) const {
    return sampleAt(unitDir, minWavelengthM).heightM;
}

Vec3d TerrainModel::surfacePoint(const Vec3d& unitDir, double minWavelengthM) const {
    return unitDir * (Params.radiusM + heightAt(unitDir, minWavelengthM));
}

double TerrainModel::slopeDegAt(const Vec3d& unitDir, double stepM) const {
    // Two tangent directions at unitDir.
    const Vec3d helper = std::fabs(unitDir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d t1 = normalized(cross(helper, unitDir));
    const Vec3d t2 = cross(unitDir, t1);

    const double angle = stepM / Params.radiusM;
    const double h0 = heightAt(unitDir);
    const double h1 = heightAt(normalized(unitDir + t1 * angle));
    const double h2 = heightAt(normalized(unitDir + t2 * angle));
    const double dx = (h1 - h0) / stepM;
    const double dy = (h2 - h0) / stepM;
    return std::atan(std::sqrt(dx * dx + dy * dy)) * (180.0 / kPi);
}

double TerrainModel::temperatureAt(const Vec3d& unitDir, double heightM) const {
    const TerrainParams& p = Params;
    double t = lerpd(p.equatorTempC, p.poleTempC, std::pow(std::fabs(unitDir.z), 2.2));
    t -= p.lapseRateCPerKm * (heightM > 0.0 ? heightM : 0.0) / 1000.0;
    t += 3.0 * fbmOnSphere(unitDir, p.radiusM, p.radiusM * 0.4, 2, p.seed + 5000u, 0.0);
    Vec3d then;
    if (const double share = chartAt(unitDir, then); share > 0.0) { t = lerpd(t, Built->land->temperatureAt(then, heightM), share); }
    // Snow lines and tree lines never follow a parallel: mild coasts and cold interiors first, then warm valleys and cold corners.
    if (const double wild = wildAt(unitDir); wild > 0.0) {
        t += wild * (13.0 * fbmOnSphere(unitDir, p.radiusM, p.radiusM * 0.75, 2, p.seed + 5101u, 0.0) + 6.0 * fbmOnSphere(unitDir, p.radiusM, 70000.0, 3, p.seed + 5100u, 0.0));
    }
    return t;
}

Climate TerrainModel::climateAt(const Vec3d& unitDir, double heightM) const {
    const TerrainParams& p = Params;
    Climate c;
    c.temperatureC = temperatureAt(unitDir, heightM);
    const double wild = wildAt(unitDir);
    if (wild >= 1.0) { c.moisture = saturate(natureAt(unitDir).rain + p.moistureBias); return c; }
    c.moisture = saturate(0.55 + p.moistureBias + 1.0 * fbmOnSphere(unitDir, p.radiusM, p.radiusM * 0.45, 4, p.seed + 6000u, 0.0));
    Vec3d then;
    if (const double share = chartAt(unitDir, then); share > 0.0) { c.moisture = lerpd(c.moisture, Built->land->climateAt(then, heightM).moisture, share); }
    if (wild > 0.0) {
        c.moisture = lerpd(c.moisture, saturate(natureAt(unitDir).rain + p.moistureBias), wild);
    }
    return c;
}

double TerrainModel::coastalCliffMaskAt(const Vec3d& unitDir, double mountainHint) const {
    Vec3d then;
    const double share = chartAt(unitDir, then);
    const double here = share < 1.0 ? coastalCliffMask(Params, unitDir, mountainHint, 0.0) : 0.0;
    return share > 0.0 ? lerpd(here, coastalCliffMask(Built->land->params(), then, mountainHint, 0.0), share) : here;
}

double TerrainModel::duneProvinceAt(const Vec3d& unitDir) const {
    const double wild = wildAt(unitDir);
    const double sand = wild > 0.0 ? smoothstep(1.5, 16.0, natureAt(unitDir).sandM) : 0.0;
    if (wild >= 1.0) { return sand; }
    Vec3d then;
    const double share = chartAt(unitDir, then);
    double older = share < 1.0 ? desertDuneProvinceAt(Params, unitDir, 0.0) : 0.0;
    if (share > 0.0) { older = lerpd(older, desertDuneProvinceAt(Built->land->params(), then, 0.0), share); }
    return lerpd(older, sand, wild);
}

BiomeSample TerrainModel::biomeAt(const Vec3d& unitDir, double heightM, double slopeDeg, double mountainHint) const {
    return biomeAt(unitDir, heightM, slopeDeg, mountainHint, climateAt(unitDir, heightM));
}

BiomeSample TerrainModel::biomeAt(const Vec3d& unitDir, double heightM, double slopeDeg, double mountainHint,
                                  const Climate& climate) const {
    BiomeSample b;
    const TerrainParams& p = Params;
    const double r = p.radiusM;

    if (!p.living) {
        if (p.terrainKind == EPlanetTerrainKind::Volcanic) {
            b.primary = EPlanetBiome::VolcanicBasalt;
        } else if (p.terrainKind == EPlanetTerrainKind::IceMoon) {
            b.primary = EPlanetBiome::GlacialIce;
        } else {
            b.primary = EPlanetBiome::RockyHighland;
        }
        b.highlandRock = smoothstep(8.0, 26.0, slopeDeg);
        b.aridity = 1.0;
        return b;
    }

    if (heightM <= 0.0) {
        b.primary = EPlanetBiome::Ocean;
        return b;
    }

    if (p.terrainKind == EPlanetTerrainKind::Desert) {
        const double duneProv = duneProvinceAt(unitDir);
        const double mtn = mountainHint > 0.0 ? mountainHint : 0.0;
        const double ergSand = duneProv * (1.0 - smoothstep(0.14, 0.36, mtn));
        const double ergMask = smoothstep(0.35, 0.55, ergSand);
        const double rockStart = lerpd(14.0, 38.0, ergSand);
        const double rockEnd = lerpd(28.0, 50.0, ergSand);
        const double mesa = smoothstep(rockStart, rockEnd, slopeDeg) * (1.0 - ergMask);
        b.primary = mesa > 0.45 ? EPlanetBiome::DesertMesa : EPlanetBiome::DesertDunes;
        b.highlandRock = mesa;
        b.aridity = 1.0;
        return b;
    }

    if (p.terrainKind == EPlanetTerrainKind::Toxic) {
        b.primary = EPlanetBiome::ToxicFlats;
        b.highlandRock = smoothstep(13.0, 28.0, slopeDeg);
        b.aridity = 0.9;
        return b;
    }

    // Coherent multi-scale regional biome provinces:
    //   macro (18..36 km): separates sweeping open grassland valley provinces from forest provinces
    //   meso  (4..8 km):   organic valley meadows, foothill woodland belts, and upland steppes
    //   edge  (~820 m):    natural organic treeline contour
    const double elevScale = clampd(r / 300000.0, 0.42, 1.0);
    const double macroWl = r * 0.24 < 34000.0 ? r * 0.24 : 34000.0;
    const double mesoWl = r * 0.075 < 6800.0 ? r * 0.075 : 6800.0;
    Vec3d then;
    const double older = chartAt(unitDir, then);
    const double macroProvince = chartNoise(unitDir, then, older, macroWl, p.seed + 8100u);
    const double mesoPatch = chartNoise(unitDir, then, older, mesoWl, p.seed + 8110u);
    const double edgePatch = chartNoise(unitDir, then, older, 820.0, p.seed + 8120u);

    // Mountain / rocky massif prominence works even when callers (like chunk vertex shading)
    // do not pass sample.mountain, by combining the hint with elevation & slope signals.
    const double elevMassif = smoothstep(260.0 * elevScale, 920.0 * elevScale, heightM);
    const double massifHint = mountainHint > 0.0 ? mountainHint : 0.0;
    const double massif = massifHint > elevMassif ? massifHint : lerpd(elevMassif, massifHint, 0.25);
    const double steepRock = smoothstep(18.0 - 4.0 * massif, 32.0 - 4.0 * massif, slopeDeg);
    b.highlandRock = saturate(massif * 0.65 + steepRock * 0.85);
    b.coastalCliff = coastalCliffMaskAt(unitDir, massif);

    // Open valley floors favor sweeping meadows; moist foothills & valley flanks favor cohesive woods.
    const double valleyFloor = (1.0 - smoothstep(5.5, 14.5, slopeDeg)) *
                               (1.0 - smoothstep(280.0 * elevScale, 760.0 * elevScale, heightM));
    const double foothillBelt = smoothstep(5.0, 12.5, slopeDeg) * (1.0 - smoothstep(22.0, 32.0, slopeDeg)) *
                                smoothstep(70.0 * elevScale, 240.0 * elevScale, heightM) *
                                (1.0 - smoothstep(650.0 * elevScale, 1150.0 * elevScale, heightM));
    const double alpineBoost = p.terrainKind == EPlanetTerrainKind::Alpine ? 0.14 : 0.0;
    double forestAxis = 0.56 * macroProvince + 0.34 * mesoPatch + 0.14 * edgePatch +
                        0.22 * foothillBelt - 0.08 * valleyFloor +
                        0.48 * (climate.moisture - 0.50) + alpineBoost;
    if (const double wild = wildAt(unitDir); wild > 0.0) {
        // In the baked country rain decides where woods stand, and chance only how they are frayed.
        const double byRain = 0.16 * macroProvince + 0.24 * mesoPatch + 0.20 * edgePatch + 0.16 * foothillBelt - 0.05 * valleyFloor +
                              2.1 * (climate.moisture - 0.47) + alpineBoost;
        forestAxis = lerpd(forestAxis, byRain, wild);
    }
    b.woodland = smoothstep(-0.14, 0.24, forestAxis);
    b.meadow = 1.0 - b.woodland;

    // Upland steppes / dry badlands in arid provinces and at subalpine cliff bases.
    const double dryProvince = smoothstep(0.10, 0.55, -macroProvince - 0.35 * mesoPatch);
    const double climateDry = 1.0 - smoothstep(0.18, 0.58, climate.moisture);
    const double subalpineDry = (1.0 - smoothstep(0.0, 7.5, climate.temperatureC)) * 0.65;
    const double cliffBaseDry = smoothstep(14.0, 26.0, slopeDeg) * 0.45 * b.highlandRock;
    b.aridity = saturate(climateDry * 0.85 + dryProvince * 0.38 * (1.0 - climate.moisture * 0.6) +
                         subalpineDry + cliffBaseDry);

    // Primary biome classification.
    if (climate.temperatureC < -2.5 && slopeDeg < 50.0) {
        b.primary = EPlanetBiome::SnowPeak;
    } else if (heightM < 12.0) {
        b.primary = (slopeDeg > 17.0 || b.coastalCliff > 0.6) ? EPlanetBiome::CoastalCliff : EPlanetBiome::CoastalBeach;
    } else if (slopeDeg > 28.0 || (b.highlandRock > 0.68 && slopeDeg > 18.0)) {
        b.primary = EPlanetBiome::RockyHighland;
    } else if (climate.temperatureC < 3.5) {
        b.primary = EPlanetBiome::AlpineTundra;
    } else if (b.woodland >= 0.45 && climate.moisture >= 0.22 && slopeDeg < 28.0) {
        b.primary = climate.temperatureC < 10.0 ? EPlanetBiome::BorealForest : EPlanetBiome::TemperateForest;
    } else if (b.aridity > 0.58) {
        b.primary = EPlanetBiome::SavannaSteppe;
    } else {
        b.primary = EPlanetBiome::GrasslandValley;
    }
    return b;
}

} // namespace planet
