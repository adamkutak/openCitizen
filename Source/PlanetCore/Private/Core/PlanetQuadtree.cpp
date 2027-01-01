#include "PlanetQuadtree.h"

#include "PlanetCubeSphere.h"
#include "PlanetNoise.h"

namespace planet {

namespace {

struct LodSelectContext {
    Vec3d cameraDir;         // unit direction of the camera from the planet centre
    Vec3d effectiveCamera;   // camera lowered by the ground height below it
    double cameraDistance = 0.0;
    double horizonAngle = 0.0; // widest angle from cameraDir at which terrain can still be seen
    bool cull = false;
    const LodParams* params = nullptr;
    std::vector<NodeId>* out = nullptr;
};

// Angle from a node's centre direction to its farthest corner. 1.6 covers the diagonal
// (sqrt 2) plus the mild stretch of the cube mapping away from face centres.
double nodeAngularRadius(int level) {
    const double r = 1.6 * (kPi / 4.0) / static_cast<double>(1ull << level);
    return r < kPi ? r : kPi;
}

// toCenter: from the eye to the middle of the node, metres.
bool splitsAt(const NodeId& node, double toCenter, const LodParams& params) {
    if (node.level < params.minLevel) return true;
    if (node.level >= params.maxLevel) return false;
    const double edge = nodeEdgeLengthM(node, params.radiusM);
    const double off = toCenter - edge * 0.75; // roughly half the diagonal
    if (off < params.splitDistanceFactor * edge) return true;
    if (params.quays && edge > params.quayFinestM && off < params.quayDistanceFactor * edge && params.quays->has(node)) return true;
    return params.coast && edge > params.coastFinestM && off < params.coastDistanceFactor * edge && params.coast->has(node);
}

bool shouldSplit(const NodeId& node, const Vec3d& centerDir, const Vec3d& effectiveCamera, const LodParams& params) {
    return splitsAt(node, length(effectiveCamera - centerDir * params.radiusM), params);
}

bool inView(const NodeId& node, const Vec3d& centerDir, const LodSelectContext& ctx) {
    if (!ctx.cull) return true;
    const double angle = std::acos(clampd(dot(ctx.cameraDir, centerDir), -1.0, 1.0));
    return angle - nodeAngularRadius(node.level) <= ctx.horizonAngle;
}

void selectLeavesRecursive(const NodeId& node, const LodSelectContext& ctx,
                           const LodSelectContext* arrival, bool keepWhole) {
    const LodParams& params = *ctx.params;
    const Vec3d centerDir = nodeCenterDirection(node);
    const bool here = inView(node, centerDir, ctx);
    const bool there = arrival && inView(node, centerDir, *arrival);
    if (!here && !there && !keepWhole) return;

    const bool splitHere = here && shouldSplit(node, centerDir, ctx.effectiveCamera, params);
    const bool splitThere = there && shouldSplit(node, centerDir, arrival->effectiveCamera, params);
    if (!splitHere && !splitThere) {
        ctx.out->push_back(node);
        return;
    }
    // If one eye accepted the entire parent, the other eye may refine
    // part of it but must not horizon-cull its remaining children.
    keepWhole = keepWhole || (here && !splitHere) || (there && !splitThere);
    for (uint32_t child = 0; child < 4; ++child) {
        NodeId c;
        c.face = node.face;
        c.level = static_cast<uint8_t>(node.level + 1);
        c.x = node.x * 2u + (child & 1u);
        c.y = node.y * 2u + (child >> 1u);
        selectLeavesRecursive(c, ctx, arrival, keepWhole);
    }
}

} // namespace

uint64_t packNodeId(const NodeId& node) {
    return (static_cast<uint64_t>(node.face) << 61) | (static_cast<uint64_t>(node.level) << 56) |
           (static_cast<uint64_t>(node.x) << 28) | static_cast<uint64_t>(node.y);
}

NodeId unpackNodeId(uint64_t key) {
    NodeId node;
    node.face = static_cast<uint8_t>(key >> 61);
    node.level = static_cast<uint8_t>((key >> 56) & 0x1Full);
    node.x = static_cast<uint32_t>((key >> 28) & 0x0FFFFFFFull);
    node.y = static_cast<uint32_t>(key & 0x0FFFFFFFull);
    return node;
}

NodeBounds nodeBounds(const NodeId& node) {
    NodeBounds b;
    b.size = 2.0 / static_cast<double>(1ull << node.level);
    b.u0 = -1.0 + b.size * static_cast<double>(node.x);
    b.v0 = -1.0 + b.size * static_cast<double>(node.y);
    return b;
}

Vec3d nodeCenterDirection(const NodeId& node) {
    const NodeBounds b = nodeBounds(node);
    return faceUvToDirection(node.face, b.u0 + b.size * 0.5, b.v0 + b.size * 0.5);
}

double nodeEdgeLengthM(const NodeId& node, double radiusM) {
    return radiusM * (kPi / 2.0) / static_cast<double>(1ull << node.level);
}

NodeId nodeContaining(const Vec3d& unitDir, int level) {
    const FaceUv fuv = directionToFaceUv(unitDir);
    const double cells = static_cast<double>(1ull << level);
    const double maxIndex = cells - 1.0;

    NodeId node;
    node.face = static_cast<uint8_t>(fuv.face);
    node.level = static_cast<uint8_t>(level);
    node.x = static_cast<uint32_t>(clampd(std::floor((fuv.u + 1.0) * 0.5 * cells), 0.0, maxIndex));
    node.y = static_cast<uint32_t>(clampd(std::floor((fuv.v + 1.0) * 0.5 * cells), 0.0, maxIndex));
    return node;
}

void nodesWithinRange(const Vec3d& unitDir, double radiusM, int level, double rangeM,
                      std::vector<NodeId>& outNodes) {
    outNodes.clear();
    if (level < 0 || level > kMaxQuadtreeLevel || radiusM <= 0.0 || rangeM < 0.0) {
        return;
    }
    const NodeId center = nodeContaining(unitDir, level);
    const double edgeM = nodeEdgeLengthM(center, radiusM);
    const double maxArcRad = (rangeM + 1.5 * edgeM) / radiusM;
    const double minDot = maxArcRad >= kPi ? -1.1 : std::cos(maxArcRad);

    // Coarse levels (at most 96 nodes total) or planet-wide ranges: scan all 6 faces directly.
    if (level <= 2 || maxArcRad >= kPi * 0.45) {
        const uint32_t cells = 1u << level;
        for (uint8_t f = 0; f < kFaceCount; ++f) {
            for (uint32_t y = 0; y < cells; ++y) {
                for (uint32_t x = 0; x < cells; ++x) {
                    NodeId candidate{f, static_cast<uint8_t>(level), x, y};
                    if (dot(unitDir, nodeCenterDirection(candidate)) >= minDot) {
                        outNodes.push_back(candidate);
                    }
                }
            }
        }
        return;
    }

    // Flat open-addressed hash set of packed NodeIds (no per-node heap allocations).
    constexpr uint64_t kEmptyKey = ~0ull;
    std::vector<uint64_t> table(128, kEmptyKey);
    size_t tableUsed = 0;
    const auto insertKey = [&](uint64_t key) -> bool {
        if ((tableUsed + 1) * 2 >= table.size()) {
            std::vector<uint64_t> grown(table.size() * 2, kEmptyKey);
            const size_t mask = grown.size() - 1;
            for (const uint64_t existing : table) {
                if (existing == kEmptyKey) {
                    continue;
                }
                size_t slot = static_cast<size_t>(mix64(existing)) & mask;
                while (grown[slot] != kEmptyKey) {
                    slot = (slot + 1) & mask;
                }
                grown[slot] = existing;
            }
            table.swap(grown);
        }
        const size_t mask = table.size() - 1;
        size_t slot = static_cast<size_t>(mix64(key)) & mask;
        while (table[slot] != kEmptyKey) {
            if (table[slot] == key) {
                return false;
            }
            slot = (slot + 1) & mask;
        }
        table[slot] = key;
        ++tableUsed;
        return true;
    };

    const uint32_t last = (1u << level) - 1u;
    std::vector<NodeId> queue;
    queue.reserve(64);
    const auto enqueue = [&](const NodeId& candidate) {
        if (insertKey(packNodeId(candidate))) {
            if (dot(unitDir, nodeCenterDirection(candidate)) >= minDot) {
                queue.push_back(candidate);
                outNodes.push_back(candidate);
            }
        }
    };

    insertKey(packNodeId(center));
    queue.push_back(center);
    outNodes.push_back(center);

    for (size_t head = 0; head < queue.size(); ++head) {
        const NodeId cur = queue[head];
        const NodeBounds b = nodeBounds(cur);
        const double cu = b.u0 + b.size * 0.5;
        const double cv = b.v0 + b.size * 0.5;

        if (cur.x > 0u) {
            enqueue(NodeId{cur.face, cur.level, cur.x - 1u, cur.y});
        } else {
            enqueue(nodeContaining(faceUvToDirection(cur.face, b.u0 - b.size * 0.5, cv), level));
        }
        if (cur.x < last) {
            enqueue(NodeId{cur.face, cur.level, cur.x + 1u, cur.y});
        } else {
            enqueue(nodeContaining(faceUvToDirection(cur.face, b.u0 + b.size * 1.5, cv), level));
        }
        if (cur.y > 0u) {
            enqueue(NodeId{cur.face, cur.level, cur.x, cur.y - 1u});
        } else {
            enqueue(nodeContaining(faceUvToDirection(cur.face, cu, b.v0 - b.size * 0.5), level));
        }
        if (cur.y < last) {
            enqueue(NodeId{cur.face, cur.level, cur.x, cur.y + 1u});
        } else {
            enqueue(nodeContaining(faceUvToDirection(cur.face, cu, b.v0 + b.size * 1.5), level));
        }
    }
}

NodeId eyeLeaf(const Vec3d& cameraDir, double altitudeM, const LodParams& params) {
    const auto deepest = nodeContaining(cameraDir, params.maxLevel);
    const auto effective = cameraDir * (params.radiusM + altitudeM);
    for (int level = params.minLevel; level < params.maxLevel; ++level) {
        const int shift = params.maxLevel - level;
        const NodeId node{deepest.face, static_cast<uint8_t>(level), deepest.x >> shift, deepest.y >> shift};
        if (!shouldSplit(node,nodeCenterDirection(node),effective,params)) return node;
    }
    return deepest;
}

static LodSelectContext viewContext(const Vec3d& cameraPos, double cameraGroundHeightM,
                                    const LodParams& params, std::vector<NodeId>& outLeaves) {
    LodSelectContext ctx;
    ctx.params = &params;
    ctx.out = &outLeaves;
    ctx.cameraDistance = length(cameraPos);
    ctx.cameraDir = normalized(cameraPos);
    ctx.effectiveCamera = ctx.cameraDir * (ctx.cameraDistance - cameraGroundHeightM);

    // A point at the highest possible terrain is visible until it drops behind the lowest
    // possible terrain, so the limit is the sum of both horizon angles.
    const double rMin = params.radiusM + params.minHeightM;
    const double rMax = params.radiusM + params.maxHeightM;
    if (params.horizonCulling && rMin > 0.0 && ctx.cameraDistance > rMin) {
        ctx.cull = true;
        ctx.horizonAngle = std::acos(rMin / ctx.cameraDistance) + std::acos(clampd(rMin / rMax, -1.0, 1.0));
    }

    return ctx;
}

void selectLeaves(const Vec3d& cameraPos, double cameraGroundHeightM, const LodParams& params,
                  std::vector<NodeId>& outLeaves, const ArrivalView* arrival) {
    outLeaves.clear();
    const auto ctx = viewContext(cameraPos, cameraGroundHeightM, params, outLeaves);
    LodSelectContext other;
    if (arrival) other = viewContext(arrival->positionM, arrival->groundHeightM, params, outLeaves);
    for (int face = 0; face < kFaceCount; ++face) {
        NodeId root;
        root.face = static_cast<uint8_t>(face);
        selectLeavesRecursive(root, ctx, arrival ? &other : nullptr, false);
    }
}

void selectLeavesAlong(const Vec3d& fromPos, double fromGroundHeightM, const Vec3d& toPos, double toGroundHeightM,
                       const LodParams& params, std::vector<NodeId>& outLeaves) {
    outLeaves.clear();
    const auto from = viewContext(fromPos, fromGroundHeightM, params, outLeaves);
    const auto to = viewContext(toPos, toGroundHeightM, params, outLeaves);
    const Vec3d way = to.effectiveCamera - from.effectiveCamera;
    const double long2 = dot(way, way);
    std::vector<NodeId> open;
    for (int face = kFaceCount - 1; face >= 0; --face) open.push_back({static_cast<uint8_t>(face), 0, 0, 0});
    while (!open.empty()) {
        const NodeId node = open.back();
        open.pop_back();
        const Vec3d centerDir = nodeCenterDirection(node), center = centerDir * params.radiusM;
        if (!inView(node, centerDir, from) && !inView(node, centerDir, to)) continue;
        const double at = long2 > 1e-6 ? clampd(dot(center - from.effectiveCamera, way) / long2, 0.0, 1.0) : 0.0;
        if (!splitsAt(node, length(from.effectiveCamera + way * at - center), params)) {
            outLeaves.push_back(node);
            continue;
        }
        for (uint32_t child = 4; child-- > 0;) {
            open.push_back({node.face, static_cast<uint8_t>(node.level + 1), node.x * 2u + (child & 1u), node.y * 2u + (child >> 1u)});
        }
    }
}

} // namespace planet
