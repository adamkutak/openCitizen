#include "PlanetDesertGrowth.h"
#include "PlanetNature.h"
#include "PlanetSizes.h"
#include "PlanetStamps.h"
#include "PlanetTerrain.h"
#include "TestHarness.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {
using namespace planet;
bool dryWorld(std::unique_ptr<TerrainModel>& out) {
    TerrainParams p = makeDesertParams(kKharisGroundM, 42 + 31);
    const std::string folder = "Content/Terrain/Stamps/kharis/";
    auto map = std::make_shared<NatureMap>();
    if (p.radiusM < 9.0e5 || !map->load(folder + natureFile("kharis")) || !map->fits(p.radiusM)) { return false; }
    auto bank = std::make_shared<StampBank>();
    bank->loadManifest(folder + "kharis_stamps_manifest.json");
    p.stampBank = bank;
    NatureParams n;
    natureOf("kharis", n);
    n.greatDunes = n.stoneHerds = n.rockWalls = 1.0;
    out = std::make_unique<TerrainModel>(p);
    out->setNature(map, n);
    return true;
}
Vec3d at(double lat, double lon) {
    const double a = lat * kPi / 180.0, o = lon * kPi / 180.0;
    return Vec3d(std::cos(a) * std::cos(o), std::cos(a) * std::sin(o), std::sin(a));
}
} // namespace

// The table and its layers agree: the game counts its meshes by them.
TEST(desert_growth_pieces_are_numbered_within_their_layers) {
    size_t all = 0;
    for (int l = 0; l < static_cast<int>(DesertLayer::Count); ++l) {
        const auto of = desertPiecesOf(static_cast<DesertLayer>(l));
        CHECK(!of.empty());
        for (size_t i = 0; i < of.size(); ++i) {
            CHECK(static_cast<int>(desertPieces()[static_cast<size_t>(of[i])].layer) == l);
            CHECK(i == 0 || of[i] > of[i - 1]);
        }
        CHECK(habitOf(static_cast<DesertLayer>(l)).rangeM > habitOf(static_cast<DesertLayer>(l)).nodeEdgeM);
        all += of.size();
    }
    CHECK(all == desertPieces().size() && all == 48);
}

// The same every time, on its ground, at about the scans' own size, and none on moving sand or built land.
TEST(desert_growth_stands_on_firm_open_ground_only) {
    std::unique_ptr<TerrainModel> world;
    if (!dryWorld(world)) { std::printf("    desert growth: NOT CHECKED, the full size world's map is not here\n"); return; }
    const TerrainModel& t = *world;
    const double r = t.radiusM();
    int pieces = 0, floating = 0;
    const std::array<std::array<double, 2>, 6> places = {{{3.90245, 6.73616}, {9.74059, -14.22214}, {-24.78564, 139.80149}, {37.56077, -127.64555}, {-50.40074, -39.01276}, {42.89530, 70.48094}}};
    for (const auto& place : places) {
        for (int l = 0; l < static_cast<int>(DesertLayer::Count); ++l) {
            const auto layer = static_cast<DesertLayer>(l);
            const NodeId node = nodeContaining(at(place[0], place[1]), levelForEdgeLength(r, habitOf(layer).nodeEdgeM));
            std::vector<ScatterInstance> once, again;
            scatterDesertGrowth(t, node, layer, once);
            scatterDesertGrowth(t, node, layer, again);
            CHECK(once.size() == again.size());
            const size_t kinds = desertPiecesOf(layer).size();
            for (size_t i = 0; i < once.size() && i < again.size(); ++i) {
                CHECK(length(once[i].position - again[i].position) == 0.0 && once[i].variant == again[i].variant);
                CHECK(once[i].variant < kinds);
                CHECK(once[i].scale > 0.4f && once[i].scale < 2.3f);
                const Vec3d dir = normalized(once[i].position);
                CHECK(t.lifeAt(dir) >= 1.0);
                floating += std::fabs(length(once[i].position) - r - t.heightAt(dir)) > 0.8;
                ++pieces;
            }
        }
    }
    CHECK(pieces > 200);
    CHECK(floating * 50 < pieces);
    // (The sand seas stay bare: that contrast makes them.)
    for (const auto& place : {std::array<double, 2>{24.29023, 55.59231}, std::array<double, 2>{10.43939, 168.19531}}) {
        const Vec3d d = at(place[0], place[1]);
        if (t.natureAt(d, 0.0).sandM < 5.0) { continue; }
        std::vector<ScatterInstance> found;
        for (int l = 0; l < static_cast<int>(DesertLayer::Count); ++l) { scatterDesertGrowth(t, nodeContaining(d, levelForEdgeLength(r, 32.0)), static_cast<DesertLayer>(l), found); }
        CHECK(found.empty());
    }
    // (And a living world has none.)
    std::vector<ScatterInstance> none;
    const TerrainModel green(makeEarthlikeParams(kKharisGroundM, 42));
    scatterDesertGrowth(green, nodeContaining(at(3.9, 6.7), levelForEdgeLength(kKharisGroundM, 32.0)), DesertLayer::Low, none);
    CHECK(none.empty());
}
