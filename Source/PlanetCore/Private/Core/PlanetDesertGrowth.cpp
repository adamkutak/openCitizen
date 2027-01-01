#include "PlanetDesertGrowth.h"

#include "PlanetChunkMesh.h"
#include "PlanetCubeSphere.h"
#include "PlanetMeadow.h"
#include "PlanetNature.h"
#include "PlanetNoise.h"
#include "PlanetQuadtree.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace planet {

const DesertLayerHabit& habitOf(DesertLayer layer) {
    static const DesertLayerHabit habits[] = {{"des_tree", 128.0, 1500.0}, {"des_shrub", 64.0, 520.0}, {"des_low", 32.0, 130.0}, {"des_dead", 32.0, 140.0}, {"des_boulder", 64.0, 620.0}, {"des_stone", 32.0, 90.0}};
    return habits[std::min<size_t>(static_cast<size_t>(layer), static_cast<size_t>(DesertLayer::Count) - 1)];
}

namespace {
enum Piece { QuiverOld, QuiverYoung, SearsiaLarge, SearsiaMedium, SearsiaSmall, OthonnaA, OthonnaB, OthonnaC, OthonnaD, OthonnaE, OthonnaF, OthonnaG, DideltaLarge, DideltaMedium, DideltaSmall,
    RooibosA, RooibosB, RooibosC, RooibosD, RooibosE, LeipoldtiaLarge, LeipoldtiaMedium, LeipoldtiaSmall, DeadTrunk, DeadBranch1, DeadBranch2, DryLeafA, DryLeafB, BarkA, BarkB, BarkC, BarkD,
    Boulder2, Boulder3, Boulder4, Boulder5, Boulder6, RocksA, RocksB, RocksC, RocksD, RocksE, RocksF, StoneA, StoneB, StoneC, StoneD, StoneE, PieceCount };
constexpr double kGroupM = 14.0;
} // namespace

const std::vector<DesertPiece>& desertPieces() {
    using L = DesertLayer;
    static const std::vector<DesertPiece> all = {
        {"quiver_tree_01", L::Tree, 2.68f, 1.18f}, {"quiver_tree_02", L::Tree, 1.42f, 0.88f},
        {"searsia_burchellii_large", L::Tree, 3.21f, 4.6f}, {"searsia_burchellii_medium", L::Tree, 2.56f, 3.1f}, {"searsia_burchellii_small", L::Shrub, 1.90f, 1.95f},
        {"othonna_cerarioides_a", L::Shrub, 1.91f, 1.06f}, {"othonna_cerarioides_b", L::Shrub, 1.72f, 1.03f}, {"othonna_cerarioides_c", L::Shrub, 1.39f, .84f}, {"othonna_cerarioides_d", L::Shrub, 1.11f, .62f},
        {"othonna_cerarioides_e", L::Shrub, .92f, .51f}, {"othonna_cerarioides_f", L::Low, .65f, .42f}, {"othonna_cerarioides_g", L::Low, .42f, .47f},
        {"didelta_spinosa_large", L::Shrub, 1.97f, 1.99f}, {"didelta_spinosa_medium", L::Shrub, 1.20f, 1.42f}, {"didelta_spinosa_small", L::Shrub, .85f, .94f},
        {"wild_rooibos_bush_a", L::Low, .54f, .77f}, {"wild_rooibos_bush_b", L::Low, .54f, .50f}, {"wild_rooibos_bush_c", L::Low, .45f, .45f}, {"wild_rooibos_bush_d", L::Low, .42f, .35f}, {"wild_rooibos_bush_e", L::Low, .31f, .22f},
        {"leipoldtia_schultzei_large", L::Low, .29f, .87f}, {"leipoldtia_schultzei_medium", L::Low, .15f, .61f}, {"leipoldtia_schultzei_small", L::Low, .19f, .60f},
        {"dead_quiver_trunk", L::Dead, 1.99f, .29f}, {"dead_quiver_branch_01", L::Dead, .44f, .24f}, {"dead_quiver_branch_02", L::Dead, .53f, .25f}, {"dry_quiver_leaf_a", L::Dead, .20f, .17f}, {"dry_quiver_leaf_b", L::Dead, .20f, .14f},
        {"bark_debris_01_a", L::Dead, .05f, .30f}, {"bark_debris_01_b", L::Dead, .05f, .33f}, {"bark_debris_01_c", L::Dead, .06f, .36f}, {"bark_debris_01_d", L::Dead, .05f, .38f},
        {"namaqualand_boulder_02", L::Boulder, .82f, 1.9f}, {"namaqualand_boulder_03", L::Boulder, 1.46f, 2.7f}, {"namaqualand_boulder_04", L::Boulder, 1.87f, 2.5f}, {"namaqualand_boulder_05", L::Boulder, .53f, 1.05f}, {"namaqualand_boulder_06", L::Boulder, .63f, .94f},
        {"namaqualand_rocks_01_a", L::Stone, .25f, .45f}, {"namaqualand_rocks_01_b", L::Stone, .21f, .46f}, {"namaqualand_rocks_02_a", L::Stone, .15f, .23f}, {"namaqualand_rocks_02_b", L::Stone, .08f, .19f}, {"namaqualand_rocks_02_c", L::Stone, .09f, .19f}, {"namaqualand_rocks_02_d", L::Stone, .12f, .18f},
        {"namaqualand_stones_01_a", L::Stone, .04f, .07f}, {"namaqualand_stones_01_b", L::Stone, .08f, .12f}, {"namaqualand_stones_01_c", L::Stone, .06f, .10f}, {"namaqualand_stones_01_d", L::Stone, .04f, .10f}, {"namaqualand_stones_01_e", L::Stone, .08f, .11f}};
    static_assert(PieceCount == 48);
    return all;
}

std::vector<int> desertPiecesOf(DesertLayer layer) {
    std::vector<int> out;
    for (int k = 0; k < static_cast<int>(desertPieces().size()); ++k) { if (desertPieces()[k].layer == layer) { out.push_back(k); } }
    return out;
}

DesertGround desertGroundAt(const TerrainModel& terrain, const Vec3d& dir) {
    DesertGround g;
    // (Built land, water, moving sand, pans and stream beds are asked for there; its slope is not.)
    const MeadowGround m = meadowGroundAt(terrain, dir);
    if (m.open <= 0.0) { return g; }
    const NatureSample land = terrain.natureAt(dir, 0.0);
    g.slope = std::tan(terrain.slopeDegAt(dir, 6.0) * kPi / 180.0);
    g.open = m.open * (1.0 - smoothstep(0.8, 3.5, land.sandM));
    g.run = m.run;
    g.stony = 1.0 - smoothstep(0.1, 0.9, land.sandM);
    return g;
}

namespace {
enum class Pose : uint8_t { Stands, Flat, Fallen }; // upright; as the ground lies; on its side
struct Member { int piece; Vec3d dir; double scale, yaw, sink; Pose pose; };

// All members of the group of one cell of the net, or none. "withSingles": the caller plants low growth or stones, and wants what stands alone between the groups too.
void groupOf(const TerrainModel& terrain, const NodeId& cell, bool withSingles, std::vector<Member>& out) {
    out.clear();
    const uint32_t world = terrain.params().seed;
    const double r = terrain.radiusM();
    uint64_t lot = mix64(packNodeId(cell) ^ mix64((static_cast<uint64_t>(world) << 32) | kDesertLayer));
    const auto draw = [&lot] { lot = mix64(lot + 1u); return hashToUnit(lot); };
    const NodeBounds box = nodeBounds(cell);
    const double x = 0.08 + 0.84 * draw(), y = 0.08 + 0.84 * draw(), keep = draw();
    if (keep > 0.92 && !withSingles) { return; } // (no share is larger)
    const Vec3d dir = faceUvToDirection(cell.face, box.u0 + box.size * x, box.v0 + box.size * y);
    // Whole tracts are richer than others, and each has its own kinds.
    const double tract = gradientNoise3(dir * (r / 420.0), world + 9900u), near = gradientNoise3(dir * (r / 74.0), world + 9901u);
    const double rich = smoothstep(-0.26, 0.46, 0.8 * tract + near); // (thickets of a few groups, and open ground of fifty metres between them)
    if (keep > 0.30 + 0.62 * std::max(rich, 0.35) && !withSingles) { return; }
    const DesertGround g = desertGroundAt(terrain, dir);
    const double share = g.open * (1.0 - smoothstep(0.55, 0.85, g.slope)) * std::max((0.05 + 0.66 * rich) * (0.35 + 0.65 * g.stony), g.run * (0.40 + 0.52 * rich));
    const Vec3d east = normalized(cross(Vec3d(0.0, 0.0, 1.0), dir) + Vec3d(1e-9, 0.0, 0.0)), north = cross(dir, east);
    if (keep >= share) {
        // Between the groups the ground is open, not empty: a seedling here and there, a cushion, stones in twos and threes with a larger one among them.
        const double firm = g.open * (1.0 - smoothstep(0.55, 0.85, g.slope)) * std::max(g.stony, g.run);
        if (!withSingles || draw() >= 0.25 + 0.60 * firm * (0.5 + 0.5 * rich) || firm < 0.05) { return; }
        const int spots = 1 + static_cast<int>(draw() * 3.99);
        for (int k = 0; k < spots; ++k) {
            const double a = 2.0 * kPi * draw(), away = 6.0 * std::sqrt(draw());
            const Vec3d at = dir + (east * std::cos(a) + north * std::sin(a)) * (away / r);
            const auto lay = [&](int piece, double off, double scale, double sink) {
                const double b = 2.0 * kPi * draw();
                out.push_back({piece, normalized(at + (east * std::cos(b) + north * std::sin(b)) * (off / r)), scale, draw() * 2.0 * kPi, sink, Pose::Stands});
            };
            const bool plant = draw() < 0.55;
            if (plant) { lay(draw() < 0.35 ? OthonnaG : RooibosB + static_cast<int>(draw() * 3.99), 0.0, lerpd(0.7, 1.4, draw()), 0.02); }
            const int stones = plant ? static_cast<int>(draw() * 3.0) : 2 + static_cast<int>(draw() * 4.0);
            for (int i = 0; i < stones; ++i) { lay(i == 0 && draw() < 0.4 ? (draw() < 0.5 ? RocksA : RocksB) : RocksC + static_cast<int>(draw() * 3.99), 0.1 + 0.9 * draw() * draw(), lerpd(0.7, i == 0 ? 2.1 : 1.3, draw()), 0.28); }
        }
        return;
    }

    const double lee = 0.5 + 0.9 * gradientNoise3(dir * (r / 2600.0), world + 9902u); // (the wind keeps its course over kilometres)
    const auto put = [&](int piece, double ahead, double turn, double scale, double sink, Pose pose) {
        const double a = lee + turn;
        out.push_back({piece, normalized(dir + (east * std::cos(a) + north * std::sin(a)) * (ahead / r)), scale, draw() * 2.0 * kPi, sink, pose});
    };
    const auto pick = [&](std::initializer_list<int> of) { return *(of.begin() + std::min<size_t>(of.size() - 1, static_cast<size_t>(draw() * static_cast<double>(of.size())))); };
    const auto grown = [&](double low, double high) { return lerpd(low, high, draw()); };

    // The nurse. In a storm's bed the broad evergreen shrub, on rocky slopes the quiver tree, elsewhere what the tract grows.
    const double kin = gradientNoise3(dir * (r / 230.0), world + 9903u) + 0.35 * (draw() - 0.5), kind = draw();
    double crown = 0.5; // how far its branches reach
    bool quiver = false;
    if (g.run > 0.35 && kind < 0.42 * g.run + 0.12) {
        const int p = kind < 0.10 ? SearsiaLarge : (kind < 0.26 ? SearsiaMedium : SearsiaSmall);
        const double s = grown(0.75, 1.15);
        put(p, 0.0, 0.0, s, 0.04, Pose::Stands); crown = 0.42 * static_cast<double>(desertPieces()[static_cast<size_t>(p)].wideM) * s;
    } else if (g.stony > 0.5 && kind < 0.10 + 0.30 * smoothstep(0.08, 0.30, g.slope) + 0.12 * smoothstep(0.15, 0.45, kin)) {
        // (Old ones are few. A scan of a young tree is not stretched to an old one's size by more than its bark bears.)
        const bool old = draw() < 0.6;
        const double s = old ? grown(1.0, 1.75) : grown(0.7, 1.5);
        put(old ? QuiverOld : QuiverYoung, 0.0, 0.0, s, 0.05, Pose::Stands); crown = 0.55 * s; quiver = true;
    } else if (kin > 0.12) {
        const double size = draw();
        const int p = size < 0.16 ? DideltaLarge : (size < 0.52 ? DideltaMedium : DideltaSmall);
        const double s = grown(0.75, 1.1);
        put(p, 0.0, 0.0, s, 0.06, Pose::Stands); crown = 0.45 * static_cast<double>(desertPieces()[static_cast<size_t>(p)].wideM) * s;
    } else if (kin > -0.22) {
        const double size = std::pow(draw(), 0.8);
        const int p = OthonnaA + std::min(4, static_cast<int>(size * 5.0));
        const double s = grown(0.85, 1.12);
        put(p, 0.0, 0.0, s, 0.05, Pose::Stands); crown = 0.45 * static_cast<double>(desertPieces()[static_cast<size_t>(p)].wideM) * s;
        if (draw() < 0.45) { put(OthonnaC + static_cast<int>(draw() * 2.99), crown + grown(0.3, 1.1), grown(0.0, 2.0 * kPi), grown(0.8, 1.05), 0.05, Pose::Stands); }
    } else {
        // A low heath: nothing stands out, several bushes are the nurse.
        const int n = 3 + static_cast<int>(draw() * 4.0);
        for (int k = 0; k < n; ++k) { put(RooibosA + static_cast<int>(draw() * 3.99), 2.6 * std::sqrt(draw()), grown(0.0, 2.0 * kPi), grown(1.1, 2.0), 0.03, Pose::Stands); }
        crown = 0.7;
    }
    // Its young and the cushions, thick in its lee and thinning out of it; hardly any to windward.
    const int low = 2 + static_cast<int>(draw() * (3.0 + 6.0 * std::max(rich, g.run)));
    const bool flowers = draw() < 0.75 * smoothstep(0.02, 0.30, gradientNoise3(dir * (r / 340.0), world + 9904u)); // (one hillside flowers and the next does not)
    for (int k = 0; k < low; ++k) {
        const bool sheltered = draw() < 0.78;
        const double away = crown * grown(0.55, 1.1) + (sheltered ? 1.3 : 2.4) * draw() * draw() * 1.8, turn = sheltered ? (draw() + draw() - 1.0) * 1.15 : grown(0.0, 2.0 * kPi);
        const int p = flowers && draw() < 0.6 ? pick({LeipoldtiaLarge, LeipoldtiaMedium, LeipoldtiaSmall}) : (kin > -0.22 && draw() < 0.45 ? pick({OthonnaF, OthonnaG}) : pick({RooibosB, RooibosC, RooibosD, RooibosE}));
        put(p, away, turn, grown(0.65, 1.35), 0.02, Pose::Stands);
    }
    // What it has shed, and what died: beside the living, fallen with the wind.
    if (quiver) {
        const int shed = 2 + static_cast<int>(draw() * 6.0);
        for (int k = 0; k < shed; ++k) { put(pick({DryLeafA, DryLeafB, BarkA, BarkB, BarkC, BarkD}), 0.15 + 1.1 * draw() * draw(), grown(-1.6, 1.6), grown(0.9, 1.3), 0.0, Pose::Flat); }
        if (draw() < 0.42) { const bool stands = draw() < 0.3; put(DeadTrunk, grown(0.9, 2.4), grown(-0.9, 0.9), grown(0.9, 1.5), 0.04, stands ? Pose::Stands : Pose::Fallen); }
    }
    if (draw() < 0.34) { put(pick({DeadBranch1, DeadBranch2}), crown * 0.6 + grown(0.1, 0.8), grown(-1.0, 1.0), grown(1.1, 2.2), 0.0, Pose::Fallen); }
    // Stones: small ones washed or rolled against the stems, now and then a boulder in whose shade it all began.
    const int small = static_cast<int>(draw() * (3.0 + 5.0 * g.stony));
    for (int k = 0; k < small; ++k) { put(pick({RocksC, RocksD, RocksE, RocksF, StoneA, StoneB, StoneC, StoneD, StoneE, RocksA, RocksB}), 0.12 + 1.0 * draw() * draw(), kPi + grown(-1.5, 1.5), grown(0.9, 1.9), 0.25, Pose::Stands); }
    if (g.stony > 0.4 && draw() < 0.24 + 0.25 * smoothstep(0.08, 0.30, g.slope)) {
        const int p = pick({Boulder2, Boulder3, Boulder4, Boulder5, Boulder5, Boulder6, Boulder6});
        const double s = p >= Boulder5 ? grown(0.8, 1.7) : grown(0.45, 1.0);
        put(p, crown * 0.7 + 0.42 * static_cast<double>(desertPieces()[static_cast<size_t>(p)].wideM) * s, kPi + grown(-0.7, 0.7), s, 0.16, Pose::Stands);
    }
}
} // namespace

void scatterDesertGrowth(const TerrainModel& terrain, const NodeId& node, DesertLayer layer, std::vector<ScatterInstance>& out) {
    if (!terrain.nature() || terrain.params().terrainKind != EPlanetTerrainKind::Desert || layer >= DesertLayer::Count) { return; }
    const double r = terrain.radiusM();
    const int net = std::max<int>(node.level, levelForEdgeLength(r, kGroupM)), split = 1 << (net - node.level);
    static const std::vector<int> places = [] { // (each piece's number within its layer)
        std::vector<int> n(static_cast<size_t>(DesertLayer::Count), 0), out;
        for (const DesertPiece& p : desertPieces()) { out.push_back(n[static_cast<size_t>(p.layer)]++); }
        return out;
    }();
    std::vector<Member> group;
    for (int y = 0; y < split; ++y) {
        for (int x = 0; x < split; ++x) {
            NodeId cell = node;
            cell.level = static_cast<decltype(cell.level)>(net);
            cell.x = node.x * static_cast<decltype(node.x)>(split) + static_cast<decltype(node.x)>(x);
            cell.y = node.y * static_cast<decltype(node.y)>(split) + static_cast<decltype(node.y)>(y);
            groupOf(terrain, cell, layer == DesertLayer::Low || layer == DesertLayer::Stone, group);
            for (const Member& m : group) {
                const DesertPiece& piece = desertPieces()[static_cast<size_t>(m.piece)];
                if (piece.layer != layer || terrain.lifeAt(m.dir) < 1.0) { continue; }
                const DrawnGround s = layer == DesertLayer::Tree ? nearlyDrawnGroundAt(terrain, m.dir) : drawnGroundAt(terrain, m.dir);
                if (s.wet) { continue; }
                ScatterInstance one;
                Vec3d up = m.dir;
                double lift = -m.sink * static_cast<double>(piece.highM) * m.scale;
                if (m.pose != Pose::Stands || layer >= DesertLayer::Boulder) { // it lies as the ground lies
                    const Vec3d e = normalized(cross(Vec3d(0.0, 0.0, 1.0), m.dir) + Vec3d(1e-9, 0.0, 0.0)), n = cross(m.dir, e);
                    const double step = 0.35, h = s.heightM;
                    const double a = (drawnGroundAt(terrain, normalized(m.dir + e * (step / r))).heightM - h) / step, b = (drawnGroundAt(terrain, normalized(m.dir + n * (step / r))).heightM - h) / step;
                    up = normalized(m.dir - e * a - n * b);
                    if (m.pose == Pose::Fallen) { // on its side, a third of its thickness in the ground
                        up = normalized(cross(up, normalized(e * std::cos(m.yaw) + n * std::sin(m.yaw))));
                        lift = 0.17 * static_cast<double>(piece.wideM) * m.scale;
                    }
                }
                one.position = m.dir * (r + s.heightM + lift);
                one.up = toFloat(up);
                one.yawRad = static_cast<float>(m.yaw);
                one.scale = static_cast<float>(m.scale);
                one.variant = static_cast<uint32_t>(places[static_cast<size_t>(m.piece)]);
                out.push_back(one);
            }
        }
    }
}

} // namespace planet
