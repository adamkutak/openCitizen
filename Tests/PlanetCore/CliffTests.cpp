// The rock skin of steep ground (PlanetCliff.h): closed, turned outward, the same for two neighbours at their common edge, never on
// built ground, and no help to anyone who asks for a height.
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <vector>

#include "PlanetCliff.h"
#include "PlanetGrassTiles.h"
#include "PlanetCubeSphere.h"
#include "PlanetNature.h"
#include "PlanetNoise.h"
#include "PlanetSurface.h"
#include "PlanetTerrain.h"
#include "TestHarness.h"

using namespace planet;

namespace {

std::shared_ptr<const NatureMap> steepMap(NatureParams p) {
    const int n = 128; p.cells = n; std::vector<float> height(static_cast<size_t>(6 * n * n)); std::vector<uint8_t> marks(height.size() * 7, 0); std::vector<RiverReach> none;
    for (size_t k = 0; k < height.size(); ++k) { const int f = static_cast<int>(k / static_cast<size_t>(n * n)), j = static_cast<int>(k / static_cast<size_t>(n)) % n, i = static_cast<int>(k) % n;
        height[k] = static_cast<float>(1500.0 + 2600.0 * gradientNoise3(NatureMap::cellDirection(n, f, i + 0.5, j + 0.5) * 14.0, 5u)); }
    const std::string kept = ownFile("cliff_test"); const char* path = kept.c_str(); CHECK(NatureMap::save(path, p, height, marks, n, none)); auto map = std::make_shared<NatureMap>(); CHECK(map->load(path)); std::remove(path); return map;
}
CliffSkin skinOf(const TerrainModel& t, const NodeId& n, ChunkMesh& m, std::vector<float>* from = nullptr) { buildChunkMesh(t, n, strataLandscape(t, n), m); CliffSkin s; buildCliffSkin(t, n, m, s, from); return s; }

} // namespace

TEST(rock_skin_is_whole_and_joins) {
    NatureParams p = kharisNature(); p.rockWalls = 1.0; TerrainModel t(makeDesertParams(p.radiusM, p.seed)); const Vec3d home = normalized(Vec3d(0.3, 0.7, 0.2)); t.addSite(home, 440.0, 600.0); t.setNature(steepMap(p), p);
    int found = 0, joined = 0;
    for (int k = 0; k < 24000 && found < 6; ++k) {
        const double z = 1.0 - 2.0 * (k + 0.5) / 24000.0, a = k * 2.399963; const Vec3d d(std::cos(a) * std::sqrt(1 - z * z), std::sin(a) * std::sqrt(1 - z * z), z);
        if (std::fabs(t.heightAt(d, 8.0) - t.heightAt(normalized(d + Vec3d(0.6, -0.5, 0.4) * (30.0 / p.radiusM)), 8.0)) < 22.0 || t.wildAt(d) < 1.0) { continue; }
        const NodeId n = nodeContaining(d, levelForEdgeLength(p.radiusM, 300.0)); ChunkMesh m; std::vector<float> from; const CliffSkin s = skinOf(t, n, m, &from); if (s.indices.size() < 900) { continue; }
        ++found; CHECK(s.positions.size() == s.normals.size() && s.marks.size() == 4 * s.positions.size() && s.uvs.size() == 2 * s.positions.size() && s.sinkM.size() == m.surfaceVertexCount);
        std::map<std::pair<uint32_t, uint32_t>, int> edges; std::map<std::array<uint32_t, 3>, int> sheets; // (folds and the strips behind an edge are drawn from both sides: they are left out here)
        const auto sheet = [&](size_t q) { std::array<uint32_t, 3> v{s.indices[q - q % 3], s.indices[q - q % 3 + 1], s.indices[q - q % 3 + 2]}; std::sort(v.begin(), v.end()); return v; };
        for (size_t q = 0; q < s.indices.size(); q += 3) { ++sheets[sheet(q)]; } double folded = 0.0, all = 0.0; for (const auto& one : sheets) { const Vec3d A = toDouble(s.positions[one.first[0]]); const double size = length(cross(toDouble(s.positions[one.first[1]]) - A, toDouble(s.positions[one.first[2]]) - A)); all += size; folded += one.second > 1 ? size : 0.0; } CHECK(folded < 0.10 * all);
        int twice = 0; bool sound = true; double outward = 0.0;
        for (size_t q = 0; q < s.indices.size(); ++q) { const uint32_t v = s.indices[q], w = s.indices[q % 3 == 2 ? q - 2 : q + 1]; CHECK(v < s.positions.size()); if (sheets[sheet(q)] > 1) { continue; } twice += ++edges[{v, w}] > 1; }
        for (size_t v = 0; v < s.positions.size(); ++v) { const Vec3d at = m.origin + toDouble(s.positions[v]); sound = sound && std::isfinite(at.x) && std::fabs(length(at) - p.radiusM - s.heights[v]) < 8.0; outward += dot(toDouble(s.normals[v]), normalized(at)) > -0.2; }
        CHECK(twice * 500 < static_cast<int>(s.indices.size())); // (no edge is passed twice the same way: every face looks to the side its neighbours do; a few meet in a point)
        CHECK(sound); CHECK(outward > 0.75 * static_cast<double>(s.positions.size()));
        // The neighbour of the same size draws the same rock where they meet.
        const NodeBounds b = nodeBounds(n); if (b.u0 + 1.5 * b.size > 1.0) { continue; }
        const NodeId beside = nodeContaining(faceUvToDirection(n.face, b.u0 + 1.5 * b.size, b.v0 + 0.5 * b.size), n.level); ChunkMesh m2; const CliffSkin s2 = skinOf(t, beside, m2); if (s2.indices.empty()) { continue; }
        size_t common = 0, same = 0, near = 0; const float cell = 1.0f / 128.0f; std::set<std::array<float, 3>> seen; // (a strip behind the edge repeats its corner's place and height; each patch hangs its own)
        for (size_t v = 0; v < s.positions.size(); ++v) { if (!seen.insert({from[2 * v], from[2 * v + 1], s.heights[v]}).second || from[2 * v] < 1.0f - 0.9f * cell || from[2 * v] > 1.0f + 0.9f * cell || from[2 * v + 1] < 0.02f || from[2 * v + 1] > 0.98f || s.shares[v] < 0.5f) { continue; }
            ++common; const Vec3d at = m.origin + toDouble(s.positions[v]); double apart = 1e9; for (const Vec3f& w : s2.positions) { apart = std::min(apart, length(m2.origin + toDouble(w) - at)); } same += apart < 0.02; near += apart < 0.30 * nodeEdgeLengthM(n, p.radiusM) / 128.0; }
        if (common > 20) { ++joined; CHECK(near > 0.995 * static_cast<double>(common)); CHECK(same > 0.6 * static_cast<double>(common)); } // (the last cells lie a little back, under the neighbour)
    }
    CHECK(found >= 3); CHECK(joined >= 1);
}

TEST(rock_skin_keeps_off_built_ground) {
    NatureParams p = kharisNature(); const auto map = steepMap(p); TerrainModel plain(makeDesertParams(p.radiusM, p.seed)); const Vec3d home = normalized(Vec3d(0.3, 0.7, 0.2)); plain.addSite(home, 440.0, 600.0); TerrainModel walls(plain);
    plain.setNature(map, p); p.rockWalls = 1.0; walls.setNature(map, p);
    const Vec3d east = normalized(cross(Vec3d(0.0, 0.0, 1.0), home)), north = cross(home, east);
    for (int k = 0; k < 160; ++k) {
        const double a = k * 2.399963, q = 5000.0 * std::sqrt(k / 160.0); const Vec3d d = normalized(home + (east * std::cos(a) + north * std::sin(a)) * (q / p.radiusM));
        CHECK(plain.heightAt(d, 0.0) == walls.heightAt(d, 0.0)); if (k % 8) { continue; }
        ChunkMesh m; const CliffSkin s = skinOf(walls, nodeContaining(d, levelForEdgeLength(p.radiusM, 75.0)), m); bool any = false; for (const float share : s.shares) { any = any || share > 0.0f; } CHECK(!any);
    }
    for (int k = 0; k < 300; ++k) { const double z = 1.0 - 2.0 * (k + 0.5) / 300.0, a = k * 2.399963; const Vec3d d(std::cos(a) * std::sqrt(1 - z * z), std::sin(a) * std::sqrt(1 - z * z), z); CHECK(plain.heightAt(d, 0.0) == walls.heightAt(d, 0.0)); }
    ChunkMesh m; CHECK(skinOf(plain, nodeContaining(normalized(home * -1.0), levelForEdgeLength(p.radiusM, 300.0)), m).indices.empty());
}

// No landform ends in a wall of its own making: lava used to stand ten metres and more over the ground along the line where the slope grew too steep
// for it. (Joints of gorges, tors and bedded walls are meant, and left out here.)
TEST(open_slopes_have_no_sheer_steps) {
    NatureParams p = ardenNature(); p.lava = 1.0; p.gorges = p.tors = p.stacks = 0.0; TerrainModel t(makeEarthlikeParams(p.radiusM, p.seed)); t.setNature(steepMap(p), p);
    double worst = 0.0; int lava = 0;
    for (int k = 0; k < 500; ++k) {
        const double z = 1.0 - 2.0 * (k + 0.5) / 500.0, a = k * 2.399963; const Vec3d d(std::cos(a) * std::sqrt(1 - z * z), std::sin(a) * std::sqrt(1 - z * z), z), side = normalized(cross(Vec3d(0.3, 0.2, 0.93), d));
        const auto high = [&](double x) { return t.heightAt(normalized(d + side * (x / p.radiusM)), 0.0); }; if (high(0.0) < 100.0) { continue; }
        lava += t.landformAt(d, 0.0).lava > 0.5; double was = high(0.0);
        for (double x = 4.0; x <= 1600.0; x += 4.0) {
            const double h = high(x);
            if (std::fabs(h - was) > 5.0) { double lo = x - 4.0, hi = x, a0 = was, b0 = h; for (int i = 0; i < 20; ++i) { const double mid = 0.5 * (lo + hi), hm = high(mid); if (std::fabs(hm - a0) > std::fabs(b0 - hm)) { hi = mid; b0 = hm; } else { lo = mid; a0 = hm; } } worst = std::max(worst, std::fabs(b0 - a0)); }
            was = h;
        }
    }
    std::printf("    open slopes: highest sheer step %.1f m, %d places on lava\n", worst, lava); CHECK(lava > 20); CHECK(worst < 5.0);
}

// A river is wet on tiles of every fineness: where the mesh lets its water go the picture has it already, and nowhere do both leave a dry bed.
TEST(a_river_is_wet_on_every_tile) {
    NatureParams p = ardenNature(); p.cells = 128; const int n = 128; std::vector<float> height(static_cast<size_t>(6 * n * n), 60.0f); std::vector<uint8_t> marks(height.size() * 7, 0); std::vector<RiverReach> reaches;
    const auto along = [](double a) { return Vec3d(std::cos(a), std::sin(a), 0.12); }; constexpr int kReaches = 400; const auto halfAt = [](int k) { return static_cast<float>(5.0 + 45.0 * k / kReaches); };
    for (int k = 0; k < kReaches; ++k) {
        RiverReach reach{}; const Vec3d a = normalized(along(0.0004 * k)), b = normalized(along(0.0004 * (k + 1))); const double from[3] = {a.x, a.y, a.z}, to[3] = {b.x, b.y, b.z};
        for (int i = 0; i < 3; ++i) { reach.a[i] = static_cast<float>(from[i]); reach.b[i] = static_cast<float>(to[i]); }
        reach.waterA = reach.waterB = 52.0f; reach.halfWidthA = halfAt(k); reach.halfWidthB = halfAt(k + 1); reaches.push_back(reach);
    }
    const std::string kept = ownFile("river_test"); const char* path = kept.c_str(); CHECK(NatureMap::save(path, p, height, marks, n, reaches)); auto map = std::make_shared<NatureMap>(); CHECK(map->load(path)); std::remove(path);
    TerrainModel t(makeEarthlikeParams(p.radiusM, p.seed)); t.setNature(map, p); int asked = 0, dry = 0, meshes = 0, pictures = 0, crossed = 0, dams = 0;
    for (int k = 20; k < kReaches - 4; k += 5) {
        // (The land bends its rivers kilometres away from their line: across it to where the water is nearest, then down to its middle.)
        const Vec3d line = normalized(along(0.0004 * (k + 0.5))); Vec3d d = line; double least = 1e9;
        for (double x = -9000.0; x < 9000.0; x += 60.0) { const Vec3d g = normalized(line + Vec3d(0, 0, 1) * (x / p.radiusM)); const double m = t.sampleAt(g, 0.0).riverMiddleM; if (m < least) { least = m; d = g; } }
        TerrainSample s = t.sampleAt(d, 0.0);
        for (double step = 40.0; step > 0.3 && s.riverMiddleM > 0.5; step *= 0.7) { const Vec3d e = normalized(cross(Vec3d(0, 0, 1), d)), up = cross(d, e); Vec3d best = d; double nearest = s.riverMiddleM;
            for (int side = 0; side < 12; ++side) { const Vec3d g = normalized(d + (e * std::cos(side * kPi / 6) + up * std::sin(side * kPi / 6)) * (step / p.radiusM)); const double m = t.sampleAt(g, 0.0).riverMiddleM; if (m < nearest) { nearest = m; best = g; } } d = best; s = t.sampleAt(d, 0.0); }
        if (s.riverMiddleM > 2.0 || s.riverHalfM <= 0.0 || t.wildAt(d) < 1.0 || t.temperatureAt(d, s.heightM) < -5.0) { continue; }
        // Nor does the coarse edge of a finely divided patch stand across it.
        for (const double edge : {330.0, 660.0}) {
            const NodeId node = nodeContaining(d, levelForEdgeLength(p.radiusM, edge)); ChunkMesh m; buildChunkMesh(t, node, ChunkMeshParams{128, true, 32}, m);
            if (riverCarried(s.riverPlainHalfM, m.cellSizeM * 2.0) < 1.0) { continue; }
            for (uint32_t v = 0; v < m.surfaceVertexCount; ++v) {
                const TerrainSample q = t.sampleAt(normalized(m.origin + toDouble(m.positions[v])), m.cellSizeM); if (q.riverHalfM <= 0.0 || q.riverMiddleM > 0.4 * q.riverHalfM || q.heightM > q.waterHeightM) { continue; }
                ++crossed; if (m.heights[v] <= m.waters[v]) { continue; }
                const int side = 129, i = static_cast<int>(v) % side, j = static_cast<int>(v) / side; if (dams++ < 8) { std::printf("    dam: half %.1f m, %.1f off its middle, cell %.1f m, corner %d from the edge, ground %.1f, own %.1f, water %.1f (%.1f)\n", q.riverHalfM, q.riverMiddleM, m.cellSizeM, std::min(std::min(i, side - 1 - i), std::min(j, side - 1 - j)), static_cast<double>(m.heights[v]), q.heightM, static_cast<double>(m.waters[v]), q.waterHeightM); }
            }
        }
        for (double cell = 1.0; cell < 260.0; cell *= 1.3) {
            const TerrainSample q = t.sampleAt(d, 2.0 * cell); const bool mesh = q.waterHeightM > q.heightM + 0.4, picture = riverPainted(q.riverPlainHalfM, 2.0 * cell) * riverShare(t, d, q, 1.0) > 0.9;
            if (!mesh && !picture) { std::printf("    dry: half %.1f m (%.1f), cell %.1f m, water %.2f m over the bed, painted %.2f, share %.2f\n", s.riverPlainHalfM, s.riverHalfM, cell, q.waterHeightM - q.heightM, riverPainted(q.riverPlainHalfM, 2.0 * cell), riverShare(t, d, q, 1.0)); }
            ++asked; dry += !mesh && !picture; meshes += mesh; pictures += picture;
        }
    }
    std::printf("    rivers: %d places and tiles, on the mesh %d, in the picture %d, dry %d\n", asked, meshes, pictures, dry); CHECK(asked > 400); CHECK(meshes > 100); CHECK(pictures > 100); CHECK(dry == 0);
    std::printf("    rivers: %d corners of divided patches in the water, %d of them dry\n", crossed, dams); CHECK(crossed > 1000); CHECK(dams == 0);
}
