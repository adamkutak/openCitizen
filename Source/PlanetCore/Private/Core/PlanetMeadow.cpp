#include "PlanetMeadow.h"
#include "PlanetChunkMesh.h"

#include "PlanetCubeSphere.h"
#include "PlanetNoise.h"
#include "PlanetSurface.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace planet {

const MeadowPlantHabit& habitOf(MeadowPlant plant) {
    static const MeadowPlantHabit habits[] = {
        {"mead_tussock", 0.66, 32.0, 95.0, 0.03, 0.30f, 0.85f, true, false},
        {"mead_lowherb", 0.34, 16.0, 38.0, 0.01, 0.07f, 0.26f, true, false},
        {"mead_forb", 0.58, 32.0, 75.0, 0.02, 0.24f, 0.80f, true, false},
        {"mead_blossom", 0.42, 16.0, 52.0, 0.01, 0.14f, 0.42f, true, false},
        {"mead_stalk", 0.50, 32.0, 80.0, 0.03, 0.50f, 1.15f, true, false},
        {"mead_shrub", 2.10, 64.0, 420.0, 0.06, 0.45f, 2.10f, true, false},
        {"mead_young", 6.50, 128.0, 700.0, 0.05, 0.60f, 4.20f, true, false},
        {"mead_drytuft", 0.50, 32.0, 90.0, 0.03, 0.12f, 0.48f, true, true},
        {"mead_dryshrub", 1.35, 64.0, 300.0, 0.05, 0.28f, 1.30f, true, true},
        {"mead_dryherb", 0.70, 16.0, 45.0, 0.01, 0.05f, 0.24f, true, true},
        {"mead_stick", 1.50, 32.0, 50.0, 0.02, 0.06f, 0.24f, true, true},
        {"mead_lone", 9.00, 256.0, 1800.0, 0.10, 0.55f, 3.00f, true, false},
    };
    return habits[std::min<size_t>(static_cast<size_t>(plant), static_cast<size_t>(MeadowPlant::Count) - 1)];
}

MeadowGround meadowGroundAt(const TerrainModel& terrain, const Vec3d& dir) {
    MeadowGround g;
    if (!terrain.nature() || terrain.lifeAt(dir) < 1.0) { return g; }
    const TerrainSample s = terrain.sampleAt(dir, 0.0);
    if (s.underWater() || heightAboveWaterM(s) < 0.25) { return g; }
    const double slope = terrain.slopeDegAt(dir, 6.0);
    NatureSample land = terrain.natureAt(dir, 0.0);
    land.flow = terrain.flowAt(dir, s);
    const Landform form = terrain.landformAt(dir, 2.0);
    const Climate air = terrain.climateAt(dir, s.heightM);
    g.open = (1.0 - smoothstep(26.0, 40.0, slope)) * (1.0 - std::max(form.lava * lerpd(0.5, 1.0, form.fresh) * (1.0 - lavaSoil(terrain, form, air)), 0.8 * form.cinders)) * (1.0 - smoothstep(0.05, 0.40, form.pan));
    if (g.open <= 0.0) { return g; }
    g.warm = smoothstep(-1.0, 6.0, air.temperatureC);
    g.mound = smoothstep(0.05, 0.40, form.mound);
    g.open *= (1.0 - 0.75 * form.cut) * (1.0 - 0.55 * form.scar); // (stones and silt between a stream's banks, bare soil where turf has torn)
    if (terrain.params().terrainKind == EPlanetTerrainKind::Desert) {
        g.open *= terrain.duneRoomAt(dir, land.sandM, slope);
        if (g.open <= 0.0) { return g; }
        if (terrain.nature()->duneLife > 0.0) { // (what lives in sand sits on the heap that it has caught)
            g.mound = std::max(g.mound, smoothstep(1.0, 5.0, land.sandM) * smoothstep(0.06, 0.30, gradientNoise3(dir * (terrain.radiusM() / 6.5), terrain.params().seed + 9880u)));
        }
        g.dry = 1.0;
        g.run = std::max({smoothstep(0.30, 0.58, land.flow), form.wash, 0.55 * form.swale, 0.9 * form.brook});
        g.hollow = saturate(-1.5 * form.rise) * 0.6;
        g.back = saturate(1.5 * form.rise);
        return g;
    }
    const Flora f = wildFlora(terrain, dir, s, slope, air, land.flow, 0.0);
    static const ScatterLayer forest = forestLayer();
    const double cover = scatterDensityAt(terrain, forest, dir, s, slope);
    g.turf = f.turf; g.straw = f.straw; g.heath = f.heath; g.bracken = f.bracken; g.sedge = f.sedge; g.scrub = f.scrub;
    g.hollow = std::max(saturate(-1.6 * f.rise), 0.8 * form.brook);
    g.back = saturate(1.6 * f.rise);
    const double damp = air.moisture + 0.20 * static_cast<double>(s.flowMask) - 0.12 * f.rise + 0.18 * form.brook + 0.16 * (1.0 - smoothstep(4.0, 40.0, s.bankM()));
    g.fresh = smoothstep(0.34, 0.52, damp);
    g.wet = smoothstep(0.54, 0.76, damp + 0.10 * g.hollow);
    g.dry = 1.0 - smoothstep(0.32, 0.48, air.moisture);
    g.run = std::max({form.swale, form.wash, 0.9 * form.brook});
    g.wood = smoothstep(0.30, 0.70, cover);
    g.edge = smoothstep(0.02, 0.14, cover) * (1.0 - g.wood);
    g.tilt = std::tan(slope * kPi / 180.0);
    double line = 1.0;
    if (const double band = outcropBandAt(*terrain.nature(), dir, line); band > 0.0) { g.lee = smoothstep(0.15, 0.6, band) * (1.0 - smoothstep(0.045, 0.12, std::fabs(line))); }
    return g;
}

double meadowShare(MeadowPlant plant, const MeadowGround& g, const Vec3d& at, uint32_t seed) {
    if (g.open <= 0.0) { return 0.0; }
    const uint32_t own = seed + 9500u + 13u * static_cast<uint32_t>(plant);
    // Each kind keeps company with itself: cushions of a stride or three, and drifts of them.
    const double close = gradientNoise3(at * (1.0 / 3.6), own), drift = gradientNoise3(at * (1.0 / 17.0), own + 1u), far = gradientNoise3(at * (1.0 / 74.0), own + 2u);
    const double clump = smoothstep(-0.16, 0.22, close + 0.8 * drift), stand = smoothstep(0.02, 0.34, drift + 0.6 * far + 0.25 * close);
    const double sun = 1.0 - 0.85 * g.wood, green = g.turf + 0.6 * g.sedge + 0.5 * g.bracken;
    double share = 0.0;
    switch (plant) {
    case MeadowPlant::Tussock: share = sun * ((0.80 * g.sedge + 0.55 * g.hollow * g.wet * (g.turf + g.straw)) * (0.25 + 0.75 * clump) + 0.10 * g.straw * clump * (1.0 - g.dry)); break;
    case MeadowPlant::LowHerb: share = g.fresh * sun * (0.90 * g.turf + 0.45 * g.sedge + 0.35 * g.heath) * (0.30 + 0.70 * clump); break;
    case MeadowPlant::Forb: share = sun * (g.fresh * (0.62 * green + 0.25 * g.heath) * (0.10 + 0.90 * clump) + 0.12 * g.straw * stand * (1.0 - 0.8 * g.dry) + 0.35 * g.edge * clump + 0.45 * g.lee * (0.25 + 0.75 * clump)) * (1.0 + 0.6 * g.hollow); break;
    case MeadowPlant::Blossom: share = g.fresh * sun * (0.85 * g.turf + 0.30 * g.straw) * stand * (0.35 + 0.65 * clump) * (1.0 - 0.5 * g.wet); break;
    case MeadowPlant::Stalk: share = sun * (0.55 * g.straw + 0.26 * g.turf + 0.25 * g.sedge + 0.30 * g.lee) * (0.12 + 0.88 * clump); break;
    case MeadowPlant::Shrub: share = sun * (1.0 - 0.6 * g.dry) * g.fresh * (0.62 * g.edge * (0.25 + 0.75 * clump) + 0.55 * stand * smoothstep(0.02, 0.30, far) + 0.30 * g.hollow * stand + 0.55 * g.lee * (0.15 + 0.85 * clump)); break;
    case MeadowPlant::Young: share = sun * g.fresh * (0.70 * g.edge * (0.30 + 0.70 * clump) + 0.22 * stand * smoothstep(0.05, 0.30, far)); break;
    case MeadowPlant::DryTuft: share = g.dry * (0.16 + 0.44 * clump + 0.34 * g.straw * (0.4 + 0.6 * clump) + 0.40 * g.mound + 0.45 * g.run * clump + 0.20 * g.hollow); break;
    case MeadowPlant::DryShrub: share = g.dry * (0.06 + 0.85 * g.mound * (0.3 + 0.7 * clump) + 0.62 * g.run * (0.2 + 0.8 * clump) + 0.40 * g.scrub * clump + 0.20 * stand * clump); break;
    case MeadowPlant::DryHerb: share = g.dry * (0.04 + 0.55 * stand * clump + 0.20 * g.straw * clump + 0.30 * g.run * clump + 0.22 * g.hollow * clump); break;
    case MeadowPlant::Lone: {
        // Grazing, wind and thin soil keep a slope open, and what they cannot kill stands on it: loose families of a hundred metres, a few far apart between them, none in a wet hollow.
        const double family = smoothstep(-0.05, 0.42, 0.8 * gradientNoise3(at * (1.0 / 190.0), own + 3u) + 0.45 * far + 0.35 * drift);
        const double soil = saturate(1.1 * g.turf + g.straw + 0.9 * g.heath + 0.5 * g.bracken + 0.4 * g.scrub);
        share = sun * soil * (0.035 + 0.34 * family * (0.45 + 0.55 * smoothstep(0.05, 0.30, g.tilt)) + 0.20 * g.lee + 0.10 * g.edge) * (1.0 - 0.85 * g.wet) * (1.0 - 0.7 * g.hollow * g.fresh);
        break;
    }
    default: share = 0.30 * g.edge + g.dry * (0.03 + 0.30 * g.mound + 0.40 * g.run * clump) + 0.05 * g.heath + 0.04 * green; break;
    }
    return saturate(share) * g.warm * g.open;
}

namespace {
// Its kinds ask for the same node one after another; what they find there changes over strides, not from stem to stem.
struct MeadowTile {
    static constexpr int kSide = 13;
    const void* terrain = nullptr;
    uint64_t node = 0, land = 0;
    int cells = 0;
    MeadowGround at[kSide * kSide];
    bool any = false;
};

const MeadowTile& tileOf(const TerrainModel& terrain, const NodeId& node, double edge) {
    static thread_local std::unique_ptr<MeadowTile[]> kept;
    static thread_local unsigned next = 0;
    if (!kept) { kept.reset(new MeadowTile[6]); }
    const uint64_t id = packNodeId(node), land = terrain.landSerial();
    for (int k = 0; k < 6; ++k) { if (kept[k].terrain == &terrain && kept[k].node == id && kept[k].land == land) { return kept[k]; } }
    MeadowTile& t = kept[next++ % 6u];
    t.terrain = &terrain; t.node = id; t.land = land; t.any = false;
    t.cells = std::clamp(static_cast<int>(std::lround(edge / 2.6)), 4, MeadowTile::kSide - 1);
    const NodeBounds box = nodeBounds(node);
    for (int j = 0; j <= t.cells; ++j) {
        for (int i = 0; i <= t.cells; ++i) {
            MeadowGround& g = t.at[j * MeadowTile::kSide + i];
            g = meadowGroundAt(terrain, faceUvToDirection(node.face, box.u0 + box.size * i / t.cells, box.v0 + box.size * j / t.cells));
            t.any = t.any || g.open * g.warm > 0.0;
        }
    }
    return t;
}

MeadowGround groundIn(const MeadowTile& t, double x, double y) { // (0..1 across the node)
    const double u = x * t.cells, v = y * t.cells;
    const int i = std::min(t.cells - 1, static_cast<int>(u)), j = std::min(t.cells - 1, static_cast<int>(v));
    const double a = u - i, b = v - j;
    MeadowGround out;
    static constexpr double MeadowGround::* kAll[] = {&MeadowGround::turf, &MeadowGround::straw, &MeadowGround::heath, &MeadowGround::bracken, &MeadowGround::sedge, &MeadowGround::scrub,
        &MeadowGround::fresh, &MeadowGround::wet, &MeadowGround::dry, &MeadowGround::warm, &MeadowGround::hollow, &MeadowGround::back, &MeadowGround::mound, &MeadowGround::run,
        &MeadowGround::wood, &MeadowGround::edge, &MeadowGround::lee, &MeadowGround::tilt, &MeadowGround::open};
    const MeadowGround* p = t.at + j * MeadowTile::kSide + i;
    for (const auto one : kAll) { out.*one = lerpd(lerpd(p[0].*one, p[1].*one, a), lerpd(p[MeadowTile::kSide].*one, p[MeadowTile::kSide + 1].*one, a), b); }
    return out;
}
} // namespace

void scatterMeadow(const TerrainModel& terrain, const NodeId& node, MeadowPlant plant, std::vector<ScatterInstance>& out) {
    const bool desert = terrain.params().terrainKind == EPlanetTerrainKind::Desert;
    if (!terrain.nature() || (!desert && terrain.params().terrainKind != EPlanetTerrainKind::Earthlike)) { return; }
    const MeadowPlantHabit& habit = habitOf(plant);
    if (desert ? !habit.desert : !habit.living) { return; }
    const double r = terrain.radiusM(), edge = nodeEdgeLengthM(node, r);
    const NodeBounds box = nodeBounds(node);
    // (A large node is asked in parts, so that a stride still counts.)
    const int parts = std::max(1, static_cast<int>(std::lround(edge / 32.0)));
    int level = node.level;
    for (int p = parts; p > 1; p /= 2) { ++level; }
    const int split = 1 << (level - node.level);
    const int cells = std::max(1, static_cast<int>(std::lround(edge / split / habit.spacingM)));
    const uint32_t world = terrain.params().seed;
    if (plant == MeadowPlant::Lone) {
        // So far apart, and so far out, that each asks for its own place: first by the draw, which most lose.
        const int side = std::max(1, static_cast<int>(std::lround(edge / habit.spacingM)));
        const uint64_t root = mix64(packNodeId(node) ^ mix64((static_cast<uint64_t>(world) << 32) | (kMeadowLayer + static_cast<uint32_t>(plant))));
        for (int k = 0; k < side * side; ++k) {
            uint64_t lot = mix64(root + static_cast<uint64_t>(k) * 0x9E3779B97F4A7C15ull);
            const auto draw = [&lot] { lot = mix64(lot + 1u); return hashToUnit(lot); };
            const double x = (k % side + 0.05 + 0.90 * draw()) / side, y = (k / side + 0.05 + 0.90 * draw()) / side, keep = draw(), yaw = draw(), size = draw(), mesh = draw();
            if (keep > 0.62) { continue; } // (no share is larger)
            const Vec3d dir = faceUvToDirection(node.face, box.u0 + box.size * x, box.v0 + box.size * y);
            MeadowGround most; most.turf = most.warm = most.open = most.lee = most.edge = 1.0; most.tilt = 1.0;
            if (keep >= meadowShare(plant, most, dir * r, world)) { continue; }
            const MeadowGround g = meadowGroundAt(terrain, dir);
            if (keep >= meadowShare(plant, g, dir * r, world)) { continue; }
            // (Asking the drawn patches would build one for each bush out to two kilometres.)
            const DrawnGround s = nearlyDrawnGroundAt(terrain, dir);
            if (s.wet) { continue; }
            ScatterInstance one;
            one.position = dir * (r + s.heightM); one.up = toFloat(dir); one.yawRad = static_cast<float>(yaw * 2.0 * kPi);
            one.scale = static_cast<float>(lerpd(static_cast<double>(habit.lowM), static_cast<double>(habit.highM), std::pow(size, 1.7) * lerpd(0.6, 1.0, g.lee + (1.0 - g.lee) * (1.0 - g.back))));
            const double kin = saturate(0.5 + 0.95 * gradientNoise3(dir * (r / 260.0), world + 9790u) + 0.40 * (mesh - 0.5));
            one.variant = std::min(4095u, static_cast<uint32_t>(kin * 4096.0));
            out.push_back(one);
        }
        return;
    }
    for (int py = 0; py < split; ++py) {
        for (int px = 0; px < split; ++px) {
            const Vec3d inside = faceUvToDirection(node.face, box.u0 + box.size * (px + 0.5) / split, box.v0 + box.size * (py + 0.5) / split);
            const NodeId part = split > 1 ? nodeContaining(inside, level) : node;
            const NodeBounds b = nodeBounds(part);
            const MeadowTile& tile = tileOf(terrain, part, edge / split);
            if (!tile.any) { continue; }
            const uint64_t root = mix64(packNodeId(part) ^ mix64((static_cast<uint64_t>(world) << 32) | (kMeadowLayer + static_cast<uint32_t>(plant))));
            for (int cy = 0; cy < cells; ++cy) {
                for (int cx = 0; cx < cells; ++cx) {
                    uint64_t lot = mix64(root + static_cast<uint64_t>(cy * cells + cx) * 0x9E3779B97F4A7C15ull);
                    const auto draw = [&lot] { lot = mix64(lot + 1u); return hashToUnit(lot); };
                    const double x = (cx + 0.05 + 0.90 * draw()) / cells, y = (cy + 0.05 + 0.90 * draw()) / cells, keep = draw(), yaw = draw(), size = draw(), mesh = draw();
                    const MeadowGround g = groundIn(tile, x, y);
                    const Vec3d dir = faceUvToDirection(part.face, b.u0 + b.size * x, b.v0 + b.size * y);
                    if (keep >= meadowShare(plant, g, dir * r, world)) { continue; }
                    const DrawnGround s = drawnGroundAt(terrain, dir);
                    if (s.wet) { continue; }
                    // Many small ones and few tall; the tallest where there is water, the lowest on dry backs.
                    const bool woody = plant == MeadowPlant::Shrub || plant == MeadowPlant::Young || plant == MeadowPlant::DryShrub;
                    const double fed = saturate(0.55 + 0.35 * g.hollow + 0.35 * g.run + 0.20 * g.edge + 0.35 * g.lee - 0.30 * g.back);
                    const double grown = std::pow(size, woody ? 2.0 : 1.25) * lerpd(0.55, 1.0, fed);
                    // Neighbours are mostly of one kind: a drift has its own, strangers stand among them.
                    const double kin = saturate(0.5 + 0.95 * gradientNoise3(dir * (r / 21.0), world + 9700u + static_cast<uint32_t>(plant)) + 0.45 * (mesh - 0.5));
                    ScatterInstance one;
                    one.position = dir * (r + s.heightM);
                    one.up = toFloat(dir);
                    one.yawRad = static_cast<float>(yaw * 2.0 * kPi);
                    one.scale = static_cast<float>(lerpd(static_cast<double>(habit.lowM), static_cast<double>(habit.highM), grown));
                    one.variant = std::min(4095u, static_cast<uint32_t>(kin * 4096.0));
                    out.push_back(one);
                }
            }
        }
    }
}

} // namespace planet
