// World-anchored Arden grass. Coordinates are right-handed planet metres.
// Pages have no camera, streaming, clearance or visibility policy.
#pragma once

#include "PlanetChunkMesh.h"
#include "PlanetQuadtree.h"
#include "PlanetSizes.h"
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace planet {
class TerrainModel;
class BiomeRegistry;
}

namespace planet::grass {

// Tiles of some 2.4 m, whatever the size of the world: 13 to a page of 31 m, or 10 to one of 24 m.
inline constexpr int pageLevel = kArdenRadiusM > 830000. ? 16 : 15;
inline constexpr int pageSide = pageLevel == 16 ? 10 : 13;
// The land's finest tile is a quarter of a page at 640 km and a whole one at 1000 km; pages can be laid on either. (Asked for quarters only, the field stood empty on the larger world.)
inline constexpr bool pagesFit(int finestLevel) { return finestLevel == pageLevel || finestLevel == pageLevel + 1; }

// Copy these alongside the terrain vertex loop, before handing the patch
// to a worker as a shared immutable object. Use meadowSiteAt for the first
// two channels, groundMixAt.forest and TerrainSample.flowMask for the rest.
struct PageVertex {
    Vec3f offset; // ChunkMesh.positions, relative to PagePatch.origin
    float density = 0.f;
    float pasture = 0.f;
    float forest = 0.f;
    float flow = 0.f;
    float fresh = 0.f;
};

// What the terrain vertex loop knew of a patch, kept until grass is due on it. Most patches are replaced by finer ones before the
// eye comes within reach of any blade, and what grows on a vertex costs more than all the rest of its work.
struct PageGround {
    std::once_flag once;
    std::atomic<bool> laid{false};
    std::vector<SurfaceMasks> masks;
    std::vector<float> heights, waters;
    std::vector<double> slopes; // degrees
    double fineM = 0.;
    std::shared_ptr<const BiomeRegistry> biomes;
};

struct PagePatch {
    NodeId node;
    Vec3d origin;
    int resolution = 0; // quads along one edge
    std::vector<PageVertex> vertices; // (resolution + 1)^2 row-major, no skirts
    std::shared_ptr<PageGround> later = nullptr; // set: only the offsets stand so far, layGround writes the rest
};

// Work out what grows on a patch that was left for later, once, whichever worker asks first; the others wait for it. The same numbers
// as the vertex loop would have written. Does nothing for a patch that is complete.
PLANET_API void layGround(const TerrainModel& terrain, PagePatch& patch);

// Borrowed for one build. Hold the immutable owners alive through the call.
// Either reference one L15 page or ancestor four times, or supply all four
// L16 children in order (x bit + 2*y bit). Never mix frontiers.
struct PageSource {
    std::array<const PagePatch*,4> quadrants{};

    static PageSource whole(const PagePatch& patch) {
        return {{&patch, &patch, &patch, &patch}};
    }
};

// FullField meshes in order WildGrassVlkhcbxia, RoughMeadowGrassSkfjj,
// WildGrassVczndjqja. Level 1..8 selects D1..D8. Identity within one
// planet and page is (tile, type, copy), independent of the density level.
struct PageGroup {
    Vec3f offset; // page-local anchor, includes 1 cm sink plus up to 3 cm for curvature
    Vec3f normal;
    float spin = 0.f; // radians clockwise about the normal, from projected page east
    float width = 1.f;
    float height = 1.f;
    std::array<float,4> soil{}; // dryness, shade, phase, age
    uint8_t tile = 0; // y*pageSide + x
    uint8_t type = 0;
    uint8_t level = 0;
    uint8_t copy = 0;
};

struct Page {
    NodeId node;
    Vec3d origin; // planet-local double, on the nominal radius at page centre
    Vec3d east;   // normalized cross(planet +Z, page centre direction)
    std::vector<PageGroup> groups;
    uint32_t rootCount = 0;
    double requested = 0.; // expected count before stochastic rounding
    const char* why = "";  // why the last build was refused
    double miss = 0.;      // how far a plant fell outside the triangle under it at worst, in shares of the triangle
};

// Always emits all three strata together. Reuses out.groups capacity.
// Missing or inconsistent geometry returns false with an empty output.
// A valid page can be empty. Rebuild affected pages when their ground changes.
PLANET_API bool buildPage(const TerrainModel& terrain, NodeId page, const PageSource& source,
                          Page& out, bool shelter = true);

// The source GLB maps (x,y,z) to right-handed (x,-z,y) here. Start with
// X = page east projected onto the normal plane, Y = normal cross X and
// Z = normal. Turn X toward -Y by group.spin to obtain the group axes.
// Scale the local pivot by (group.width, group.width, group.height), then
// rotate by those axes and add page.origin + group.offset. The plant's
// turn adds to group.spin. Plant scale is (group.width*root.width twice,
// group.height*root.height). Its local sink is already part of offset.
// Append (layer, rank) to group identity across all eight nested densities.
struct PageRoot {
    Vec3f offset;
    float spin;
    float width;
    float height;
    uint8_t layer; // 10, 11, 12
    uint8_t rank;  // within this layer
};

// Permanent, allocation-free view in the original mesh order. Bad type
// or level returns an empty span. No RNG or placement changes on approach.
PLANET_API std::span<const PageRoot> rootRecipe(int type, int level);

} // namespace planet::grass
