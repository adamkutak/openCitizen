#include "PlanetUndergrowth.h"
#include "PlanetChunkMesh.h"

#include "PlanetNoise.h"
#include "PlanetSurface.h"

#include <algorithm>
#include <cmath>

namespace planet {

const LowPlantHabit& habitOf(LowPlant plant) {
    static const LowPlantHabit habits[] = {
        {"wild_heather", "heather", false, 0.62, 32.0, 90.0, 0.03, 0.75f, 1.30f},
        {"wild_bilberry", "bilberry", false, 0.60, 32.0, 70.0, 0.02, 0.75f, 1.25f},
        {"wild_bracken", "bracken", false, 0.95, 32.0, 110.0, 0.03, 0.65f, 1.20f},
        {"wild_greasewood", "greasewood", true, 3.4, 64.0, 420.0, 0.05, 0.55f, 1.25f},
        {"wild_verbena", "verbena", true, 1.7, 32.0, 90.0, 0.02, 0.70f, 1.30f},
    };
    return habits[std::min<size_t>(static_cast<size_t>(plant), static_cast<size_t>(LowPlant::Count) - 1)];
}

void scatterLowPlants(const TerrainModel& terrain, const NodeId& node, LowPlant plant, std::vector<ScatterInstance>& out) {
    const LowPlantHabit& habit = habitOf(plant);
    const bool living = terrain.params().terrainKind != EPlanetTerrainKind::Desert;
    if (!terrain.nature() || !growsOn(plant, !living) || (living && habit.desert && terrain.nature()->plains <= 0.0)) { return; }
    ScatterLayer rules;
    rules.layerId = 78u + static_cast<uint32_t>(plant);
    rules.spacingM = habit.spacingM;
    rules.maxSlopeDeg = living && terrain.nature()->bumps > 0.0 ? 54.0 : 40.0; // (bushes and ferns hold on banks where a tree has to lean)
    if (!living) { rules.minAltitudeM = -1.0e5; } // (no sea there: low basins count too)
    rules.minTempC = living ? -1.0 : 2.0;
    rules.maxTempC = 70.0;
    rules.minMoisture = living && !habit.desert ? 0.12 : -1.0;
    if (living && habit.desert) { rules.minAltitudeM = 5.0; }
    rules.clusterWavelengthM = 0.0;
    rules.scaleMin = habit.scaleMin;
    rules.scaleMax = habit.scaleMax;
    rules.variantCount = 4096;
    rules.snowSensitive = living;
    std::vector<ScatterInstance> all;
    std::vector<ScatterGround> grounds;
    scatterNode(terrain, node, rules, all, &grounds);
    const double r = terrain.radiusM();
    const uint32_t seed = terrain.params().seed + 9300u + 7u * static_cast<uint32_t>(plant);
    static const ScatterLayer forest = forestLayer();
    for (size_t i = 0; i < all.size(); ++i) {
        const ScatterInstance& one = all[i];
        const Vec3d dir = normalized(one.position);
        if (terrain.lifeAt(dir) < 1.0) { continue; }
        const TerrainSample& s = grounds[i].sample;
        const double slope = grounds[i].slopeDeg;
        // Cushions of some metres with paths between them, and drifts that leave whole clearings.
        const double close = gradientNoise3(dir * (r / 4.5), seed), wide = gradientNoise3(dir * (r / 31.0), seed + 1u);
        const double clump = smoothstep(-0.16, 0.14, close + 0.8 * wide);
        double share = 0.0;
        if (living) {
            const Climate air = terrain.climateAt(dir, s.heightM);
            if (plant == LowPlant::Greasewood && air.moisture >= 0.50) { continue; } // (wildFlora has none there)
            const Flora f = wildFlora(terrain, dir, s, slope, air, terrain.flowAt(dir, s), 0.0);
            const double shade = scatterDensityAt(terrain, forest, dir, s, slope);
            const double damp = smoothstep(0.46, 0.66, air.moisture + 0.2 * static_cast<double>(s.flowMask));
            switch (plant) {
            case LowPlant::Heather: share = f.heath * (0.12 + 0.84 * clump) * (1.0 - 0.8 * shade); break;
            case LowPlant::Bilberry: {
                // (In a grown wood it carpets the sour ground under spruce and oak, up to the warmth of a beech wood.)
                const double grown = terrain.nature()->oldWoods, reach = std::max(1.0 - smoothstep(9.0, 14.0, air.temperatureC), 0.85 * grown * (1.0 - smoothstep(13.0, 19.0, air.temperatureC)));
                share = (0.40 * f.heath + lerpd(0.75, 0.95, grown) * shade * damp * reach) * clump;
                if (grown > 0.0 && share > 0.0) {
                    // It spreads by its roots: beds of three to a dozen metres, dense within, and between them the floor with its needles and moss.
                    const double beds = 0.55 * close + 0.75 * gradientNoise3(dir * (r / 13.0), seed + 2u) + 0.40 * wide;
                    share = lerpd(share, (0.40 * f.heath + 0.95 * shade * damp * reach) * (0.04 + 0.96 * smoothstep(-0.02, 0.13, beds)) * (1.0 - 0.30 * smoothstep(0.85, 1.0, shade)), grown);
                }
                break;
            }
            case LowPlant::Greasewood: share = f.scrub * (0.25 + 0.75 * clump) * (1.0 - 0.8 * shade); break;
            default: share = (0.95 * f.bracken * (0.25 + 0.75 * clump)) * (1.0 - 0.7 * shade)
                             + 0.55 * shade * damp * clump * smoothstep(5.0, 9.0, air.temperatureC) * (1.0 - smoothstep(18.0, 23.0, air.temperatureC)); break;
            }
        } else {
            const NatureSample n = terrain.natureAt(dir, 0.0);
            const Landform form = terrain.landformAt(dir, 2.0);
            const double open = (1.0 - std::max(form.lava, 0.7 * form.cone)) * (1.0 - smoothstep(14.0, 27.0, slope));
            const double wash = smoothstep(0.30, 0.58, n.flow), sand = smoothstep(0.1, 1.2, n.sandM), deep = terrain.nature()->duneLife > 0.0 ? 1.0 - std::max(1.0 - smoothstep(2.0, 7.0, n.sandM), terrain.duneRoomAt(dir, n.sandM, slope)) : smoothstep(2.0, 7.0, n.sandM);
            const double heap = smoothstep(0.08, 0.40, form.mound); // (each on the heap of sand it has caught, the plain between them left to the stones)
            share = plant == LowPlant::Greasewood ? open * (1.0 - deep) * std::max((0.05 + 0.62 * wash + 0.22 * n.alluvium) * (0.35 + 0.65 * clump), 0.75 * heap)
                                                  : open * (0.04 + 0.50 * sand + 0.25 * wash) * (1.0 - deep) * clump;
        }
        if (hashToUnit(mix64(static_cast<uint64_t>(one.variant) * 0x94D049BB133111EBull
                             ^ static_cast<uint64_t>(static_cast<int64_t>(one.yawRad * 65536.0f)) ^ (static_cast<uint64_t>(rules.layerId) << 48))) < share) {
            out.push_back(one);
            out.back().position = dir * (r + drawnGroundAt(terrain, dir).heightM);
        }
    }
}

} // namespace planet
