// Quadtree level-of-detail over the six cube faces.
//
// A node is a square patch of one face. Level 0 is a whole face; each level halves the edge.
// selectLeaves() picks the set of patches to draw for a camera position: small patches near
// the camera, large ones far away, nothing behind the horizon.
#pragma once

#include <algorithm>
#include <vector>

#include "PlanetTypes.h"

namespace planet {

constexpr int kMaxQuadtreeLevel = 28;

struct NodeId {
    uint8_t face = 0;
    uint8_t level = 0;
    uint32_t x = 0; // 0 .. 2^level - 1 along the face's U axis
    uint32_t y = 0; // 0 .. 2^level - 1 along the face's V axis
};

inline bool operator==(const NodeId& a, const NodeId& b) {
    return a.face == b.face && a.level == b.level && a.x == b.x && a.y == b.y;
}

// Stable 64-bit key, usable in hash maps and as a random seed for per-node content.
PLANET_API uint64_t packNodeId(const NodeId& node);
PLANET_API NodeId unpackNodeId(uint64_t key);

struct NodeBounds {
    double u0 = -1.0;
    double v0 = -1.0;
    double size = 2.0; // extent in both u and v
};

PLANET_API NodeBounds nodeBounds(const NodeId& node);
PLANET_API Vec3d nodeCenterDirection(const NodeId& node);

// Approximate ground length of one edge of the node, at sea level.
PLANET_API double nodeEdgeLengthM(const NodeId& node, double radiusM);

// The node at the given level whose patch contains unitDir.
PLANET_API NodeId nodeContaining(const Vec3d& unitDir, int level);

// All quadtree nodes at the given level whose centre lies within rangeM (plus a node-edge margin)
// of unitDir, crossing cube-face edges and 3-face corners seamlessly without duplicates.
PLANET_API void nodesWithinRange(const Vec3d& unitDir, double radiusM, int level, double rangeM,
                                 std::vector<NodeId>& outNodes);

// Which nodes the line between land and sea runs through, a bit for each, down to `levels.size() - 1`; a finer node is asked by its ancestor there.
struct CoastMarks {
    std::vector<std::vector<uint64_t>> levels;
    bool has(const NodeId& node) const {
        if (levels.empty()) { return false; }
        const int last = static_cast<int>(levels.size()) - 1, up = node.level > last ? node.level - last : 0, level = node.level - up;
        const uint64_t k = ((static_cast<uint64_t>(node.face) << level | (node.y >> up)) << level) | (node.x >> up);
        return levels[static_cast<size_t>(level)][static_cast<size_t>(k >> 6)] >> (k & 63u) & 1u;
    }
    void set(int face, int level, uint32_t x, uint32_t y) {
        const uint64_t k = ((static_cast<uint64_t>(face) << level | y) << level) | x;
        levels[static_cast<size_t>(level)][static_cast<size_t>(k >> 6)] |= uint64_t{1} << (k & 63u);
    }
};

// The nodes in which built ground falls steeply through the waterline (TerrainModel::steepShores), sorted, with all nodes above them.
struct SteepShores {
    std::vector<uint64_t> nodes;
    bool has(const NodeId& node) const { return std::binary_search(nodes.begin(), nodes.end(), packNodeId(node)); }
};

struct LodParams {
    double radiusM = 50000.0;
    // Height bounds of the visible surface, used by horizon culling. On a planet with oceans
    // the lowest visible surface is the sea, so pass 0 for minHeightM, not the sea-floor depth.
    double minHeightM = 0.0;
    double maxHeightM = 0.0;
    int minLevel = 1;
    int maxLevel = 12;
    // A node splits while the camera is closer than this many node-edge-lengths.
    double splitDistanceFactor = 2.0;
    bool horizonCulling = true;
    // A shore is drawn where the mesh cuts the sea: from afar triangles hundreds of metres wide made saw teeth of it. Nodes with a coast split from
    // farther away, as long as they are wider than coastFinestM. (A coast is a line: twice as fine costs twice the nodes on it, not four times.)
    const CoastMarks* coast = nullptr;
    double coastDistanceFactor = 3.8, coastFinestM = 2500.0;
    // A quay is steeper than any beach: its foot lies 20 m down and 50 m out, and points 48 m apart made teeth of it that one saw from 12 km. Its nodes go on splitting,
    // from so many edges away, as long as they are wider than quayFinestM. (Only the few that TerrainModel::steepShores names.)
    const SteepShores* quays = nullptr;
    double quayDistanceFactor = 8.5, quayFinestM = 250.0;
};

// Optional second eye while spooling a jump. Select one non-overlapping
// frontier that covers both views, including when their horizons intersect.
struct ArrivalView {
    Vec3d positionM;
    double groundHeightM = 0.;
};

// Positions are planet-local. Ground height is measured directly under each
// eye, so that detail follows height above ground and not height above sea level.
PLANET_API void selectLeaves(const Vec3d& cameraPos, double cameraGroundHeightM, const LodParams& params,
                             std::vector<NodeId>& outLeaves, const ArrivalView* arrival = nullptr);

// Everything that is due from anywhere on the straight way between two eyes, each lowered by the ground under it. Two eyes alone
// leave a gap between them that is wider than the finest tiles as soon as one flies fast.
PLANET_API void selectLeavesAlong(const Vec3d& fromPos, double fromGroundHeightM, const Vec3d& toPos, double toGroundHeightM,
                                  const LodParams& params, std::vector<NodeId>& outLeaves);

// Follow just the radial camera ray. Useful for comparing the current
// view against a stream request selected before the camera moved.
PLANET_API NodeId eyeLeaf(const Vec3d& cameraDir, double altitudeM, const LodParams& params);

} // namespace planet
