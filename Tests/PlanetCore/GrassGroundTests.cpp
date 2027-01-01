#include "TestHarness.h"

#include "PlanetChunkMesh.h"
#include "PlanetGrassPages.h"
#include "PlanetPreview.h"
#include "PlanetTerrain.h"
#include "PlanetWoodland.h"

#include <cmath>
#include <memory>
#include <thread>

using namespace planet;

// A patch whose growth is worked out when the grass comes near must carry the very numbers the vertex loop writes at once, whoever asks and however often.
TEST(grass_ground_laid_later_is_the_same) {
    const TerrainModel terrain(makeEarthlikeParams(kArdenRadiusM, 42));
    const Vec3d places[] = {normalized(Vec3d(.61, .52, .33)), normalized(Vec3d(-.20, .77, -.41)), normalized(Vec3d(.35, -.62, .58))};
    size_t grown = 0;
    for (const Vec3d& place : places) {
        for (const int level : {12, 15}) {
            const NodeId node = nodeContaining(place, level);
            ChunkMesh mesh;
            ChunkMeshParams params;
            params.resolution = 16;
            buildChunkMesh(terrain, node, params, mesh);
            grass::PagePatch patch;
            patch.node = node; patch.origin = mesh.origin; patch.resolution = 16;
            const size_t many = mesh.surfaceVertexCount;
            patch.vertices.resize(many);
            auto raw = std::make_shared<grass::PageGround>();
            raw->fineM = askedFineM(mesh);
            std::vector<grass::PageVertex> want(many);
            for (size_t v = 0; v < many; ++v) {
                const Vec3d dir = normalized(mesh.origin + toDouble(mesh.positions[v]));
                const double slope = std::acos(clampd(dot(toDouble(mesh.normals[v]), dir), -1., 1.)) * 180. / kPi;
                TerrainSample at;
                at.heightM = double(mesh.heights[v]); at.waterHeightM = double(mesh.waters[v]);
                mesh.masks[v].applyToGround(at);
                const MeadowSite site = meadowSiteAt(terrain, nullptr, dir, at, slope, raw->fineM);
                want[v] = {mesh.positions[v], float(site.density), float(site.pasture), float(groundMixAt(terrain, dir, at, slope, raw->fineM).forest), float(at.flowMask), float(site.fresh)};
                patch.vertices[v].offset = mesh.positions[v];
                raw->masks.push_back(mesh.masks[v]); raw->heights.push_back(mesh.heights[v]); raw->waters.push_back(mesh.waters[v]); raw->slopes.push_back(slope);
            }
            patch.later = raw;
            std::thread other([&] { grass::layGround(terrain, patch); });
            grass::layGround(terrain, patch);
            other.join();
            grass::layGround(terrain, patch);
            size_t differ = 0;
            for (size_t v = 0; v < many; ++v) {
                const auto &a = want[v], &b = patch.vertices[v];
                differ += a.density != b.density || a.pasture != b.pasture || a.forest != b.forest || a.flow != b.flow || a.fresh != b.fresh;
                grown += b.density > 0.f;
            }
            CHECK(differ == 0);
        }
    }
    CHECK(grown > 100);
}
