// Builds the triangle mesh for one quadtree node.
//
// Vertex positions are stored as floats relative to the chunk's own origin, and the origin is
// a double in planet-local space. That keeps full precision however large the planet is: the
// renderer places each chunk at (origin - floating origin) and never sees a large number.
#pragma once

#include <cstdint>
#include <vector>

#include "PlanetQuadtree.h"
#include "PlanetTerrain.h"
#include "PlanetTypes.h"

namespace planet {

struct ChunkMeshParams {
    int resolution = 32; // grid cells along each edge
    // Skirts are strips hanging down from the chunk border. They hide the hairline gaps where
    // a chunk meets a neighbour at a different level of detail.
    bool skirts = true;
    // When nonzero, retain this original grid along the perimeter while
    // sampling the interior of a steep, stamped face at higher fidelity.
    int strataEdge = 0;
    bool sharedEdge = true; // in the open country: every point of the border as high as in neighbours of any size (off: each size at its own fineness, as before)
    double sharedEdgeShare = 0.45; // it is asked at 9 m, or at this share of the distance between the border's points where that is more
    bool heightsOnly = false; // heights and waters of the surface's corners and nothing else, for half the work
    bool calmEdge = true; // carry the edge's grid inward and fade the finer one in (off only to show in a test what happens without)
};

// Use the terrain evaluation that emitted each vertex for vegetation
// and ground classification. The finer erosion map has its own sampling grid.
struct SurfaceMasks {
    float mountain = 0;
    uint8_t flow = 0, talus = 0, wear = 0, strata = 0;
    float stampWeight = 0;
    float riverDistanceM = 1.e9f;

    // The masks already include the fade at a stamp edge, river or site.
    // Do not multiply by stampWeight again.
    void applyToGround(TerrainSample& sample) const {
        sample.mountain = mountain;
        sample.riverDistanceM = riverDistanceM;
        sample.stampWeight = stampWeight;
        sample.flowMask = flow / 255.f;
        sample.talusMask = talus / 255.f;
        sample.wearMask = wear / 255.f;
        sample.strataMask = strata / 255.f;
    }
};

struct ChunkMesh {
    NodeId node;
    Vec3d origin;                    // planet-local
    std::vector<Vec3f> positions;    // relative to origin
    std::vector<Vec3f> normals;      // unit, planet-local orientation
    std::vector<float> heights;      // terrain height above sea level, metres
    std::vector<float> waters;       // level of the sea, lake or river here, or kNoWaterM (see TerrainSample)
    std::vector<SurfaceMasks> masks; // includes copies along apron and skirt edges
    // A border finer than its land (NatureParams::wholeBorders). Its further points come after the grid's and before the skirts'; land is then what is drawn in place of indices, whose
    // first part stays the plain grid (the water lies on that). places: for every vertex past the grid its column and row in cells, and which side it hangs from (-1: it lies on the border).
    std::vector<uint32_t> land;
    struct Place { float column, row; int side; };
    std::vector<Place> places;
    std::vector<uint32_t> indices;   // triangles, counter-clockwise seen from outside
    std::vector<float> steep;        // per surface vertex: 0 ordinary ground .. 1 beside a face near the steepest a grid can carry; empty where there is none
    std::vector<Vec3f> broad;        // per surface vertex: the normal of the ground over some metres; in the open country only
    // Asked for with keepSamples: the ground at every corner of a grid as fine as its picture, before steep places were evened out.
    // buildChunkDetail draws the picture from it, so that the ground is worked out once and not twice. Empty for other grids.
    bool keepSamples = false;
    std::vector<TerrainSample> samples;
    uint32_t surfaceVertexCount = 0; // vertices before the skirt vertices
    uint32_t surfaceIndexCount = 0;  // indices before the skirt triangles
    double boundingRadiusM = 0.0;    // around origin
    double cellSizeM = 0.0;
};

PLANET_API void buildChunkMesh(const TerrainModel& terrain, const NodeId& node, const ChunkMeshParams& params,
                               ChunkMesh& outMesh);

// A picture of one node's ground, finer than its mesh can be: which way each point faces, and
// how much of it is bare rock and snow. Drawn over the mesh, it gives distant mountains their
// ridges and gullies in light and shade, where the mesh itself has a vertex every hundred metres.
struct ChunkDetail {
    int size = 0;                // texels along each edge; the first and last lie on the node's edges
    Vec3d east;                  // the frame the facings are stored in: east, north and up at
    Vec3d north;                 // the node's centre
    Vec3d up;
    // size * size * 4 bytes, row by row (rows run with v, columns with u). Per texel: how far the
    // ground's normal leans east and north (-1..1 as 1..255, level being 128), then the share of
    // rock, then of snow lying over it (0..1 as 0..255).
    std::vector<uint8_t> texels;
    // Optional size * size * 4 bytes (row by row, RGBA = [Flow, Talus, Wear, Strata] in 0..255).
    // Populated in the same sampleAt() pass when Lidar stamps are active; empty otherwise.
    std::vector<uint8_t> erosionTexels;
    // Asked for with keepGround: what the ground was at every texel and how it faced, before the drawn mesh had its say. The
    // picture of the ground's colours is made from it, so that the ground is worked out once and not twice.
    bool keepGround = false;
    std::vector<TerrainSample> ground;
    std::vector<Vec3f> facings;
};

// How finely a patch asks what grows on it and what it is made of: exactly near by, where plants are set by the same answer, and else no finer than its
// points lie apart. Asked too finely, a patch of 60 km cost four seconds of a core (patches_cost_alike_near_and_far).
inline double askedFineM(const ChunkMesh& drawn) { return drawn.cellSizeM > 4.0 ? drawn.cellSizeM : 0.0; }

// How far the land lies from a patch's mesh at the next finer step, against the patch's width: the error that drawing it this coarsely shows (chunked LOD's geometric error, Ulrich). Nearly
// nought on a plain, a hundredth in high mountains. By it a far range is worth more work than a far meadow, though both are the same number of steps too coarse. Asked at nine places: the mesh
// itself does not know what it leaves out, and by its own bends a tile of six kilometres counted a tenth of what it should.
PLANET_API double landError(const TerrainModel& terrain, const NodeId& node);

// facingAndSnowOnly: for a ground that takes its rock from buildChunkCountry; the share of rock is left at nought.
// drawn: the mesh this picture will lie on. In the open country its steep faces then take their facing, rock and snow from the
// mesh: seen from above a cliff is a line one texel wide, and stretched down the drawn face it would show as stripes.
PLANET_API void buildChunkDetail(const TerrainModel& terrain, const NodeId& node, int size, ChunkDetail& outDetail,
                                 const ChunkMesh* drawn = nullptr, bool facingAndSnowOnly = false);

// How the drawn mesh faces at a place on its patch (0..1 along u and v), and how far that, rather than the height function
// at one point, says what is seen there: 0 on ordinary ground, 1 on faces near the steepest that a grid can carry.
// broad is how the ground lies over some metres: snow, sand and rock go by that, or every slanting ledge shows the grid as a zigzag.
struct DrawnFace { Vec3d normal, broad; double steep = 0.0, wide = 0.8; };
// What snow, sand and rock go by: mostly the broad lie of the ground, with a little of the place itself. (wide: how much of the
// former. Where a cell is tens of metres across the picture knows better than the mesh, whose cells would show as steps.)
inline Vec3d groundLies(const Vec3d& here, const DrawnFace& face) { return dot(face.broad, face.broad) > 0.0 ? normalized(here * (1.0 - face.wide) + face.broad * face.wide) : here; }
PLANET_API DrawnFace drawnFaceAt(const ChunkMesh& drawn, double u, double v);

// In the middle distance, refine the silhouettes of high relief tiles.
// Independent of camera position so an installed tile never changes grid.
PLANET_API int landscapeResolution(const TerrainModel& terrain, const NodeId& node);

// Optional terrain-only refinement, independent of the view and neighbours.
// The nominal landscape resolution is retained for surface map selection.
PLANET_API ChunkMeshParams strataLandscape(const TerrainModel& terrain, const NodeId& node);

// One final, mip-ready survey per patch, independent of queue state.
PLANET_API int chunkDetailResolution(const NodeId& node, double radiusM, const ChunkMeshParams& params);

// The ground as the finest patch draws it: the flat piece between three corners of its mesh, half a metre apart. Beside a stream's bank, or on turf with steep
// tussocks, the true height lies up to a foot off it, and what was planted there hung in the air. (Open country only; near settlements the plain height.)
struct DrawnGround {
    double heightM = 0.0;
    bool wet = false; // one of the corners lies under water or hardly above it
};
PLANET_API DrawnGround drawnGroundAt(const TerrainModel& terrain, const Vec3d& unitDir);
// Nearly the same (some centimetres off where the mesh eases steep ground) for things that stand far apart: three samples, and no patch is built for it.
PLANET_API DrawnGround nearlyDrawnGroundAt(const TerrainModel& terrain, const Vec3d& unitDir);

// Finest wavelength a chunk of this node can represent; passed to TerrainModel as
// minWavelengthM so every consumer samples the same level of detail for the node.
PLANET_API double chunkMinWavelengthM(const NodeId& node, double radiusM, int resolution);
// The height at which a tile built with these numbers shows the land in this direction (within a metre or two on steep ground, where the mesh is evened out besides).
PLANET_API double drawnLandM(const TerrainModel& terrain, const NodeId& tile, const ChunkMeshParams& plan, const Vec3d& unitDir);
// Does no settlement's own ground reach this tile?
PLANET_API bool clearOfTowns(const TerrainModel& terrain, const NodeId& node);
// The fineness a far tile's land is really asked at: with NatureParams::midGrid half the above on the older land round settlements.
PLANET_API double shownWavelengthM(const TerrainModel& terrain, const NodeId& node, int resolution);

} // namespace planet
