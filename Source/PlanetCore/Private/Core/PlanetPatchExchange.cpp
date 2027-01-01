#include "PlanetPatchExchange.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace planet {
namespace {

// Parent lookup is bounded by tree depth. Avoid comparing every requested
// leaf to every displayed leaf on every frame of an orbit-to-ground descent.
template <typename Collection>
auto firstParent(NodeId node, const Collection& keys) {
    while (node.level > 0) {
        --node.level;
        node.x >>= 1;
        node.y >>= 1;
        const auto found = keys.find(packNodeId(node));
        if (found != keys.end()) return found;
    }
    return keys.end();
}

} // namespace

bool fillsTerrainHole(const PatchExchange& change) {
    if (change.reveal.empty()) return false;
    if (change.retire.empty()) return true;
    if (change.reveal.size() != 1) return false;
    // Exact area in cells of the deepest supported quadtree level.
    const auto area = [](uint64_t key) {
        return uint64_t{1} << (2 * (kMaxQuadtreeLevel - unpackNodeId(key).level));
    };
    uint64_t covered = 0;
    for (uint64_t key : change.retire) covered += area(key);
    return covered < area(change.reveal.front());
}

std::vector<PatchExchange> planPatchExchanges(const std::vector<uint64_t>& visible,
                                              const std::vector<NodeId>& desired) {
    std::vector<PatchExchange> exchanges;
    if (visible.empty()) {
        exchanges.reserve(desired.size());
        for (const NodeId& node : desired) exchanges.push_back({{packNodeId(node)}, {}});
        return exchanges;
    }
    const std::unordered_set<uint64_t> old(visible.begin(), visible.end());
    std::unordered_map<uint64_t, size_t> refinements;
    std::unordered_map<uint64_t, size_t> replacements;
    for (const NodeId& node : desired) {
        const auto key = packNodeId(node);
        if (old.find(key) != old.end()) continue;
        const auto parent = firstParent(node, old);
        if (parent != old.end()) {
            // Group siblings even when their arrival order or depths differ.
            const auto entry = refinements.emplace(*parent, exchanges.size());
            if (entry.second) exchanges.push_back({{}, {*parent}});
            exchanges[entry.first->second].reveal.push_back(key);
        } else {
            // Direct addition in an uncovered region, or a coarser patch.
            replacements.emplace(key, exchanges.size());
            exchanges.push_back({{key}, {}});
        }
    }
    if (!replacements.empty()) {
        for (const auto key : visible) {
            const auto coarse = firstParent(unpackNodeId(key), replacements);
            if (coarse != replacements.end()) exchanges[coarse->second].retire.push_back(key);
        }
    }
    return exchanges;
}

namespace {
NodeId ancestor(NodeId n, int level) {
    const int depth = n.level - level;
    return {n.face, static_cast<uint8_t>(level), n.x >> depth, n.y >> depth};
}

// Rank by the closest final patch that an exchange unlocks. Equal rank
// retains dependency order (an intermediate parent before its children).
struct RankedExchange {
    size_t rank;
    PatchExchange exchange;
    double coarse = 0.0;
};
using Ranks = std::unordered_map<uint64_t, size_t>;

// A single old orbital tile can contain hundreds of final leaves. Follow
// at most two levels toward the nearest one per exchange, leaving siblings
// as full-material terrain. This bounds the first swap to seven children
// even at a face corner. Distant work can refine in the background.
void refine(PatchExchange change, const Ranks& ranks, size_t nearCount, std::vector<RankedExchange>& out) {
    const size_t rank = ranks.at(change.reveal.front());
    if (rank >= nearCount || change.retire.size() != 1 || change.reveal.size() <= 8) {
        out.push_back({rank, std::move(change)});
        return;
    }
    const int firstLevel = unpackNodeId(change.retire.front()).level + 1;
    const NodeId focus = ancestor(unpackNodeId(change.reveal.front()), firstLevel);
    std::vector<PatchExchange> children;
    for (const uint64_t key : change.reveal) {
        const NodeId leaf = unpackNodeId(key);
        NodeId branch = ancestor(leaf, firstLevel);
        if (branch == focus && leaf.level > firstLevel) branch = ancestor(leaf, firstLevel + 1);
        const auto id = packNodeId(branch);
        auto group = std::find_if(children.begin(), children.end(), [id](const PatchExchange& c) {
            return c.retire.front() == id;
        });
        if (group == children.end()) {
            children.push_back({{key}, {id}});
        } else {
            group->reveal.push_back(key);
        }
    }
    change.reveal.clear();
    for (const auto& child : children) {
        change.reveal.push_back(child.reveal.size()==1 ? child.reveal.front() : child.retire.front());
    }
    out.push_back({rank, std::move(change)});
    for (auto& child : children) {
        if (child.reveal.size() > 1) refine(std::move(child), ranks, nearCount, out);
    }
}

// The same in even steps: two levels at a time. A step is never more urgent than the one it waits for.
void stepEvenly(PatchExchange change, const Ranks& ranks, const TileCoarseness& coarseness, const TileAhead& ahead, int levels, double atMost, std::vector<RankedExchange>& out) {
    const size_t rank = ranks.count(change.reveal.front()) ? ranks.at(change.reveal.front()) : 0;
    double coarse = 0.0;
    for (const uint64_t key : change.retire) coarse = std::max(coarse, coarseness(unpackNodeId(key)));
    coarse = std::min(coarse, atMost);
    std::vector<PatchExchange> children;
    if (change.retire.size() == 1) {
        const int whole = unpackNodeId(change.retire.front()).level + levels;
        const bool narrow = levels > 1 && ahead && ahead(unpackNodeId(change.retire.front()));
        std::unordered_map<uint64_t, size_t> at;
        for (const uint64_t key : change.reveal) {
            const NodeId leaf = unpackNodeId(key);
            const int next = narrow && leaf.level >= whole && !ahead(ancestor(leaf, whole - 1)) ? whole - 1 : whole;
            const uint64_t id = leaf.level > next ? packNodeId(ancestor(leaf, next)) : key;
            const auto found = at.emplace(id, children.size());
            if (found.second) children.push_back({{key}, {id}}); else children[found.first->second].reveal.push_back(key);
        }
        change.reveal.clear();
        for (const auto& child : children) change.reveal.push_back(child.retire.front());
    }
    out.push_back({rank, std::move(change), coarse});
    for (auto& child : children) {
        if (child.reveal.size() > 1 || child.reveal.front() != child.retire.front()) stepEvenly(std::move(child), ranks, coarseness, ahead, levels, coarse, out);
    }
}
} // namespace

void orderTerrainLeaves(std::vector<NodeId>& desired, const Vec3d& cameraDir, int maxLevel,
                        const ArrivalView* arrival) {
    const NodeId eye = nodeContaining(cameraDir, maxLevel);
    const Vec3d destination = arrival ? normalized(arrival->positionM) : cameraDir;
    const NodeId next = arrival ? nodeContaining(destination, maxLevel) : eye;
    struct Entry { double distance; NodeId leaf; };
    std::vector<Entry> ordered;
    ordered.reserve(desired.size());
    for (const NodeId leaf : desired) {
        const Vec3d center = nodeCenterDirection(leaf);
        const Vec3d delta = center - cameraDir;
        double rank = dot(delta, delta);
        if (leaf.level <= maxLevel && ancestor(eye, leaf.level) == leaf) {
            rank = -2.;
        } else if (arrival) {
            const Vec3d other = center - destination;
            rank = leaf.level <= maxLevel && ancestor(next, leaf.level) == leaf
                ? -1. : std::min(rank, dot(other, other));
        }
        ordered.push_back({rank, leaf});
    }
    std::sort(ordered.begin(),ordered.end(),[](const Entry& a,const Entry& b) {
        if (a.distance != b.distance) return a.distance < b.distance;
        return packNodeId(a.leaf) < packNodeId(b.leaf);
    });
    for (size_t i=0; i<ordered.size(); ++i) desired[i] = ordered[i].leaf;
}

TerrainPlan planTerrainStream(const std::vector<uint64_t>& visible,
                              const std::vector<NodeId>& nearestFirst, int horizonLevel,
                              size_t nearCount, int standsFor, size_t stepped, const TileCoarseness& coarseness, const TileAhead& ahead, const TileSteps& steps) {
    auto changes = planPatchExchanges(visible, nearestFirst);
    if (horizonLevel < 0 || changes.empty()) return {std::move(changes), 0};

    // Where coarser ground is already on screen every step in between costs a patch more: there only the very nearest take them (stepped).
    const size_t splitCount = std::min<size_t>(nearCount, stepped);
    Ranks ranks;
    ranks.reserve(nearestFirst.size());
    for (size_t i=0; i<nearestFirst.size(); ++i) ranks.emplace(packNodeId(nearestFirst[i]),i);

    // Never put a stand-in over the eye. On a cold arrival these nine
    // leaves can be drawn independently, starting with the exact ground
    // underneath the camera. Cover their *disjoint* surroundings with
    // coarse terrain. A visible patch anywhere inside a proposed stand-in
    // also forbids it, including during a turn halfway through loading.
    const auto additions = std::count_if(changes.begin(), changes.end(),
        [](const PatchExchange& c) { return c.retire.empty(); });
    const bool fill = additions >= 32;
    std::unordered_set<uint64_t> occupied;
    if (fill) {
        const auto protect = [&](NodeId n) {
            for (int level=n.level; level>=horizonLevel; --level)
                occupied.insert(packNodeId(ancestor(n, level)));
        };
        for (auto key : visible) protect(unpackNodeId(key));
        for (size_t i=0; i<std::min(nearCount,nearestFirst.size()); ++i) protect(nearestFirst[i]);
    }

    // The stand-in of each far patch: the coarsest ancestor over free ground, at most standsFor levels up, for one
    // that stands for hundreds of patches stays on screen until the last of them is made.
    const auto standIn = [&](uint64_t key) {
        auto root = key;
        const auto leaf = unpackNodeId(key);
        for (int level=int(leaf.level)-1; level>=std::max(horizonLevel,int(leaf.level)-standsFor); --level) {
            const auto candidate = packNodeId(ancestor(leaf,level));
            if (occupied.count(candidate)) break;
            root = candidate;
        }
        return root;
    };
    // A coarser neighbour's may reach over a finer one's: then both take the larger, so no two overlap.
    std::unordered_set<uint64_t> chosen;
    if (fill) {
        for (const auto& change : changes) {
            const auto key = change.reveal.front();
            if (change.retire.empty() && ranks.at(key) >= nearCount) chosen.insert(standIn(key));
        }
    }

    std::vector<RankedExchange> replacements, cover;
    Ranks groups;
    for (auto& change : changes) {
        const auto key = change.reveal.front();
        const auto rank = ranks.at(key);
        if (!change.retire.empty()) {
            if (fillsTerrainHole(change)) cover.push_back({rank, std::move(change)});
            else if (coarseness) stepEvenly(std::move(change), ranks, coarseness, ahead, std::max(1, steps.levels), 1e300, replacements);
            else refine(std::move(change), ranks, splitCount, replacements);
            continue;
        }
        auto root = key;
        if (fill && rank >= nearCount) {
            const auto leaf = unpackNodeId(key);
            for (int level=int(leaf.level)-1; level>=horizonLevel; --level) {
                const auto candidate = packNodeId(ancestor(leaf,level));
                if (chosen.count(candidate)) root = candidate;
            }
        }
        if (root == key) {
            cover.push_back({rank,std::move(change)});
        } else {
            const auto entry = groups.emplace(root,cover.size());
            if (entry.second) cover.push_back({rank,{{},{root}}});
            cover[entry.first->second].exchange.reveal.push_back(key);
        }
    }
    // Singleton groups need no seed. For larger groups, the seed fills
    // a hole and the dependent split can wait until the skyline is whole.
    for (const auto& [seed,index] : groups) {
        auto& group = cover[index];
        auto& change = group.exchange;
        if (change.reveal.size()==1) {
            change.retire.clear();
        } else {
            if (coarseness) stepEvenly(std::move(change), ranks, coarseness, ahead, std::max(1, steps.levels), 1e300, replacements);
            else replacements.push_back({group.rank, std::move(change)});
            change = {{seed},{}};
        }
    }

    std::stable_sort(replacements.begin(),replacements.end(),[&](const auto& a,const auto& b) {
        return coarseness ? a.coarse > b.coarse : a.rank < b.rank;
    });
    if (steps.most > 0 && visible.size() > steps.most) {
        std::vector<std::size_t> merges;
        for (std::size_t i = 0; i < replacements.size(); ++i) {
            const auto& c = replacements[i].exchange;
            if (c.reveal.size() == 1 && c.retire.size() > 1) merges.push_back(i);
        }
        std::stable_sort(merges.begin(), merges.end(), [&](std::size_t a, std::size_t b) {
            return replacements[a].exchange.retire.size() > replacements[b].exchange.retire.size();
        });
        merges.resize(std::min<std::size_t>(merges.size(), 3));
        std::sort(merges.begin(), merges.end());
        for (std::size_t k = 0; k < merges.size(); ++k) // (each goes to the front, the others keep their order)
            std::rotate(replacements.begin() + std::ptrdiff_t(k), replacements.begin() + std::ptrdiff_t(merges[k]), replacements.begin() + std::ptrdiff_t(merges[k]) + 1);
    }
    TerrainPlan result;
    result.exchanges.reserve(cover.size()+replacements.size());
    auto fillIt = cover.begin();
    auto splitIt = replacements.begin();
    // Prioritise the same locality for job launch and for publication.
    // A horizon seed consuming even one slot used to delay a ready large
    // exchange until every unrelated seed had finished.
    // From above the nearest tiles lie under the picture's lower edge, and thirty of them, three seconds, stood before the land one sees: there the missing land comes as large as it looks.
    const bool bySize = coarseness && steps.seen && steps.bySize;
    for (size_t i=0; !bySize && i<nearCount; ++i) {
        while (fillIt != cover.end() && fillIt->rank==i)
            result.exchanges.push_back(std::move((fillIt++)->exchange));
        while (!coarseness && splitIt != replacements.end() && splitIt->rank==i)
            result.exchanges.push_back(std::move((splitIt++)->exchange));
    }
    // A stand-in of 49 km under the whole middle distance waited for a hundred others, most of them behind the eye, and a finished wood waited with it for 25 seconds.
    if (coarseness && steps.seen && fillIt != cover.end()) {
        const auto unseen = std::stable_partition(fillIt, cover.end(), [&](const auto& piece) { return steps.seen(unpackNodeId(piece.exchange.reveal.front())); });
        if (bySize) {
            for (auto it = fillIt; it != unseen; ++it) it->coarse = coarseness(unpackNodeId(it->exchange.reveal.front()));
            std::stable_sort(fillIt, unseen, [](const auto& a, const auto& b) { return a.coarse > b.coarse; });
        }
        for (; fillIt != unseen; ++fillIt) result.exchanges.push_back(std::move(fillIt->exchange));
        for (; splitIt != replacements.end() && splitIt->coarse >= steps.urgent; ++splitIt) result.exchanges.push_back(std::move(splitIt->exchange));
    }
    for (; fillIt!=cover.end(); ++fillIt) result.exchanges.push_back(std::move(fillIt->exchange));
    if (!cover.empty()) result.coverEnd = result.exchanges.size();
    for (; splitIt!=replacements.end(); ++splitIt) result.exchanges.push_back(std::move(splitIt->exchange));
    return result;
}

bool shouldRetargetTerrain(const Vec3d& selectedCameraM, const Vec3d& cameraM,
                           double groundRadiusM, double finestEdgeM, bool focusVisible) {
    const double altitudeM = length(cameraM) - groundRadiusM;
    const double travelM = length(cameraM - selectedCameraM);
    return travelM > (focusVisible ? 1. : 2.) * std::max(finestEdgeM, .18*altitudeM);
}

Vec3d projectTerrainEye(const Vec3d& cameraM, const Vec3d& velocityMps,
                        double groundRadiusM, double finestEdgeM) {
    const double speed = length(velocityMps);
    const double clearance = length(cameraM) - groundRadiusM;
    if (speed < 8. || clearance < 0.) return cameraM;
    // Includes worker time, an upload and the time to the next selection.
    // A fast dive must never schedule a horizon from inside the planet.
    const double limitM = std::max(2.*finestEdgeM, .85*clearance);
    const auto projected = cameraM + velocityMps * std::min(.70, limitM/speed);
    const double radius = length(projected);
    const double floor = groundRadiusM + clearance*.5;
    return radius < floor && radius > 0. ? projected * (floor/radius) : projected;
}

bool foreseenLanding(const Vec3d& cameraM, const Vec3d& velocityMps, double clearanceM, double radiusM,
                     const std::function<double(const Vec3d&)>& height, ArrivalView& out) {
    const Vec3d up = normalized(cameraM);
    const double fall = -dot(velocityMps, up), speed = length(velocityMps);
    if (clearanceM < 25.0 || fall < 3.0 || fall < 0.10 * speed) { return false; }
    const Vec3d level = velocityMps + up * fall;
    double seconds = clearanceM / fall, ground = 0.0;
    if (seconds > 40.0) { return false; }
    Vec3d spot = up;
    for (int k = 0; k < 3; ++k) { // (the ground there is not the ground here)
        spot = normalized(cameraM + level * seconds);
        ground = height(spot);
        const double meets = (length(cameraM) - radiusM - ground) / fall;
        seconds = meets > 0.0 ? 0.5 * (seconds + std::min(meets, 40.0)) : 0.5 * seconds; // (into a hillside before it: nearer)
    }
    spot = normalized(cameraM + level * seconds);
    ground = height(spot);
    const double togo = length(spot * (radiusM + ground) - cameraM);
    out.positionM = spot * (radiusM + ground + std::max(2.0, 0.10 * togo));
    out.groundHeightM = ground;
    return true;
}

} // namespace planet
