// What the land places is counted by the ground's area, never by the tiles it happens to be cut into: worlds of another size have other tiles, and a lot drawn once
// to a tile thins out without a word when the tile grows (outcrops, 25 December: six in ten were left at 1000 km).
#include "PlanetCrags.h"
#include "PlanetCubeSphere.h"
#include "PlanetGrassPages.h"
#include "PlanetMeadow.h"
#include "PlanetNature.h"
#include "PlanetNoise.h"
#include "PlanetQuadtree.h"
#include "PlanetScatter.h"
#include "PlanetStands.h"
#include "PlanetTerrain.h"
#include "PlanetUndergrowth.h"
#include "PlanetWoodland.h"
#include "TestHarness.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

using namespace planet;

TEST(outcrops_are_drawn_as_often_to_a_kilometre_on_a_world_of_any_size) {
    // A straight band of rock crosses one site after another: so many lots to a kilometre, each won so often.
    const auto perKm = [](double radiusM) { const OutcropSites s = outcropSites(radiusM); return s.often * 1000.0 / nodeEdgeLengthM(NodeId{0, static_cast<uint8_t>(s.level), 0, 0}, radiusM); };
    const double judged = perKm(640000.0);
    for (double r = 150000.0; r < 3000000.0; r *= 1.07) {
        CHECK_NEAR(perKm(r) / judged, 1.0, 1e-9);
        CHECK(0.62 * outcropSites(r).often < 1.0); // (no lot is asked to win more than always)
    }
    CHECK(outcropSites(640000.0).level == levelForEdgeLength(640000.0, 170.0)); // where they were judged every one stands where it stood
    CHECK_NEAR(outcropSites(640000.0).often, 1.0, 1e-9);
}

TEST(plants_and_rocks_are_as_many_to_an_area_whatever_the_tile) {
    for (const bool desert : {false, true}) {
        NatureParams p = desert ? kharisNature() : ardenNature();
        const int n = 128; p.cells = n;
        std::vector<float> height(static_cast<size_t>(6 * n * n)); std::vector<uint8_t> marks(height.size() * 7, 90);
        for (int f = 0; f < 6; ++f) { for (int j = 0; j < n; ++j) { for (int i = 0; i < n; ++i) {
            height[static_cast<size_t>((f * n + j) * n + i)] = static_cast<float>(900.0 + 1500.0 * gradientNoise3(NatureMap::cellDirection(n, f, i + 0.5, j + 0.5) * 6.0, 5u)); } } }
        const std::string kept = ownFile("by_area_test"); const char* path = kept.c_str();
        CHECK(NatureMap::save(path, p, height, marks, n, {})); auto map = std::make_shared<NatureMap>(); CHECK(map->load(path)); std::remove(path);
        TerrainModel t(desert ? makeDesertParams(p.radiusM, p.seed) : makeEarthlikeParams(p.radiusM, p.seed)); t.setNature(map, p);

        struct Kind { std::string name; double edgeM; int tiles; std::function<size_t(const NodeId&)> count; };
        std::vector<Kind> kinds;
        for (const FieldSize s : {FieldSize::Great, FieldSize::Middle, FieldSize::Small}) {
            kinds.push_back({"rocks " + std::to_string(static_cast<int>(s)), fieldNodeEdgeM(s), 10, [&t, s](const NodeId& id) { std::vector<CragPiece> v; scatterFieldRocks(t, id, s, v); return v.size(); }}); }
        for (int k = 0; k < static_cast<int>(MeadowPlant::Count); ++k) {
            const MeadowPlant plant = static_cast<MeadowPlant>(k); const MeadowPlantHabit& h = habitOf(plant); if (!(desert ? h.desert : h.living)) { continue; }
            kinds.push_back({h.layer, h.nodeEdgeM, 24, [&t, plant](const NodeId& id) { std::vector<ScatterInstance> v; scatterMeadow(t, id, plant, v); return v.size(); }}); }
        for (int k = 0; k < static_cast<int>(LowPlant::Count); ++k) {
            const LowPlant plant = static_cast<LowPlant>(k); const LowPlantHabit& h = habitOf(plant); if (h.desert != desert) { continue; }
            kinds.push_back({h.layer, h.nodeEdgeM, 8, [&t, plant](const NodeId& id) { std::vector<ScatterInstance> v; scatterLowPlants(t, id, plant, v); return v.size(); }}); }
        if (!desert) {
            kinds.push_back({"trees", kStandNodeM, 8, [&t](const NodeId& id) { std::vector<StandTree> v; scatterStands(t, id, v); return v.size(); }});
            for (int k = 0; k < static_cast<int>(WoodPlant::Count); ++k) { const WoodPlant plant = static_cast<WoodPlant>(k);
                kinds.push_back({habitOf(plant).layer, habitOf(plant).nodeEdgeM, 14, [&t, plant](const NodeId& id) { std::vector<ScatterInstance> v; scatterWoodFloor(t, id, plant, v); return v.size(); }}); }
        }
        for (const Kind& k : kinds) {
            TestRandom rng(4711); const int level = levelForEdgeLength(p.radiusM, k.edgeM); size_t whole = 0, quarters = 0; int bearing = 0;
            const auto from = std::chrono::steady_clock::now();
            for (int tried = 0; tried < 5 * k.tiles && bearing < k.tiles; ++tried) {
                const NodeId id = nodeContaining(rng.direction(), static_cast<uint8_t>(level)); const size_t a = k.count(id); size_t b = 0;
                for (uint32_t q = 0; q < 4; ++q) { b += k.count({id.face, static_cast<uint8_t>(level + 1), id.x * 2 + (q & 1u), id.y * 2 + (q >> 1)}); }
                whole += a; quarters += b; bearing += a + b > 0;
            }
            if (std::getenv("BY_AREA")) { std::printf("  %-8s %-16s %7zu %7zu %6.2f s\n", desert ? "kharis" : "arden", k.name.c_str(), whole, quarters, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count()); }
            if (whole + quarters < 400) { continue; } // (too few of them in this small country to say anything)
            const double ratio = static_cast<double>(quarters) / static_cast<double>(std::max<size_t>(whole, 1)), room = 0.25 + 5.0 / std::sqrt(static_cast<double>(whole + quarters));
            if (std::fabs(ratio - 1.0) > room) { std::printf("  %s %s: %zu on whole tiles, %zu on their quarters\n", desert ? "kharis" : "arden", k.name.c_str(), whole, quarters); }
            CHECK(std::fabs(ratio - 1.0) <= room);
        }
    }
}
