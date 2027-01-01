#include "PlanetPreview.h"

#include "PlanetNoise.h"

namespace planet {

namespace {

Vec3d mixPreviewColor(const Vec3d& a, const Vec3d& b, double t) {
    return a + (b - a) * saturate(t);
}

} // namespace

Vec3d previewSurfaceColor(const TerrainModel& terrain, const Vec3d& unitDir, double heightM, double slopeDeg) {
    const Vec3d deepWater(0.03, 0.10, 0.24);
    const Vec3d shallowWater(0.10, 0.38, 0.45);
    if (heightM <= 0.0) {
        return mixPreviewColor(shallowWater, deepWater, smoothstep(0.0, 120.0, -heightM));
    }

    const Climate climate = terrain.climateAt(unitDir, heightM);
    const BiomeSample biome = terrain.biomeAt(unitDir, heightM, slopeDeg);
    const Vec3d sand(0.72, 0.66, 0.48);
    const Vec3d dryGrass(0.50, 0.47, 0.26);
    const Vec3d lushGrass(0.17, 0.36, 0.11);
    const Vec3d forestGreen(0.10, 0.24, 0.09);
    const EPlanetTerrainKind kind = terrain.params().terrainKind;
    const Vec3d tundra = (kind == EPlanetTerrainKind::Alpine) ? Vec3d(0.32, 0.36, 0.38) : Vec3d(0.42, 0.40, 0.30);
    const Vec3d rock(0.36, 0.34, 0.32);
    const Vec3d snow(0.90, 0.92, 0.95);

    const double previewAridity = (kind == EPlanetTerrainKind::Alpine) ? biome.aridity * 0.25 : biome.aridity;
    Vec3d c = mixPreviewColor(lushGrass, dryGrass, previewAridity);
    c = mixPreviewColor(c, forestGreen, biome.woodland * smoothstep(0.22, 0.55, climate.moisture) * 0.65);
    c = mixPreviewColor(tundra, c, smoothstep(0.0, 6.0, climate.temperatureC));
    const double previewBeachTop = (kind == EPlanetTerrainKind::Alpine) ? 6.5 : 8.0;
    const double beachFactor =
        (kind == EPlanetTerrainKind::Alpine && heightM > 18.0)
            ? 0.0
            : (1.0 - smoothstep(1.0, previewBeachTop, heightM)) * (1.0 - smoothstep(10.0, 17.0, slopeDeg)) *
                  (1.0 - 0.8 * biome.coastalCliff);
    c = mixPreviewColor(c, sand, beachFactor);
    const double rockBlend = smoothstep(22.0 - 4.0 * biome.highlandRock, 36.0 - 5.0 * biome.highlandRock, slopeDeg);
    c = mixPreviewColor(c, rock, rockBlend);
    const double snowCover = snowCoverAt(terrain, unitDir, heightM, slopeDeg, climate);
    return mixPreviewColor(c, snow, snowCover);
}

static GroundMix groundMix(const TerrainModel& terrain, const Vec3d& unitDir,
                           const TerrainSample& sample, double slopeDeg, bool detailOnly, double shade = 0.0, double fineM = 0.0, bool forestOnly = false) {
    GroundMix mix;
    const EPlanetTerrainKind kind = terrain.params().terrainKind;
    if (!terrain.params().living) {
        // A bare world: dust on the level, broken stone on anything steep (crater walls, rims), nothing else.
        const double radius = terrain.radiusM();
        const uint32_t seed = terrain.params().seed;
        if (kind == EPlanetTerrainKind::Volcanic) {
            mix.rock = 0.35 + 0.65 * smoothstep(8.0, 28.0, slopeDeg);
            mix.sand = 1.0 - mix.rock;
            const double broad = gradientNoise3(unitDir * (radius / 18000.0), seed + 911u);
            const double tongues = gradientNoise3(unitDir * (radius / 3400.0), seed + 912u);
            // Low volcanic basins/fissures read darker (basalt flows & cooling crust).
            const double lowBasin = 1.0 - smoothstep(750.0, 1400.0, sample.heightM);
            mix.dryness = clampd(0.45 + 0.55 * broad + 0.25 * tongues + 0.35 * lowBasin, 0.0, 1.0);
            return mix;
        }
        if (kind == EPlanetTerrainKind::IceMoon) {
            // Sharp fracture ridges show crisp exposed ice rock; plains are frosted regolith.
            mix.rock = 0.18 + 0.82 * smoothstep(7.0, 24.0, slopeDeg);
            mix.sand = 1.0 - mix.rock;
            const double broad = gradientNoise3(unitDir * (radius / 20000.0), seed + 911u);
            const double veins = std::fabs(gradientNoise3(unitDir * (radius / 4800.0), seed + 913u));
            const double fractureBand = 1.0 - smoothstep(0.0, 0.14, veins);
            mix.dryness = clampd(0.35 + 0.45 * broad + 0.45 * fractureBand, 0.0, 1.0);
            return mix;
        }
        mix.rock = 0.2 + 0.8 * smoothstep(10.0, 32.0, slopeDeg);
        mix.sand = 1.0 - mix.rock;
        // (With no climate to speak of, the number that says how dry a living world's ground is says here how
        // dark this ground is: broad sheets of darker country, old lava, tens of kilometres across with
        // smaller tongues at their edges. What draws the ground decides how dark that is for the world.)
        const double broad = gradientNoise3(unitDir * (radius / 26000.0), seed + 911u);
        const double tongues = gradientNoise3(unitDir * (radius / 5200.0), seed + 912u);
        mix.dryness = clampd(0.5 + 0.62 * broad + 0.22 * tongues, 0.0, 1.0);
        return mix;
    }
    const double heightM = sample.heightM;
    const double above = heightAboveWaterM(sample);
    const bool freshWater = sample.waterHeightM > 0.0;
    if (above <= 0.0) {
        // Under water: sand under the sea; stones and silt in a river (on Alpine inland
        // waterways above 18 m, pure cold river rock & dark silt with zero warm beach sand).
        if (freshWater) {
            if (kind == EPlanetTerrainKind::Alpine && heightM > 18.0) {
                mix.rock = 0.72;
                mix.forestFloor = 0.28;
                mix.sand = 0.0;
            } else {
                mix.rock = 0.55;
                mix.forestFloor = 0.3;
                mix.sand = 0.15;
            }
        } else {
            mix.sand = 1.0;
        }
        return mix;
    }

    if (kind == EPlanetTerrainKind::Desert) {
        const Climate climate = terrain.climateAt(unitDir, heightM);
        const double duneProv = terrain.duneProvinceAt(unitDir);
        const double ergSand = duneProv * (1.0 - smoothstep(0.14, 0.36, sample.mountain));
        // Inside sweeping golden dune ergs (ergSand > 0.35), smoothly suppress rock to 0.0 and
        // keep sand = 1.0 regardless of slope so slip faces stay pure silky golden sand;
        // outside ergs (ergSand <= 0.35), preserve dramatic terracotta red-rock mesas & canyons.
        const double ergMask = smoothstep(0.35, 0.55, ergSand);
        const double rockStart = lerpd(15.0, 38.5, ergSand);
        const double rockEnd = lerpd(28.0, 50.0, ergSand);
        const double cliff = smoothstep(rockStart, rockEnd, slopeDeg);
        const double mesaRim = smoothstep(0.35, 0.75, sample.mountain) * 0.55 * (1.0 - 0.85 * ergSand);
        const double rock = (cliff > mesaRim ? cliff : mesaRim) * (1.0 - ergMask);
        mix.rock = rock;
        const double baseSand = 0.85 + 0.15 * (1.0 - saturate(climate.moisture * 2.0));
        mix.sand = (1.0 - rock) * lerpd(baseSand, 1.0, ergMask);
        mix.dryness = clampd(0.82 + 0.18 * (1.0 - climate.moisture), 0.0, 1.0);
        mix.snow = 0.0;
        mix.forest = 0.0;
        mix.forestFloor = 0.0;
        return mix;
    }

    if (kind == EPlanetTerrainKind::Toxic) {
        // Cratered sulfur flats (sand) and terraced caustic stone / jagged spires (rock).
        const double steep = smoothstep(13.0, 29.0, slopeDeg);
        const double spire = smoothstep(260.0, 650.0, heightM) * 0.45;
        const double rock = steep > spire ? steep : spire;
        mix.rock = rock;
        mix.sand = (1.0 - rock) * 0.72;
        mix.dryness = clampd(0.75 + 0.25 * gradientNoise3(unitDir * (terrain.radiusM() / 12000.0), terrain.params().seed + 915u), 0.0, 1.0);
        mix.snow = 0.0;
        mix.forest = 0.0;
        mix.forestFloor = 0.0;
        return mix;
    }

    const Climate climate = terrain.climateAt(unitDir, heightM);
    const BiomeSample biome = terrain.biomeAt(unitDir, heightM, slopeDeg, sample.mountain, climate);
    if (kind == EPlanetTerrainKind::Alpine) {
        // Keep Alpine (Vesper) valleys cold and moist so exposed meadows stay cool subarctic green
        // and high-elevation ground never shifts into warm golden-tan dry steppe straw.
        mix.dryness = clampd((1.0 - smoothstep(0.15, 0.55, climate.moisture)) * 0.34, 0.0, 0.34);
    } else {
        mix.dryness = 1.0 - smoothstep(0.2, 0.6, climate.moisture);
        if (biome.aridity > mix.dryness) {
            mix.dryness = lerpd(mix.dryness, biome.aridity, 0.72);
        }
        // High country: above the trees the turf is thin, wind-dried and golden, and higher still
        // frost has broken the ground to bare stone, with the snow line above that.
        const double alpine = 1.0 - smoothstep(-1.0, 7.0, climate.temperatureC);
        if (0.78 * alpine > mix.dryness) {
            mix.dryness = 0.78 * alpine;
        }
        mix.dryness = saturate(mix.dryness);
    }
    if (!detailOnly) {
        mix.forest = forestCoverAt(terrain, unitDir, sample, slopeDeg, climate, biome, fineM);
    }
    if (forestOnly) return mix;

    double snow = snowCoverAt(terrain, unitDir, heightM, slopeDeg, climate);
    if (const double wild = terrain.wildAt(unitDir); wild > 0.0) { snow = lerpd(snow, wildSnow(terrain, unitDir, sample, slopeDeg, climate, shade, fineM), wild); }
    // Bare rock on steep ground, mountain escarpments, and sheer coastal headlands.
    // On Ocean worlds, keep lush green tropical slopes inland and reserve bare rock for slopes > 28 deg.
    // On Earthlike/Alpine massifs, shed soil sharply (18..32 deg) to expose dramatic rocky crags.
    const double massif = biome.highlandRock > sample.mountain ? biome.highlandRock : sample.mountain;
    const double rockStart = kind == EPlanetTerrainKind::Ocean
                                 ? lerpd(28.0, 26.0, massif)
                                 : lerpd(24.0, 17.5, massif) - 3.5 * massif * mix.dryness;
    const double rockEnd = kind == EPlanetTerrainKind::Ocean
                               ? lerpd(42.0, 36.0, massif)
                               : lerpd(38.0, 30.0, massif);
    const double soil = kind == EPlanetTerrainKind::Earthlike ? smoothstep(4.0, 15.0, terrain.carvedAt(unitDir)) : 0.0; // hills carved by brooks carry turf and wood up to some forty degrees, and are no sea cliffs
    const double steep = smoothstep(lerpd(rockStart, 38.0, soil), lerpd(rockEnd, 48.0, soil), slopeDeg);
    const double crest = kind == EPlanetTerrainKind::Ocean
                             ? massif * smoothstep(0.68, 0.94, massif) * 0.35
                             : massif * smoothstep(0.55, 0.88, massif) * (0.42 + 0.38 * mix.dryness);
    const double frost = 0.85 * (1.0 - smoothstep(-3.5, 3.5, climate.temperatureC)) * smoothstep(4.0, 20.0, slopeDeg);
    const double alpineFrostRock =
        kind == EPlanetTerrainKind::Alpine ? smoothstep(150.0, 340.0, heightM) * smoothstep(7.0, 22.0, slopeDeg) * 0.75 : 0.0;
    const double coastalZone = freshWater ? 0.0 : (1.0 - smoothstep(10.0, 95.0, heightM));
    const double seaCliff = kind == EPlanetTerrainKind::Ocean
                                ? coastalZone * smoothstep(26.0, 38.0, slopeDeg) * biome.coastalCliff
                                : coastalZone * smoothstep(16.0 - 4.0 * biome.coastalCliff, 26.0 - 5.0 * biome.coastalCliff, slopeDeg);
    double rock = steep > crest ? steep : crest;
    rock = rock > frost ? rock : frost;
    rock = rock > alpineFrostRock ? rock : alpineFrostRock;
    rock = std::max(rock, seaCliff * (1.0 - soil));

    // Coastal variety: broad sandy beaches ONLY in gentle sheltered bays (< 16 deg);
    // on Ocean worlds keep white sandy beaches crisp & generous up to 10.5 m on gentle slopes.
    // On Alpine worlds, keep coastal sand strictly to low ocean coves and suppress it completely inland (> 18 m).
    const double beachTop = kind == EPlanetTerrainKind::Ocean ? 10.5 : (kind == EPlanetTerrainKind::Alpine ? 6.5 : 8.5);
    const double gentleShore = kind == EPlanetTerrainKind::Ocean
                                   ? (1.0 - smoothstep(11.0, 16.5, slopeDeg)) *
                                         (1.0 - 0.55 * smoothstep(0.45, 0.85, biome.coastalCliff))
                                   : (1.0 - smoothstep(10.0, 17.0, slopeDeg)) *
                                         (1.0 - 0.85 * smoothstep(0.35, 0.78, biome.coastalCliff));
    const double sand = (freshWater || (kind == EPlanetTerrainKind::Alpine && heightM > 18.0))
                            ? 0.0
                            : (1.0 - smoothstep(1.0, beachTop, heightM)) * gentleShore;
    const double rim = freshWater ? 1.0 - smoothstep(0.08, 0.45, above) : 0.0;
    const double earth = freshWater ? 1.0 - smoothstep(0.3, 1.1, above) : 0.0;

    // Natural terrain continuity around settlements: NEVER paint a bald circular dirt/gravel plot!
    // Native forest floor, moss, and meadow flow organically right up to buildings and pads; only
    // steep excavated cut-and-fill hillside banks (slopeDeg > 11 deg) expose natural cut rock/talus.
    const double siteSkirt = slopeDeg > 10.5 ? terrain.siteBlendAt(unitDir) : 0.0;
    double cutBankRock = 0.0;
    if (siteSkirt > 0.001 && slopeDeg > 10.5) {
        const double bankNoise = gradientNoise3(unitDir * (terrain.radiusM() / 24.0), terrain.params().seed + 9410u);
        cutBankRock = saturate(siteSkirt * smoothstep(10.5, 22.0, slopeDeg) * (0.65 + 0.35 * bankNoise)) * 0.72;
    }

    // Later layers cover earlier ones: needles under trees, then beach, then bare rock, then snow.
    double remaining = 1.0;
    mix.snow = snow;
    remaining *= 1.0 - snow;
    double stone = rock > rim * 0.6 ? rock : rim * 0.6;
    if (cutBankRock > stone) {
        stone = cutBankRock;
    }
    mix.rock = stone * remaining;
    remaining *= 1.0 - stone;
    mix.sand = sand * remaining;
    remaining *= 1.0 - sand;
    const double litter = 0.85 * mix.forest > earth * 0.8 ? 0.85 * mix.forest : earth * 0.8;
    mix.forestFloor = litter * remaining;
    return mix;
}

GroundMix groundMixAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg, double fineM) {
    return groundMix(terrain, unitDir, sample, slopeDeg, false, 0.0, fineM);
}

double forestShareAt(const TerrainModel& terrain, const Vec3d& unitDir, const TerrainSample& sample, double slopeDeg, double fineM) {
    return groundMix(terrain, unitDir, sample, slopeDeg, false, 0.0, fineM, true).forest;
}

GroundDetail groundDetailAt(const TerrainModel& terrain, const Vec3d& unitDir,
                            const TerrainSample& sample, double slopeDeg, double shade, double fineM) {
    const auto mix = groundMix(terrain, unitDir, sample, slopeDeg, true, shade, fineM);
    return {mix.rock, mix.snow, mix.dryness};
}

Vec3d findScenicSite(const TerrainModel& terrain) {
    const double radius = terrain.radiusM();
    if (terrain.hasActiveStamps() && isArdenSurvey(terrain.params()) && terrain.params().regionalRelief) {
        const TerrainSample site = terrain.sampleAt(kArdenValley);
        if (!site.underWater() && site.heightM > 16. && terrain.slopeDegAt(kArdenValley, 20.) < 7.8 &&
            site.riverDistanceM >= 45. && site.riverDistanceM <= 440.) {
            return kArdenValley;
        }
    }
    const double peakScale = clampd(radius / 280000.0, 0.35, 1.0);
    const double ring1 = 2200.0 * peakScale < 900.0 ? 900.0 : 2200.0 * peakScale;
    const double ring2 = 4600.0 * peakScale < 1800.0 ? 1800.0 : 4600.0 * peakScale;
    const double ring3 = 8200.0 * peakScale < 3200.0 ? 3200.0 : 8200.0 * peakScale;
    uint64_t state = 0x5EEDull + terrain.params().seed;
    Vec3d best(1.0, 0.0, 0.0);
    double bestScore = -1.0;
    for (int i = 0; i < 400000 && bestScore < 0.96; ++i) {
        state = mix64(state);
        const double z = hashToUnit(state) * 1.0 - 0.5; // temperate latitudes
        state = mix64(state);
        const double phi = hashToUnit(state) * 2.0 * kPi;
        const double ring = std::sqrt(1.0 - z * z);
        const Vec3d dir(ring * std::cos(phi), ring * std::sin(phi), z);
        const TerrainSample sample = terrain.sampleAt(dir);
        if (sample.underWater() || sample.heightM < 16.0 || sample.heightM > 520.0 || sample.mountain > 0.14) {
            continue;
        }
        const bool nearRiver = sample.riverDistanceM >= 45.0 && sample.riverDistanceM <= 440.0;
        const bool nearLake = sample.waterHeightM > 0.0 && (sample.heightM - sample.waterHeightM) >= 1.2 &&
                              (sample.heightM - sample.waterHeightM) <= 10.0;
        if (!nearRiver && !nearLake) {
            continue;
        }
        const double slope = terrain.slopeDegAt(dir, 20.0);
        if (slope > 7.8) {
            continue;
        }
        const Climate climate = terrain.climateAt(dir, sample.heightM);
        if (climate.temperatureC < 10.0 || climate.temperatureC > 24.0 || climate.moisture < 0.42) {
            continue;
        }
        // Prefer an open sunlit grassland valley clearing (0.0..0.32 cover) with woods nearby,
        // rather than spawning buried inside dense canopy.
        const double cover = forestCoverAt(terrain, dir, sample, slope);
        if (cover > 0.45) {
            continue;
        }
        const double openness = 1.0 - std::fabs(cover - 0.10) * 2.0;

        // Scan the surrounding horizon for dramatic towering rocky peaks & nearby forest edges.
        const Vec3d helper = std::fabs(dir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
        const Vec3d east = normalized(cross(helper, dir));
        const Vec3d north = cross(dir, east);
        double maxPeakRise = 0.0;
        double nearbyWoods = 0.0;
        const double rings[3] = {ring1, ring2, ring3};
        for (int k = 0; k < 8; ++k) {
            const double ang = static_cast<double>(k) * (kPi * 0.25);
            const Vec3d tangent = east * std::cos(ang) + north * std::sin(ang);
            for (int rIdx = 0; rIdx < 3; ++rIdx) {
                const Vec3d pDir = normalized(dir + tangent * (rings[rIdx] / radius));
                const double rise = terrain.heightAt(pDir, 120.0) - sample.heightM;
                if (rise > maxPeakRise) {
                    maxPeakRise = rise;
                }
            }
            if ((k & 1) == 0) {
                const Vec3d wDir = normalized(dir + tangent * (380.0 / radius));
                const TerrainSample ws = terrain.sampleAt(wDir);
                const double wc = forestCoverAt(terrain, wDir, ws, terrain.slopeDegAt(wDir, 20.0));
                if (wc > nearbyWoods) {
                    nearbyWoods = wc;
                }
            }
        }
        const double mountainVista = smoothstep(260.0 * peakScale, 1350.0 * peakScale, maxPeakRise);
        const double woodsFraming = smoothstep(0.15, 0.70, nearbyWoods);
        const double waterBonus = nearLake ? 0.12 : (1.0 - smoothstep(80.0, 420.0, sample.riverDistanceM)) * 0.08;
        const double score = 0.26 * saturate(openness) + 0.46 * mountainVista + 0.18 * woodsFraming + waterBonus;
        if (score > bestScore) {
            bestScore = score;
            best = dir;
        }
    }
    return best;
}

} // namespace planet
