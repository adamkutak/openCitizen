// The country away from everything built: the baked map (PlanetNature.h) and what is finer than it.
// Part of PlanetTerrain.cpp, whose noise it uses. Near a site the older terrain stands untouched.

struct TerrainModel::Wild {
    struct Guard { Vec3d dir; double nearChord2, farChord2; double nearM, farM; };
    std::shared_ptr<const NatureMap> map;
    std::shared_ptr<const DuneTiles> dunes; // null: this world makes its dunes from waves
    NatureParams p;
    std::shared_ptr<const Hydrology> rivers;
    std::unique_ptr<const CreekTree> creeks; // where the tide drains a sheltered shore
    std::vector<Guard> guards;
    Neighbours near;
    std::vector<Guard> homes; // everything built, for nearHillsAt
    Neighbours homesNear;
    double lowM = 0.0, highM = 0.0;
    uint64_t serial = 0; // (which land an answer kept below belongs to)

    // One point of the ground asks for the map several times over: its height, its climate, its soil, its snow. Each worker
    // therefore keeps its last few answers. They are the same numbers, so nothing depends on who asked first.
    NatureSample mapAt(const Vec3d& dir, double minWavelengthM, Vec3d& bent) const {
        // (Below some length neither the wander nor the map has anything finer to give, and every asker gets the same.)
        if (minWavelengthM < 0.38 * map->cellM()) { minWavelengthM = 0.0; }
        struct Kept { Vec3d dir, bent; double wave = -1.0; uint64_t serial = 0; NatureSample land; };
        thread_local Kept kept[4];
        thread_local unsigned next = 0;
        for (const Kept& k : kept) {
            if (k.serial == serial && k.wave == minWavelengthM && k.dir.x == dir.x && k.dir.y == dir.y && k.dir.z == dir.z) { bent = k.bent; return k.land; }
        }
        Kept& k = kept[next++ & 3u];
        k.dir = dir; k.wave = minWavelengthM; k.serial = serial;
        k.bent = natureBend(dir, p.radiusM, map->cellM(), p.seed, minWavelengthM);
        k.land = map->at(k.bent, minWavelengthM, p.evenSeabed > 0.0 && p.sea);
        if (p.greatDunes > 0.0 && k.land.sandM > 0.3) {
            // The map lays sand by the height of a whole region, up the mountainsides in it too, and dunes on those look like corduroy.
            // What lies there counts as rock: just as high, but with its own ledges and gullies.
            // (By how steep the country is as a whole: the slope of the place itself changes within some metres, and with it stood or fell a crest of 60 m.)
            const double up = p.greatDunes * (1.0 - (1.0 - smoothstep(0.07, 0.17, k.land.rugged)) * (1.0 - smoothstep(0.16, 0.42, length(k.land.uphill))));
            k.land.heightM += 0.75 * k.land.sandM * up;
            k.land.sandM *= 1.0 - up;
            k.land.sandy = 1.0 - up;
        }
        bent = k.bent;
        return k.land;
    }
};

namespace {

// Bedrock parts along three sets of joints, so its blocks are boxes, not cells: rows of unequal beds, each bed cut at its own places.
// Every block stands proud or sunk and its face leans about the common dip; here and there the joint between two stands open.
// finest: the shortest wave that will be drawn, in blocks. The side of a block is upright, and drawn aslant by a grid it comes out as
// a zigzag of cells: so across a joint one block goes over into the next within such a wave. (First between beds, then between
// the rows of a bed, then along a row, so that nothing jumps where three of them meet.) A cleft narrower than some waves is left
// to the picture of the ground, which is finer than its mesh.
double jointedBlocks(const Vec3d& at, const Vec3d& dip, uint64_t seed, double finest, double clefts = 1.0) {
    if (finest > 0.0) { clefts *= smoothstep(1.2, 3.0, 0.15 / finest); }
    const double soft = std::min(0.9 * finest, 0.3);
    const auto lot = [](uint64_t id, int from) { return static_cast<double>((id >> from) & 2047u) / 2047.0 - 0.5; };
    // The value on one slab of a row of unequal ones, or between two of them. (inside: slab number, its middle, how near its edge.)
    const auto across = [&](double x, uint64_t row, const auto& inside) {
        const auto cut = [&](double n) { return n + 0.62 * lot(mix64(row ^ (static_cast<uint64_t>(static_cast<int64_t>(n)) * 0x9E3779B97F4A7C15ull)), 7); };
        double n = std::floor(x), a = cut(n), b = cut(n + 1.0);
        if (x < a) { b = a; n -= 1.0; a = cut(n); }
        else if (x >= b) { a = b; n += 1.0; b = cut(n + 1.0); }
        const bool low = x - a < b - x;
        const double edge = low ? x - a : b - x, here = inside(n, 0.5 * (a + b), edge);
        if (edge >= soft) { return here; }
        const double there = low ? inside(n - 1.0, 0.5 * (cut(n - 1.0) + a), edge) : inside(n + 1.0, 0.5 * (b + cut(n + 2.0)), edge);
        return lerpd(there, here, smoothstep(-1.0, 1.0, edge / soft));
    };
    const auto number = [](double k) { return static_cast<uint64_t>(static_cast<int64_t>(k)); };
    return across(at.z, seed, [&](double bed, double bedMiddle, double bedEdge) {
        const uint64_t inBed = mix64(seed ^ (number(bed) * 0xC2B2AE3D27D4EB4Full));
        const double y = at.y + 3.0 * lot(inBed, 20);
        return across(y, inBed, [&](double row, double rowMiddle, double rowEdge) {
            const uint64_t inRow = mix64(inBed ^ (number(row) * 0x165667B19E3779F9ull));
            const double x = at.x + 3.0 * lot(inRow, 20);
            return across(x, inRow, [&](double block, double middle, double blockEdge) {
                const uint64_t id = mix64(inRow ^ (number(block) * 0x27D4EB2F165667C5ull));
                const Vec3d apart(x - middle, y - rowMiddle, at.z - bedMiddle);
                const double face = 0.85 * lot(id, 0) + dot(apart, dip + Vec3d(lot(id, 11), lot(id, 22), lot(id, 33)) * 0.55);
                if (clefts <= 0.0) { return face; }
                // Most joints are closed and show as a step alone; some are open clefts, more of them along the beds than across.
                const auto cleft = [&](double edge, double chance) { return smoothstep(0.30 - chance, 0.46 - chance, lot(mix64(id ^ 77u), 5)) * (1.0 - smoothstep(0.0, 0.075, edge)); };
                const double open = std::max(cleft(bedEdge, 0.16), std::max(cleft(rowEdge, 0.02), cleft(blockEdge, 0.0)));
                return lerpd(face, face * 0.4 - 0.30, open * clefts);
            });
        });
    });
}

// Rock where it stands bare and steep, broken along its joints into blocks of 15, 6 and 2.4 m, each proud or sunk: h with them on it, as strong as rocky says.
double jointedRockAt(const NatureParams& n, const Vec3d& unitDir, double minWavelengthM, double rocky, double h) {
    const double r = n.radiusM;
    // (One turn for the whole world: over a region the joints keep their bearing, and elsewhere they meet the ground otherwise.)
    const Vec3d a(0.8138, 0.4698, 0.3420), b(-0.5438, 0.8232, 0.1632), c = cross(a, b);
    const Vec3d q = bentDirection(bentDirection(unitDir, r, 60.0, 5.0, n.seed + 24530u), r, 14.0, 1.5, n.seed + 24531u) * r;
    const Vec3d turned(dot(q, a), dot(q, b), dot(q, c)), dip(0.30, -0.22, 0.12);
    double wide = 15.0;
    for (int i = 0; i < 3; ++i, wide *= 0.40) {
        const double weight = terrainOctaveWeight(wide * 0.6, minWavelengthM);
        if (weight <= 0.0) { break; }
        // Longer along the beds than across them. In places the rock is whole, in others it falls apart.
        const double loose = smoothstep(-0.28, 0.34, gradientNoise3(unitDir * (r / (4.2 * wide)), octaveSeed(n.seed + 24550u, i)));
        const Vec3d wander(gradientNoise3(unitDir * (r / (1.7 * wide)), octaveSeed(n.seed + 24560u, i)), 0.0, gradientNoise3(unitDir * (r / (1.7 * wide)), octaveSeed(n.seed + 24570u, i)));
        h += rocky * weight * loose * wide * (i == 0 ? 0.26 : 0.24) * jointedBlocks(wander * 0.34 + Vec3d(turned.x / (1.5 * wide), turned.y / wide, turned.z / (0.75 * wide)), dip, octaveSeed(n.seed + 24540u, i), minWavelengthM / (0.75 * wide), i == 0 ? 0.35 : 0.8);
    }
    return h;
}

// Ground that has stood long in flat layers breaks along them: a bench, a cliff, a slope of rubble, a bench.
// Below some strength a thing is not worth its cost; it must have come to nothing there, or the threshold shows as a step.
double worth(double strength) { return strength * smoothstep(0.02, 0.07, strength); }

double benches(const NatureParams& n, const Vec3d& dir, double h, double hard, double slope, double minWavelengthM) {
    const double r = n.radiusM, step = n.strataStepM;
    // From one step to the next along the ground, against the finest the asking grid can carry. Steps closer than that would come
    // out as rows of torn dashes, so they are gone by then; and no riser is narrower than some three cells of the grid.
    const double apart = step / std::max(slope, 0.05), carried = minWavelengthM > 0.0 ? apart / minWavelengthM : 1.0e9;
    const double seen = terrainOctaveWeight(step * 1.6, minWavelengthM) * (n.strataFinest > 0.0 ? smoothstep(n.strataFinest, 2.2 * n.strataFinest, carried) : 1.0);
    double share = hard * smoothstep(0.025, 0.11, slope) * seen;
    if (share <= 0.0) { return h; }
    // The wall stands forward in buttresses and back in alcoves; close to, it parts along upright joints into prows and
    // fins with flat faces. (The joints are asked for on the round globe, not at the ground's height: so they stand upright.)
    double joints = 0.10 + 0.34 * terrainOctaveWeight(120.0, minWavelengthM) * gradientNoise3(dir * (r / 340.0), n.seed + 24020u)
                  + 0.12 * terrainOctaveWeight(50.0, minWavelengthM) * gradientNoise3(dir * (r / 105.0), n.seed + 24021u);
    const double wall = gradientNoise3(dir * (r / 1300.0), n.seed + 24010u);
    const double cut = smoothstep(-0.20, 0.25, wall) * smoothstep(0.10, 0.30, slope); // (a wall fallen to a ramp shows no joints: they would draw a maze on it)
    // (In metres along the ground, so that the wall keeps its thickness where the land lies flatter.)
    const double perMetre = clampd(slope, 0.05, 0.6) / step;
    double wide = 58.0;
    const Vec3d at = bentDirection(dir, r, 170.0, 9.0, n.seed + 24022u) * r;
    for (int i = 0; i < 3; ++i, wide *= 0.34) {
        const double fine = terrainOctaveWeight(wide * 0.6, minWavelengthM);
        if (fine <= 0.0 || cut <= 0.0) { break; }
        joints += cut * fine * perMetre * wide * (i == 0 ? 0.85 : 0.60) * jointedBlocks(Vec3d(dot(at, Vec3d(0.8138, 0.4698, 0.3420)) / (1.6 * wide), dot(at, Vec3d(-0.5438, 0.8232, 0.1632)) / wide,
                                  dot(at, Vec3d(-0.2049, -0.3188, 0.9254)) / wide), Vec3d(0.5, 0.3, -0.4), octaveSeed(n.seed + 24025u, i), minWavelengthM / wide, 0.25);
    }
    const double z = (h + 160.0 * gradientNoise3(dir * (r / 90000.0), n.seed + 21500u)) / step;
    const double band = std::floor(z), q = z - band;
    const double lot = hashToUnit(mix64(static_cast<uint64_t>(static_cast<int64_t>(band)) + n.seed));
    // How sheer: whole walls in one place, broken into a stair of ledges in another.
    const double sheer = smoothstep(-0.25, 0.30, wall + 0.35 * (lot - 0.5));
    // Few beds are strong all the way along: a ledge runs out, and another begins higher up. (Every bed whole and level round a
    // whole mountain is a flight of stairs.)
    if (n.strataBroken > 0.0) {
        const double holds = smoothstep(-0.02, 0.22, gradientNoise3(dir * (r / 900.0), octaveSeed(n.seed + 24030u, static_cast<int>(static_cast<int64_t>(band) & 1023)))
                                                    + 0.5 * gradientNoise3(dir * (r / 310.0), octaveSeed(n.seed + 25030u, static_cast<int>(static_cast<int64_t>(band) & 1023))));
        share *= lerpd(1.0, holds, n.strataBroken) * smoothstep(0.0, 0.05, q) * (1.0 - smoothstep(0.95, 1.0, q));
    }
    const double half = std::max(lerpd(0.17, 0.035, sheer), n.strataFinest > 0.0 ? std::min(0.40, 0.75 / carried) : 0.0), middle = clampd(0.36 + 0.10 * lot + joints, 0.06 + half, 0.80 - half);
    const double cliff = smoothstep(middle - half, middle + half, q);
    const double tall = lerpd(0.42, 0.80, lot);
    double g = lerpd(q, cliff, tall);
    // Rubble leans against the foot of the cliff, two or three thin beds stand out of its face.
    const double beds = terrainOctaveWeight(step * 0.35, minWavelengthM);
    if (beds > 0.0) { g += beds * 0.018 * std::sin(q * 2.0 * kPi * 7.0 + 3.0 * lot) * smoothstep(0.02, 0.2, slope)
                                   * smoothstep(0.0, 0.12, q) * (1.0 - smoothstep(0.88, 1.0, q)); } // (nothing where one band meets the next)
    return lerpd(h, h + (g - q) * step, share);
}

} // namespace

#include "PlanetLandforms.inl"

uint64_t TerrainModel::landSerial() const { return Nature ? Nature->serial : 0; }

double TerrainModel::wildAt(const Vec3d& unitDir) const {
    if (!Nature) { return 0.0; }
    double share = 1.0;
    for (const uint16_t k : Nature->near.at(unitDir)) {
        const Wild::Guard& g = Nature->guards[k];
        const Vec3d apart = unitDir - g.dir;
        const double chord2 = dot(apart, apart);
        if (chord2 >= g.farChord2) { continue; }
        if (chord2 <= g.nearChord2) { return 0.0; }
        share = std::min(share, smoothstep(g.nearM, g.farM, std::sqrt(chord2) * Params.radiusM));
    }
    return share;
}

double TerrainModel::lifeAt(const Vec3d& unitDir) const {
    const double wild = wildAt(unitDir);
    if (!Nature || Nature->p.lifeToTowns <= 0.0 || wild >= 1.0) { return wild; }
    for (const Site& site : Sites) {
        if (!site.terraceField.rim) { continue; }
        if (const double d = length(unitDir - site.dir) * Params.radiusM; d < 8000.0) {
            const double R0 = Params.radiusM + site.heightM;
            if (site.terraceField.rim->outside(dot(unitDir, site.east) * R0, dot(unitDir, site.north) * R0)) { return 1.0; }
        }
    }
    return std::max(wild, 1.0 - smoothstep(0.02, 0.35, siteAt(unitDir)));
}

double TerrainModel::flowAt(const Vec3d& unitDir, const TerrainSample& sample) const {
    const double flow = natureAt(unitDir, 0.0).flow;
    return !Nature || Nature->p.lifeToTowns <= 0.0 ? flow : lerpd(static_cast<double>(sample.flowMask), flow, wildAt(unitDir));
}

double TerrainModel::fieldTreesAt(const Vec3d& unitDir) const {
    const double all = Nature ? Nature->p.townFields : 0.0;
    double chance = 0.0;
    if (all <= 0.0) { return chance; }
    for (const Site& site : Sites) {
        if (site.gradeMode == ESiteGradeMode::TerracedCityField && !site.terraceField.weights.empty()) { continue; }
        const double R = Params.radiusM, d = length(unitDir - site.dir) * R, own = site.radiusM + 0.4 * site.blendM, strip = clampd(0.5 * site.radiusM, 25.0, 60.0), clear = own + 2.0 * strip;
        const double fields = all * (site.radiusM >= 100.0 ? 1.0 : 0.35);
        if (d <= clear || d >= own + 2.0 * fields) { continue; }
        // A field is no bare ring: a tree was left here and there, and hedges, broken by gaps, run along old boundaries.
        const double line = std::fabs(gradientNoise3(unitDir * (R / 330.0), 8811u)), kept = smoothstep(0.02, 0.16, gradientNoise3(unitDir * (R / 190.0), 8812u));
        chance = std::max(chance, (0.012 + 0.40 * kept * (1.0 - smoothstep(0.012, 0.034, line))) * smoothstep(clear, clear + 25.0, d));
    }
    return chance;
}

double TerrainModel::woodsClearOfTownAt(const Vec3d& unitDir) const {
    double open = 1.0;
    for (const Site& site : Sites) {
        const double d = length(unitDir - site.dir) * Params.radiusM;
        if (site.gradeMode == ESiteGradeMode::TerracedCityField && !site.terraceField.weights.empty()) {
            // (A city's outline is no circle: it is felt for all round, near and farther.)
            const double reach = site.terraceMaxReachM > 0.0 ? site.terraceMaxReachM : site.radiusM + 1.20 * site.blendM;
            if (d > reach + 270.0) { continue; }
            const double R0 = Params.radiusM + site.heightM, e = dot(unitDir, site.east) * R0, n = dot(unitDir, site.north) * R0;
            int close = 0;
            double near = 0.0;
            for (int i = 0; i < 25; ++i) {
                const double turn = i * kPi / 4.0, away = i == 24 ? 0.0 : i < 8 ? 60.0 : i < 16 ? 115.0 : 250.0, x = e + away * std::cos(turn), y = n + away * std::sin(turn);
                double floor = 0.0, mask = 0.0;
                const bool town = (sampleTerraceFieldAt(site.terraceField, x, y, floor, mask) && mask > 0.05) || (site.terraceField.rim && site.terraceField.rim->outside(x, y));
                if (town && away < 100.0) { ++close; }
                else if (town) { near += away < 200.0 ? 1.0 : 0.5; }
            }
            open = std::min(open, close > 0 ? 0.0 : 1.0 - std::min(near, 4.0) / 4.0);
            if (site.terraceField.rim) { open = std::min(open, smoothstep(150.0, 240.0, site.terraceField.rim->toQuietPlace(e, n))); }
            continue;
        }
        const double own = site.radiusM + 0.4 * site.blendM, strip = clampd(0.5 * site.radiusM, 25.0, 60.0);
        if (d < own + 2.0 * strip) { open = std::min(open, smoothstep(own + strip, own + 2.0 * strip, d)); }
        // People keep land open where they live: from the pad one looks over fields to the hills, not at a wall of trees. The edge comes and goes, and groves were left standing. (A single pad has a third of it.)
        const double fields = Nature ? Nature->p.townFields * (site.radiusM >= 100.0 ? 1.0 : 0.35) : 0.0;
        if (fields > 0.0 && d < own + 2.0 * fields) {
            const double R = Params.radiusM;
            const double edge = own + fields * (1.0 + 0.55 * gradientNoise3(unitDir * (R / 460.0), 8801u) + 0.32 * gradientNoise3(unitDir * (R / 170.0), 8802u) + 0.14 * gradientNoise3(unitDir * (R / 62.0), 8804u));
            const double field = smoothstep(edge - 45.0, edge + 45.0, d), grove = smoothstep(0.24, 0.34, gradientNoise3(unitDir * (R / 240.0), 8803u)) * smoothstep(own + 2.0 * strip, own + 2.0 * strip + 60.0, d);
            open = std::min(open, std::max(field, grove));
        }
    }
    return open;
}

std::shared_ptr<const Hydrology> TerrainModel::layRivers(const NatureMap& map, double radiusM, uint32_t seed, bool priorRivers, double loops) {
    HydrologyParams water;
    water.radiusM = radiusM;
    water.seed = seed;
    water.cellsPerFace = static_cast<int>(clampd(std::round(radiusM * (kPi / 2.0) / 1000.0), 24.0, 1024.0));
    water.naturalCellM = map.cellM();
    water.squareCourse = priorRivers;
    water.loops = priorRivers ? 0.0 : loops;
    auto rivers = std::make_shared<Hydrology>();
    rivers->configure(water);
    rivers->restore(map.reaches());
    return rivers;
}

void TerrainModel::setNature(std::shared_ptr<const NatureMap> map, const NatureParams& params, std::shared_ptr<const Hydrology> rivers) {
    if (!map || !map->fits(Params.radiusM)) { return; }
    auto wild = std::make_shared<Wild>();
    wild->map = std::move(map);
    wild->p = params;
    wild->p.radiusM = Params.radiusM;
    if (params.tiledDunes) { // .../Stamps/<world>/<world>.pnat -> .../Stamps/Dunes/dunes.pdune
        const std::string& from = wild->map->path();
        const size_t file = from.find_last_of("/\\"), folder = file == std::string::npos || file == 0 ? file : from.find_last_of("/\\", file - 1);
        if (folder != std::string::npos) { wild->dunes = DuneTiles::load(from.substr(0, folder + 1) + (params.greatDunes > 0.0 ? params.flats > 0.0 ? "Dunes/crests2.pdune" : "Dunes/crests.pdune" : "Dunes/dunes.pdune")); }
    }
    const auto guard = [&](const Vec3d& dir, double reachM, double easeM) {
        const double r = Params.radiusM, far = reachM + easeM;
        wild->guards.push_back({dir, (reachM / r) * (reachM / r), (far / r) * (far / r), reachM, far});
    };
    for (const Site& site : Sites) {
        const double reach = std::max(site.terraceMaxReachM, site.radiusM + site.blendM * 1.25);
        if (Vec3d then; chartAt(site.dir, then) > 0.0) { continue; } // its chart keeps it
        guard(site.dir, reach + kChartClearM, kChartEaseM);
    }
    if (isArdenSurvey(Params) && !Built) { guard(kArdenValley, 26000.0, 24000.0); }
    // (Where the world has grown, the older land reaches exactly as far as its charts.)
    if (Built) { for (const Charts::Chart& c : Built->list) { guard(c.dir, c.nearM, c.farM - c.nearM); } }
    for (size_t g = 0; g < wild->guards.size(); ++g) { wild->near.add(wild->guards[g].dir, wild->guards[g].farM / Params.radiusM, g); }
    if (params.nearHills > 0.0 && isArdenSurvey(Params)) {
        for (const auto& place : kArdenPlaces) {
            // (The margin beyond the last thing built: a town's paths and pads, the ships' way in.)
            const Vec3d dir = normalized(Vec3d(place.x, place.y, place.z));
            const double nearM = place.reachM + (place.reachM > 3000.0 ? 250.0 : 350.0), farM = nearM + (place.reachM > 3000.0 || place.reachM > 180.0 ? 3600.0 : 2200.0);
            wild->homes.push_back({dir, 0.0, 0.0, nearM, farM});
            wild->homesNear.add(dir, 1.4 * farM / Params.radiusM, wild->homes.size() - 1);
        }
    }
    if (params.shores > 0.0 && params.sea) { wild->creeks = std::make_unique<const CreekTree>(Params.radiusM, params.seed + 27620u, 620.0, [map = wild->map](const Vec3d& at) { return map->at(at, 300.0).heightM; }); }
    wild->rivers = rivers && rivers->laidFor(Params.radiusM, Params.seed, params.priorRivers, params.priorRivers ? 0.0 : params.riverLoops) ? std::move(rivers) : layRivers(*wild->map, Params.radiusM, Params.seed, params.priorRivers, params.riverLoops);
    const double spare = 420.0 + params.draaM + params.duneM;
    wild->lowM = wild->map->lowestM() - spare - (params.canyons > 0.0 ? params.canyonM : 0.0);
    wild->highM = wild->map->highestM() + spare;
    MinHeightM = std::min(MinHeightM, wild->lowM);
    MaxHeightM = std::max(MaxHeightM, wild->highM);
    static std::atomic<uint64_t> lands{0};
    wild->serial = ++lands;
    Nature = std::move(wild);
}

double TerrainModel::canyonRegion(const Vec3d& dir, const NatureSample& m) const {
    const NatureParams& n = Nature->p;
    return regionOf(n, dir, n.canyons, 27601u) * (1.0 - smoothstep(14.0, 45.0, m.sandM)) * (1.0 - smoothstep(0.10, 0.24, m.rugged));
}

TerrainModel::Land TerrainModel::wildLandAt(const Vec3d& unitDir, double minWavelengthM, NatureSample& m, Vec3d& bent, bool evenGullies, bool evenCrests) const {
    const TerrainParams& p = Params;
    const NatureParams& n = Nature->p;
    const double r = p.radiusM;
    // The map's own grid must never show: it is read through a gentle wander, and the rivers with it.
    m = Nature->mapAt(unitDir, minWavelengthM, bent);

    Land land;
    double h = m.heightM;
    const bool sea = n.sea;
    NatureMap::Crest edge;
    if (n.crestM > 0.0) {
        const double sharp = smoothstep(0.05, 0.16, m.rugged) * (1.0 - smoothstep(4.0, 45.0, m.sandM)) * (evenCrests ? 1.0 : terrainOctaveWeight(1.6 * n.crestM, minWavelengthM)) * (sea ? smoothstep(20.0, 120.0, h) : 1.0);
        if (sharp > 0.0) {
            edge = Nature->map->crestAt(bent, n.crestM, std::max(1.5, (evenCrests ? n.evenCrests : 1.5) * minWavelengthM)); // (rounder and rounder until nothing is left of it: no weight is needed)
            h += sharp * edge.liftM;
            edge.sure = saturate(8.0 * edge.sure * sharp);
            if (edge.sure > 0.0) {
                // (Both sides must be equally steep where they meet: what the map's own curve still leans across the edge is taken out.)
                const Vec3d across = normalized(edge.uphill);
                m.uphill = m.uphill - across * (dot(m.uphill, across) * edge.sure * (1.0 - smoothstep(0.0, 90.0, edge.offM))) + edge.uphill * sharp;
                // An edge is no roof: it drops to saddles, where the ice of two valleys met, and stands up in teeth between them.
                const double line = edge.sure * (1.0 - smoothstep(0.0, 0.85 * n.crestM, edge.offM));
                if (line > 0.0) {
                    double wide = 1.9 * n.crestM, much = 0.17;
                    for (int i = 0; i < 4; ++i, wide *= 0.42, much *= 0.92) {
                        const double weight = terrainOctaveWeight(0.6 * wide, minWavelengthM);
                        if (weight <= 0.0) { break; }
                        const double tooth = gradientNoise3(unitDir * (r / wide), octaveSeed(n.seed + 24700u, i));
                        // (The finer ones stand closer to the line, and all of them higher where the ground beside it is steep.)
                        h += line * line * weight * much * wide * smoothstep(0.05, 0.45, length(edge.uphill)) * (i == 0 ? -1.6 * smoothstep(-0.10, 0.45, tooth) + 0.35 : 1.2 * tooth)
                             * (1.0 - smoothstep(0.0, 0.9 * wide, edge.offM));
                    }
                }
            }
        }
    }
    Landform form;
    double flanked = 0.0, calmSlope = 0.0, atCrest = 1.0, cragged = 0.0, tame = 0.0;
    const double kRibs = n.flanks; static constexpr double kSmall = 1.25, kFrom = 0.068, kTo = 0.092; // (lower hills than that have their own fine valleys, and lost by it)
    if (kRibs > 0.0 && minWavelengthM < 900.0) {
        double nearby = 0.0;
        Nature->map->ruggedAt(bent, 3000.0, 6000.0, nearby, land.within6);
        flanked = kRibs * asWasAt(n, unitDir) * smoothstep(kFrom, kTo, land.within6) * (1.0 - smoothstep(0.42, 0.62, m.flow)) * (1.0 - smoothstep(0.40, 0.80, m.alluvium)) * (1.0 - smoothstep(3.0, 20.0, m.sandM))
                * (sea ? smoothstep(12.0, 70.0, m.heightM) : 1.0) * terrainOctaveWeight(400.0, minWavelengthM);
        if (flanked > 0.0) { flanked *= faceEdgeFade(n, bent) * (1.0 - lavaRegionOf(n, unitDir)) * Nature->map->clearOfLakes(bent); } // (the dear ones last)
        land.sheer = sheerAt(*Nature->map, bent, nearby, land.within6); flanked *= 1.0 - land.sheer;
        if (flanked > 0.0) {
            const double rise = flankRise(nearby, Nature->map->formAt(bent, 3000.0).uphill), small = terrainOctaveWeight(150.0, minWavelengthM) * lerpd(0.45, 0.70, 1.0 - smoothstep(0.28, 0.42, rise)); tame = 1.0 - smoothstep(0.20, 0.27, rise); // (low hills need their third order to be more than domes; on high flanks it only bares rock)
            Lie broad; Vec3d up;
            double lie = flankedAt(*Nature->map, n, bent, 2, rise, &broad); up = broad.up; double foot = broad.foot;
            if (small > 0.0) { Lie finer; const double ribs = flankedAt(*Nature->map, n, bent, 3, std::min(0.60, kSmall * rise), &finer); lie = lerpd(lie, ribs, small); up = up * (1.0 - small) + finer.up * small; foot = lerpd(foot, std::min(foot, finer.foot), small); broad.crest = lerpd(broad.crest, finer.crest, small); }
            lie += broad.crag; cragged = smoothstep(3.0, 12.0, broad.crag); // (rock that stands is broken along its joints)
            // (The rivers are beds as well, and the net of the side valleys knows nothing of the small ones: a flank stood two hundred metres over a brook, and the brook's own cut was a chasm.)
            const double bluff = bluffAt(n, unitDir);
            double off = 0.0; const double most = Nature->rivers->riseFrom(bent, std::max(0.30, 1.25 * rise), 85.0 * bluff * smoothstep(0.12, 0.40, rise), off, lie + 30.0), over = lie - most;
            if (over > -30.0) { cragged = std::max(cragged, smoothstep(0.25, 0.75, bluff) * smoothstep(0.16, 0.34, rise) * smoothstep(-20.0, 5.0, over) * (1.0 - smoothstep(140.0, 260.0, off))); const double low = std::min(lie, most), round = 6.0; lie = low - round * std::log(1.0 + std::exp(-std::fabs(over) / round)); foot = std::min(foot, lerpd(1.0, smoothstep(0.0, 180.0, off), smoothstep(-30.0, 0.0, over))); }
            h = lerpd(h, lie, flanked);
            m.uphill = m.uphill * (1.0 - flanked) + up * flanked;
            edge.sure *= 1.0 - flanked;
            // (What asks how steep the land is - broken rock, gullies, scree - must not hear of it from one stride to the next: each stood as a step along the foot of every flank.)
            calmSlope = rise * foot; atCrest = lerpd(1.0, broad.crest, flanked);
            form.flanked = flanked;
        }
    }
    double slope = lerpd(length(m.uphill), calmSlope, flanked);
    const double above = sea ? h : h - Nature->map->lowestM();
    const double dry = sea ? smoothstep(0.5, 45.0, h) : 1.0;
    const double bed = smoothstep(0.42, 0.72, m.flow);           // floors of real valleys
    const double sanded = smoothstep(4.0, 45.0, m.sandM);
    const double bare = (1.0 - 0.85 * m.alluvium) * (1.0 - sanded);

    // Gullies and spurs down every slope, each size following the shape the coarser ones left.
    double carved = 0.0, crest = 0.0;
    Vec3d uphill = m.uphill;
    const double steepShare = smoothstep(0.03, 0.22, slope) * dry * (1.0 - sanded) * (1.0 - 0.6 * m.alluvium);
    if (steepShare > 0.0) {
        double wavelength = n.gullyWavelengthM;
        static constexpr double kLess = 0.0, kFine = 0.0, kTame = 0.6; // (gullies run down gentle hills as before; on steep ones they only bare rock)
        for (int i = 0; i < 5; ++i) {
            const double weight = terrainOctaveWeight(wavelength * 0.22, minWavelengthM);
            const double plain = evenGullies && weight < 1.0 ? std::max(weight, terrainOctaveWeight(wavelength * 0.80, minWavelengthM)) : weight; // (as waves without their sharp ribs)
            if (weight <= 0.0 && !evenGullies) { break; }
            const Vec3d across = cross(unitDir, uphill);
            const double steepness = length(across);
            const Vec3d wave = across * (1.35 / (steepness + 0.12));
            if (weight < 1.0 && evenGullies) {
                // What this size takes off the land on average where nothing of it is drawn. (Measured over all Arden: ribs = .91 waves - .183, and the waves' mean by how level the ground lies.)
                const double level = gullyAgreement(wave), most = n.gullyDepth * wavelength * std::min(0.9, steepness) * steepShare * (1.0 - edge.sure * (1.0 - smoothstep(0.0, 0.30 * wavelength, edge.offM)));
                carved += most * (1.0 - plain) * (0.91 * std::min(1.0, 1.18 * level * level * level) - 0.183 - level);
                if (plain <= 0.0) { wavelength *= 0.5; continue; }
            }
            const Vec3d wander = bentDirection(unitDir, r, wavelength * 1.7, wavelength * 0.24, octaveSeed(n.seed + 24100u, i));
            const GullySample g = gullyWaves(wander * (r / wavelength), wave, octaveSeed(n.seed + 24200u, i));
            const double agreement = gullyAgreement(wave);
            const double low = saturate(0.5 - 0.5 * g.value);
            const double root = (std::sqrt(low + 0.004) - 0.0632455532) / 0.9387524488;
            const double pinched = lerpd(g.value, 1.0 - 2.0 * root, 0.55); // sharp ribs, round floors
            // (The gullies of the two sides do not meet: each size of them runs out before the edge.)
            const double ends = 1.0 - edge.sure * (1.0 - smoothstep(0.0, 0.30 * wavelength, edge.offM));
            const double amplitude = n.gullyDepth * wavelength * std::min(0.9, steepness) * weight * steepShare * ends;
            carved += lerpd(1.0, lerpd(i < 2 ? kLess : kFine, kTame, tame), flanked * (1.0 - cragged)) * amplitude * (pinched - agreement);
            if (plain > weight) {
                const double more = n.gullyDepth * wavelength * std::min(0.9, steepness) * (plain - weight) * steepShare * ends;
                carved += more * (0.91 * g.value - 0.183 - agreement);
                uphill = uphill + g.change * (0.6 * more / wavelength);
            }
            uphill = uphill + g.change * (0.6 * amplitude / wavelength); // the whole of it curls the finer ones into leaves
            if (i < 3) { crest = std::max(crest, weight * smoothstep(0.35, 0.95, pinched) * steepShare); }
            wavelength *= 0.5;
        }
        h += carved * atCrest;

        // Crags: broken rock, each size sharp at its ribs, thickest along the crests.
        const double broken = worth(steepShare * smoothstep(0.16, 0.55, slope) * (0.55 + 0.45 * crest));
        if (broken > 0.0) {
            double wide = 190.0, much = 0.11, carry = 1.0;
            for (int i = 0; i < 5; ++i) {
                const double weight = terrainOctaveWeight(wide, minWavelengthM);
                if (weight <= 0.0) { break; }
                const double rib = 1.0 - std::fabs(gradientNoise3(unitDir * (r / wide) + Vec3d(3.7 * i, 1.9 * i, 5.3 * i), octaveSeed(n.seed + 24400u, i)));
                const double sharp = rib * rib;
                h += broken * weight * much * wide * carry * (sharp - 0.62);
                carry = lerpd(1.0, clampd(sharp * 1.5, 0.0, 1.3), 0.7);
                wide *= 0.47;
            }
        }
    }

    form.calmSlope = slope;
    const double formed = landformsAt(unitDir, m, minWavelengthM, form);
    h += formed;
    // Sand lies in a crater, a few times deeper than around it. It used to be laid at the map's height, and filled one of 500 m to the brim: open only where a lava
    // field had cleared the sand away, and there its edge stood as a wall of that height.
    const double bedM = n.gorgeLedges > 0.0 ? m.heightM + std::min(0.0, formed + 12.0 + 2.5 * m.sandM) : m.heightM;
    m.sandM *= 1.0 - form.aside; // (young rock, not yet drowned)
    m.hard = std::max(m.hard * (1.0 - std::max({form.lava, form.cone, form.aside})), form.mesa); // (over the whole apron: the beds' steps ended at the flow's own edge, a cut of twenty metres)

    // Down to a stride: broken blocks where rock stands bare and steep, smooth whalebacks in some regions, ribs in thin soil.
    if (terrainOctaveWeight(9.0, minWavelengthM) > 0.0 && bare * dry > 0.05) {
        const double ribs = gradientNoise3(unitDir * (r / 38.0), n.seed + 24510u);
        const double rocky = worth(bare * dry * smoothstep(0.16, 0.36, slope) * smoothstep(0.44, 0.86, length(uphill) + 0.42 * ribs)
                           * lerpd(0.30, 1.0, smoothstep(-0.30, 0.10, gradientNoise3(unitDir * (r / 2600.0), n.seed + 24520u)))) * (1.0 - flanked * (1.0 - cragged));
        if (rocky > 0.0) {
            h = jointedRockAt(n, unitDir, minWavelengthM, rocky, h);
        }
    }

    // Surveyed rock: only what is smaller than the map's valleys, only where rock shows.
    StampSample rock;
    const double outcrop = worth(n.outcropM * bare * smoothstep(0.05, 0.42, slope + 0.22 * m.hard * (1.0 - m.alluvium)) * dry);
    if (outcrop > 0.0 && hasActiveStamps() && terrainOctaveWeight(500.0, minWavelengthM) > 0.0) {
        StampEvalContext c;
        c.landness = 1.0;
        c.mountain = c.province = saturate(0.35 + slope);
        c.baseHeightM = h;
        c.latitude = std::fabs(unitDir.z);
        c.roughness = 0.6;
        c.terrainKind = static_cast<uint8_t>(p.terrainKind);
        c.hasOcean = sea;
        double broad = 0.0;
        rock = p.stampBank->evaluateAt(unitDir, r, p.seed, minWavelengthM, c, p.stampParams, 900.0, &broad);
        const double fine = rock.deltaHeightM - broad;
        h += 60.0 * std::tanh(fine / 60.0) * outcrop * 0.8 * (1.0 - 0.9 * flanked * (1.0 - cragged));
    }

    // Lowlands roll; their floors stay flat where rivers have laid them down.
    const double plain = (1.0 - smoothstep(0.05, 0.25, slope)) * dry;
    if (plain > 0.0 && n.rollM > 0.0) {
        const double lie = (1.0 - flanked) * (1.0 - bed) * (1.0 - 0.65 * m.alluvium) * (1.0 - sanded);
        h += plain * lie * n.rollM * fbmOnSphere(unitDir, r, 2300.0, 4, n.seed + 24300u, minWavelengthM);
    }
    if (m.hard > 0.0) { h = benches(n, unitDir, h, m.hard * (1.0 - flanked * (1.0 - cragged)) * (1.0 - sanded) * (1.0 - 0.7 * bed) * (1.0 - n.strataLowOnly * smoothstep(0.05, 0.12, m.rugged)), slope, minWavelengthM); }

    // The great canyons go down from there. Their floor is as level as the country is on the whole.
    if (const double region = canyonRegion(unitDir, m); region > 0.0) {
        if (const double deep = chasmAt(n, unitDir, region, minWavelengthM, form); deep > 0.0) {
            const double broad = Nature->map->formAt(bent, std::max(minWavelengthM, 12000.0)).heightM;
            h = lerpd(h, broad + 0.25 * (h - broad), region * deep) - region * deep * n.canyonM;
            m.alluvium = std::max(m.alluvium, form.floor);
        }
        m.sandM *= 1.0 - form.aside;
        m.hard = std::max(m.hard, form.canyon);
    }

    // Sand lies level over whatever is under it and is then thrown into dunes.
    double dune = 0.0;
    if (m.sandM > 0.3 && Nature->dunes) {
        // Single dunes stand on the hard ground itself; where there is more sand the hollows between them fill up too.
        const DuneLie d = dunesAt(*Nature->dunes, unitDir, r, n.seed + 28000u, m.sandM, minWavelengthM, n.flats);
        const double top = bedM + (1.0 - d.thin) * (m.sandM * 0.75 - d.levelM) + d.sandM - 0.5 * d.thin;
        const double floor = lerpd(h, bedM, 0.55 * d.thin * smoothstep(0.02, 0.6, m.sandM / 12.0)); // (wind-swept, not hilly)
        const double soft = lerpd(6.0, 1.1, d.thin), gap = top - floor;
        const double filled = gap > soft ? top : gap < -soft ? floor : floor + (gap + soft) * (gap + soft) / (4.0 * soft);
        // (Where a young crater or a flow has cleared the sand away the dunes run out toward it over its whole rim, not in its last metre.)
        h = lerpd(h, filled, smoothstep(0.3, 3.0, m.sandM / std::max(m.sandy, 1.0e-6)) * smoothstep(0.0, 1.0, m.sandy) * smoothstep(0.0, 1.0, 1.0 - form.aside)); // (over the whole hillside, not where the last of it runs out: that made walls of 40 m)
        if (gap > -soft) { rock.wearMask *= static_cast<float>(1.0 - saturate(gap / soft)); }
    } else if (m.sandM > 0.3 && p.duneAmplitudeM > 0.0) {
        TerrainParams d = p;
        d.duneAmplitudeM = n.duneM * 2.0;
        d.duneWavelengthM = n.duneWavelengthM * 1.6;
        const double deep = smoothstep(2.0, 30.0, m.sandM);
        dune = desertDunesAt(d, unitDir, deep, minWavelengthM);
        const double great = smoothstep(18.0, 80.0, m.sandM);
        if (great > 0.0 && terrainOctaveWeight(n.draaWavelengthM * 0.4, minWavelengthM) > 0.0) {
            d.duneAmplitudeM = n.draaM;
            d.duneWavelengthM = n.draaWavelengthM;
            d.seed = p.seed + 977u;
            dune += desertDunesAt(d, unitDir, great, std::max(minWavelengthM, 90.0));
        }
        const double top = bedM + m.sandM * 0.75 + dune;
        const double soft = 6.0, gap = top - h;
        const double filled = gap > soft ? top : gap < -soft ? h : h + (gap + soft) * (gap + soft) / (4.0 * soft);
        h = lerpd(h, filled, smoothstep(0.3, 3.0, m.sandM));
        if (gap > -soft) { rock.wearMask *= static_cast<float>(1.0 - saturate(gap / soft)); }
    }

    // A coast of its own: bluffs on the headlands, shelving bays between.
    if (sea) {
        double headland = h < 400.0 ? coastalCliffMask(p, unitDir, 0.0, minWavelengthM) : 0.0;
        // Only by the sea: seen over some twenty kilometres the coast lies low, and low country far inland does not.
        if (headland > 0.0 && h > 0.0) { headland *= (1.0 - smoothstep(180.0, 400.0, h)) * (1.0 - smoothstep(2.0, 18.0, Nature->map->formAt(bent, std::max(minWavelengthM, 24000.0)).heightM)); }
        // Pillars left standing in the shallows where a headland has been cut back.
        if (n.stacks > 0.0 && h < 0.0 && h > -8.0 && headland > 0.35 && terrainOctaveWeight(24.0, minWavelengthM) > 0.0) {
            const double off = smoothstep(0.35, 0.60, headland) * smoothstep(-8.0, -5.0, h) * smoothstep(0.0, -1.0, h) * smoothstep(0.02, 0.14, gradientNoise3(unitDir * (r / 1500.0), n.seed + 27530u)) * terrainOctaveWeight(24.0, minWavelengthM);
            eachNear(unitDir, r, 120.0, 0.34 * n.stacks, n.seed + 27500u, [&](const Vec3d&, uint64_t lots, double distance) {
                const double foot = 9.0 + 26.0 * lotOf(lots, 0) * lotOf(lots, 10);
                if (distance > 1.6 * foot) { return; }
                const double joints = jointedBlocks(unitDir * (r / 7.0), Vec3d(0.2, 0.1, -0.1), n.seed + 27510u, minWavelengthM / 7.0, 0.6);
                const double x = distance / foot + 0.28 * gradientNoise3(unitDir * (r / (0.8 * foot)), n.seed + 27520u) + 0.10 * joints;
                // (Broad and broken at the foot, the top never level.)
                const double up = std::pow(std::max(0.0, 1.0 - x * x), 0.42);
                h = std::max(h, lerpd(h, foot * (0.8 + 1.0 * lotOf(lots, 20)) * up + 3.0 * joints * up - 1.0, off * smoothstep(0.0, 0.25, up)));
            });
        }
        if (headland > 0.2 && h > 0.0) {
            const double seen = terrainFormWeight(210.0, minWavelengthM);
            const double x = h / (0.95 + 0.95 * (0.5 + 0.5 * gradientNoise3(unitDir * (r / 320.0), p.seed + 7915u)));
            const double tall = 58.0 + 40.0 * gradientNoise3(unitDir * (r / 950.0), p.seed + 7918u);
            h += (1.0 - std::exp(-x * x * 1.3)) * smoothstep(0.2, 0.68, headland) * tall * seen;
        } else if (std::fabs(h) < 15.0) {
            h *= lerpd(1.0, 0.30 + 0.70 * smoothstep(0.0, 15.0, std::fabs(h)), 1.0 - smoothstep(0.0, 0.2, headland));
            if (n.strand > 0.0 && h > -3.0 && h < 9.0) {
                const double low = (1.0 - smoothstep(0.0, 0.2, headland)) * smoothstep(-3.0, -1.5, h) * (1.0 - smoothstep(6.0, 9.0, h)) * (1.0 - smoothstep(0.02, 0.05, slope))
                                 * (1.0 - smoothstep(6.0, 12.0, m.heightM));
                if (low > 0.0) {
                    land.strand = low * (1.0 - smoothstep(2.0, 5.0, h));
                    h += low * strandAt(n, Nature->creeks.get(), unitDir, h, m.heightM, shelterAt(bent), minWavelengthM);
                }
            }
        }
    }

    // Low ground behind the coast stays dry: only the map says where the sea has come in.
    if (sea && m.heightM > 0.6) {
        const double held = smoothstep(0.6, 3.0, m.heightM), least = 0.9 + 0.12 * h;
        if (h < 1.0) { h = lerpd(h, std::max(least, 0.5), held); }
    }

    land.heightM = h;
    land.landness = sea ? smoothstep(0.0, 40.0, m.heightM) : 1.0;
    land.roughness = saturate(0.25 + slope * 1.2);
    land.mountain = saturate(0.75 * smoothstep(0.14, 0.58, slope) + 0.55 * smoothstep(1100.0, 2900.0, sea ? h : h - n.baseM)) * (1.0 - 0.9 * sanded);
    land.range = 0.0;
    const float keep = static_cast<float>(saturate(outcrop * 1.6));
    land.flowMask = std::max(rock.flowMask * keep, static_cast<float>(0.8 * steepShare * saturate(-carved / 14.0)));
    land.talusMask = std::max(rock.talusMask * keep, static_cast<float>(bare * (1.0 - 0.85 * flanked) * smoothstep(0.30, 0.48, slope) * (1.0 - smoothstep(0.52, 0.68, slope))));
    land.wearMask = std::max(rock.wearMask * keep, static_cast<float>(0.75 * crest * bare));
    land.strataMask = std::max(rock.strataMask * keep, static_cast<float>(m.hard * bare));
    land.stampWeight = static_cast<float>(std::max(bare, 0.02));
    (void)above;
    land.flanked = flanked;
    return land;
}

// The river's own work, narrow, since the map already holds its valley.
TerrainSample TerrainModel::sampleWild(const Vec3d& unitDir, double minWavelengthM, bool evenGullies, bool evenCrests) const {
    const TerrainParams& p = Params;
    const double r = p.radiusM;
    NatureSample m;
    Vec3d bent;
    const Land land = wildLandAt(unitDir, minWavelengthM, m, bent, evenGullies, evenCrests);
    TerrainSample s;
    s.landness = land.landness;
    s.mountain = land.mountain;
    double height = land.heightM, calm = 1.0 - 0.75 * land.strand, quiet = 1.0;
    if (Nature->p.shores > 0.0 && Nature->p.sea && std::fabs(height) < 5.6) {
        const double slope = ringSlope(unitDir, r, [&](const Vec3d& at) { NatureSample aside; Vec3d there; return wildLandAt(at, std::max(200.0, minWavelengthM), aside, there).heightM; });
        height = shoreForm(unitDir, height, slope, Nature->p.shores * (1.0 - shelterAt(bent)), minWavelengthM, quiet);
    }
    GorgeSite cuts;
    if (Nature->p.gorges > 0.0 && land.heightM > 6.0 && terrainOctaveWeight(600.0, minWavelengthM) > 0.0 && Nature->rivers->anyListedAt(bent)) { // (what follows is for the rivers listed here)
        // (The high floor the river has sawn into is hundreds of metres wide and shows from far away; it used to go with its narrow slot, and
        // the land beside a mountain river sank by 60 m where a coarser patch began.)
        const double along = gradientNoise3(unitDir * (r / 9000.0), p.seed + 8740u) + 0.4 * gradientNoise3(unitDir * (r / 2600.0), p.seed + 8741u);
        cuts.cut = smoothstep(0.30, 0.42, along + 0.46 * Nature->p.gorges + 0.5 * smoothstep(0.02, 0.10, m.rugged) - 0.25) * (1.0 - smoothstep(0.55, 0.9, m.alluvium)) * terrainOctaveWeight(600.0, minWavelengthM)
                   * smoothstep(6.0, 16.0, land.heightM) * (1.0 - smoothstep(3.0, 20.0, m.sandM)) // (no slot stands open in loose sand, nor ends at a line above the sea)
                   * (Nature->p.priorRivers ? 1.0 : smoothstep(0.020, 0.055, m.rugged)); // (and in level country there is nothing to saw into: a river there lies in its meadows)
        const bool kFloors = Nature->p.flanks > 0.0;
        if (kFloors) { cuts.floors = asWasAt(Nature->p, unitDir) * (1.0 - land.sheer);
            if (cuts.floors > 0.0) {
                // (No river keeps one width for long. Each side by itself: the two are farther apart than the finer of these.)
                const double broad = gradientNoise3(unitDir * (r / 7000.0), p.seed + 8760u) + 0.7 * gradientNoise3(unitDir * (r / 1900.0), p.seed + 8761u);
                cuts.broad = clampd(0.85 + 1.9 * broad, 0.22, 1.7);
                // What the side valleys brought down lies as a fan before their mouths; and on one side or the other an older floor stands a step higher.
                if (land.flanked > 0.0) {
                const Runoff side = runoffAt(*Nature->map, Nature->p, runoffBent(Nature->p, bent, 2), 2);
                cuts.fanM = 11.0 * (1.0 - smoothstep(20.0, 300.0, side.offM)) * smoothstep(0.5, 4.0, side.drains) * land.flanked;
                cuts.wall = bluffAt(Nature->p, unitDir) * land.flanked; // (on one stretch in three the river has cut under the high ground, and that stands as a wall)
                }
                cuts.broad *= 1.0 - 0.45 * cuts.wall;
                cuts.stepM = (1.0 - cuts.wall) * 7.0 * smoothstep(0.02, 0.12, gradientNoise3(unitDir * (r / 2600.0), p.seed + 8762u));
            } cuts.groundM = land.heightM; if (cuts.cut > 0.0 && cuts.floors > 0.0) { cuts.cut *= lerpd(1.0, gorgeCountry(Nature->p, unitDir), cuts.floors); } }
        if (cuts.cut > 0.0) {
            cuts.groundM = land.heightM;
            cuts.liftM = 54.0 * (0.5 + gradientNoise3(unitDir * (r / 5200.0), p.seed + 8742u));
            cuts.swayM = 14.0 * gradientNoise3(unitDir * (r / 75.0), p.seed + 8744u);
            cuts.jointsM = lerpd(5.0, 4.0, Nature->p.gorgeLedges) * jointedBlocks(unitDir * (r / 19.0), Vec3d(0.3, 0.2, 0.1), p.seed + 8743u, Nature->p.gorgeLedges * std::max(4.0, minWavelengthM) / 19.0, 0.4); // (a block's upright side moved the wall's foot at once, and the wall stepped by up to 20 m)
        }
    }
    cuts.waveM = minWavelengthM;
    const RiverSample river = Nature->rivers->riverAtBent(unitDir, bent, nullptr, nullptr, &cuts);
    double hw = river.halfWidthM; // (wider and narrower by turns)
    if (river.found) {
        if (!Nature->p.priorRivers) { hw = std::max(0.8, hw * river.widen); }
        else if (river.distanceM < 1400.0) { hw = std::max(0.8, hw * (1.0 + 0.26 * gradientNoise3(unitDir * (r / 240.0), p.seed + 8710u) + 0.12 * gradientNoise3(unitDir * (r / 75.0), p.seed + 8720u))); }
        s.riverMiddleM = river.distanceM; s.riverHalfM = hw; s.riverPlainHalfM = river.halfWidthM;
    }
    const double lake = Nature->map->lakeAt(bent);
    if (height > 0.0) {
        if (const double hill = hillsAt(Nature->p, unitDir, m, Nature->p.downs > 0.0 ? std::min(river.clear, river.room) : river.clear, minWavelengthM, Nature->p.flanks <= 0.0 ? 0.0 : land.within6 >= 0.0 ? land.within6 : Nature->map->at(bent, 6000.0).rugged); hill != 0.0) { static constexpr double kHill = 0.5; height += (1.0 - kHill * land.flanked) * hill * Nature->map->clearOfLakes(bent); }
    }
    if (river.openM < 0.0 && height > 2.0 && !(lake > kNoWaterM * 0.5)) { height += river.openM * smoothstep(2.0, 8.0, height) * Nature->map->clearOfLakes(bent); }
    double gorge = 0.0;
    // A river lies lowest in its valley. Where a gully or a terrace has cut deeper beside it, the floor is laid up again (gravel
    // that the river itself brought), falling away gently further out. Lake beds stay as deep as they are.
    const bool inLake = lake > kNoWaterM * 0.5, softly = Nature->p.gorgeLedges > 0.0;
    const double ownLandM = height; // (before the river laid or cut anything)
    double laidM = river.floorM; // the floor as far as it was really laid up here
    if (river.floorM > kNoWaterM * 0.5 && height > -4.0 && !(inLake && height < lake)) {
        double floorM = river.floorM, share = smoothstep(-4.0, 1.0, height); // (the sea's own bed is not the river's to fill)
        // (Far above the land beside it a river has a bank, not a plain. That plain ended 64 m high above a lake's shore, and 160 m high on a hillside
        // where the search for rivers ends. As high as the land and so much more: never steeper than the land itself.)
        if (softly) {
            floorM = std::min(floorM, std::max(river.bankM, height + river.layM));
            laidM = std::max(height, floorM);
            if (inLake) { share *= smoothstep(lake, lake + 2.0 + 0.25 * std::max(0.0, floorM - lake), height); }
        }
        const double gap = floorM - height, soft = 1.5;
        const double laid = gap > soft ? floorM : gap < -soft ? height : height + (gap + soft) * (gap + soft) / (4.0 * soft);
        height = lerpd(height, laid, share);
    }
    // Where the mesh is too coarse for a river it would come out as a string of pools: there the ground's picture draws it, at the same
    // place and as wide (riverShare in PlanetSurface). It is never made wider for a coarse mesh: that made it jump at every change of tile.
    const double carried = riverCarried(!Nature->p.priorRivers && river.cutHalfM > 0.0 ? river.cutHalfM : river.halfWidthM, minWavelengthM);
    // Where the river has sawn into its valley's floor the old floor stands above it, level, cut by a slot with steep walls.
    // (Towards a lake it runs out: cut off at the border of the lake's cell on the map it stood there as a sheer wall of 60 m.)
    const double openLand = river.gorge > 0.0 && height > 6.0 && !inLake ? (softly ? Nature->map->clearOfLakes(bent) * smoothstep(0.0, 0.30, river.gorge) : 1.0) : 0.0;
    if (openLand > 0.0) {
        // (Too narrow for the mesh, the slot closes over a river that is only painted there; one that carries water keeps it open.)
        const double open = std::max(terrainOctaveWeight(40.0, minWavelengthM), carried), slot = lerpd(1.0, river.slot, open);
        double level = lerpd(laidM, river.rimM, slot);
        // The wall goes up by beds: a riser, a ledge, the next riser, none of them quite where its neighbour is.
        if (terrainOctaveWeight(6.0, minWavelengthM) > 0.0 && river.slot > 0.02 && river.slot < 0.75) {
            const double tall = 9.0 + 5.0 * gradientNoise3(unitDir * (r / 380.0), p.seed + 8745u), rise = level - laidM;
            const double q = rise / tall + 0.5 * gradientNoise3(unitDir * (r / 60.0), p.seed + 8746u), bed = std::floor(q);
            const double hold = smoothstep(0.02, 0.10, river.slot) * (1.0 - smoothstep(0.60, 0.75, river.slot)) * terrainOctaveWeight(6.0, minWavelengthM);
            level += hold * 0.8 * tall * (bed + smoothstep(0.38, 0.62, q - bed) - q);
        }
        const double gap = level - height, soft = 3.0;
        height = lerpd(height, gap > soft ? level : gap < -soft ? height : height + (gap + soft) * (gap + soft) / (4.0 * soft), openLand);
        gorge = river.gorge * openLand;
    }
    // On a plain the river has lain at several levels, and left each as a step with its own old bends.
    if (river.benchShare > 0.0 && Nature->p.terraces > 0.0 && m.alluvium > 0.2 && gorge < 1.0 && terrainOctaveWeight(30.0, minWavelengthM) > 0.0) {
        const double flat = smoothstep(0.2, 0.6, m.alluvium) * (1.0 - gorge) * Nature->p.terraces * terrainOctaveWeight(30.0, minWavelengthM) * river.benchShare * smoothstep(-2.0, 1.0, height)
                          * (1.0 - smoothstep(0.03, 0.09, length(m.uphill)));
        if (flat > 0.0) {
            const double q = std::max(0.0, river.benchAt + 0.45 * gradientNoise3(unitDir * (r / 420.0), p.seed + 8750u) + 0.5 * gradientNoise3(unitDir * (r / 900.0), p.seed + 8751u)), band = std::floor(q);
            const double step = 1.6 + 2.6 * hashToUnit(mix64(static_cast<uint64_t>(static_cast<int64_t>(band)) + p.seed + 8752u));
            height += flat * (step * (smoothstep(0.86, 0.985, q - band) - (q - band)));
            // Scroll bars here and there, and a cut-off channel that holds water in a wet year.
            const double seen = terrainOctaveWeight(16.0, minWavelengthM);
            height += flat * seen * 0.30 * std::sin(q * 2.0 * kPi * 7.0) * smoothstep(0.0, 0.3, gradientNoise3(unitDir * (r / 700.0), p.seed + 8754u));
            const double old = std::fabs(gradientNoise3(unitDir * (r / 620.0), p.seed + 8753u) + 0.12 * gradientNoise3(unitDir * (r / 170.0), p.seed + 8755u));
            height -= flat * seen * 1.7 * (1.0 - smoothstep(0.0, 0.05, old)) * smoothstep(-0.05, 0.15, gradientNoise3(unitDir * (r / 1100.0), p.seed + 8756u));
        }
    }
    // (The river that is cut here: the nearest this mesh can hold.)
    const bool own = !Nature->p.priorRivers && river.cutHalfM > 0.0;
    const double cutM = own ? river.cutDistanceM : river.distanceM, cutHw = own ? std::max(0.8, river.cutHalfM * river.widen) : hw;
    const double depth = own ? 0.5 + 0.22 * std::pow(2.0 * river.cutHalfM, 0.75) : river.depthM;
    // Its line falls from one cell of the map to the next, and the first of them out in a lake still lies as high as the shore: the banks went on into the
    // water as a dam 600 m long. By a lake a river lies no higher than the land it runs over, and in the lake no higher than that.
    double water = own ? river.cutWaterM : river.waterHeightM;
    if (softly && inLake && water > lake) { water = lerpd(std::min(water, std::max(lake, ownLandM + 0.4)), water, Nature->map->clearOfLakes(bent)); }
    if (river.found && height > -4.0 && carried > 0.0) {
        // (Out in a lake it keeps no bed: a short bar off its mouth and no more.)
        const double drowned = softly && inLake ? smoothstep(0.3, 2.6, lake - ownLandM) * (1.0 - Nature->map->clearOfLakes(bent)) : 0.0;
        const double presence = smoothstep(water < 0.6 ? -0.3 : -4.0, 0.5, height) * carried * (1.0 - drowned);
        const double c = std::min(1300.0, 3.2 * cutHw + 70.0), d = cutM;
        const double before = height;
        // In a loop the water runs fast and deep along the outside and eats the bank; inside it lays down sand.
        const double turn = own && river.cutHalfM != river.halfWidthM ? 0.0 : river.inner * (1.0 - gorge);
        const double bar = smoothstep(0.15, 0.70, turn), eaten = smoothstep(0.15, 0.70, -turn);
        if (d <= cutHw) {
            const double across = d / cutHw;
            height = water - depth * (1.0 - across * across) * (1.0 - 0.72 * bar * across + 0.45 * eaten * across);
            calm = 0.0;
        } else if (d < c) {
            const double x = d - cutHw;
            // A cut bank on one side, a bar of gravel on the other, by turns.
            const double side = gradientNoise3(unitDir * (r / 170.0), p.seed + 8730u);
            // In a slot what has fallen from the walls lies along the foot, down into the water; the wall itself begins behind it.
            const double foot = 4.0 + 6.0 * smoothstep(-0.35, 0.40, gradientNoise3(unitDir * (r / 46.0), p.seed + 8731u) + 0.4 * side);
            const double talus = 0.42 + 0.22 * gradientNoise3(unitDir * (r / 21.0), p.seed + 8732u);
            const double rise = lerpd(lerpd(lerpd(0.045, 0.30, smoothstep(-0.2, 0.35, side)), bar > 0.0 ? 0.026 : 0.75, std::max(bar, eaten)), talus, gorge);
            // Where a bend has cut into a spur the rock stands far higher than the slot is deep. Above the slot's own wall it lies back by risers
            // and ledges; it used to go on straight up, a striped curtain of 225 m in one place.
            const double y = std::max(0.0, x - foot); const double rate = lerpd(30.0, 7.0, Nature->p.gorgeLedges); double wall = rate * y;
            if (Nature->p.gorgeLedges > 0.0 && gorge > 0.0) {
                const double sheer = 26.0 + 22.0 * gradientNoise3(unitDir * (r / 310.0), p.seed + 8747u);
                if (wall > sheer) {
                    const double back = 1.25 + 0.55 * gradientNoise3(unitDir * (r / 140.0), p.seed + 8748u), over = back * (y - sheer / rate);
                    const double tall = 14.0 + 7.0 * gradientNoise3(unitDir * (r / 420.0), p.seed + 8749u), q = over / tall + 0.6 * gradientNoise3(unitDir * (r / 90.0), p.seed + 8757u), bed = std::floor(q);
                    const double stepped = sheer + over + 0.65 * smoothstep(0.0, 0.5 * tall, over) * tall * (bed + smoothstep(0.30, 0.70, q - bed) - q);
                    wall = lerpd(wall, stepped, Nature->p.gorgeLedges);
                }
            }
            const double floor = water + 0.12 * smoothstep(0.0, 3.0, x) + rise * x + 0.0016 * x * x + gorge * wall;
            const double low = water + 0.10 * smoothstep(0.0, 3.0, x) + 0.022 * x;
            const double held = std::max(std::min(height, floor), low);
            height = lerpd(held, height, smoothstep(0.45 * c, c, d));
            calm = smoothstep(0.0, 26.0, x);
        }
        if (d < c) {
            s.waterHeightM = water - 8.0 * smoothstep(0.6 * c, c, d) - 40.0 * (1.0 - presence);
            s.riverDistanceM = d > cutHw ? d - cutHw : 0.0;
            s.riverBar = bar * presence;
        }
        height = lerpd(before, height, presence);
        // (Its sheet runs on under the banks; where they are lower than the river it must dive further.)
        if (d < c && d > cutHw + 0.35 * (c - cutHw)) { s.waterHeightM = std::min(s.waterHeightM, height - 1.0 - 6.0 * smoothstep(0.6 * c, c, d)); }
    }
    // A lake is level and drowns whatever is lower; the river through it is lost in it.
    if (lake > kNoWaterM * 0.5 && lake >= s.waterHeightM - 0.5) {
        const double up = height - lake;
        // The waves have cut a shelf: the shore runs out gently for some metres on either side.
        if (std::fabs(up) < 4.0) { height = lake + up * (0.35 + 0.65 * smoothstep(0.0, 4.0, std::fabs(up))); }
        calm = std::min(calm, smoothstep(0.0, 6.0, std::fabs(up)));
        s.waterHeightM = lake;
        s.riverDistanceM = std::max(0.0, 7.0 * up);
    }
    const double sanded = smoothstep(2.0, 14.0, m.sandM);
    const double fine = (0.35 + 0.65 * land.landness) * calm * (1.0 - 0.96 * sanded) * quiet;
    height += p.detailAmplitudeM * (0.55 + 0.7 * land.roughness + 1.6 * land.mountain) * fine *
              fbmOnSphere(unitDir, r, p.detailWavelengthM, 4, p.seed + 4000u, minWavelengthM);
    height += p.microAmplitudeM * (0.3 + 0.7 * calm) * (1.0 - 0.94 * sanded) * quiet *
              fbmOnSphere(unitDir, r, p.microWavelengthM, 3, p.seed + 4500u, minWavelengthM);
    if (s.waterHeightM > kNoWaterM * 0.5 && s.riverDistanceM > 0.0 && s.riverDistanceM < 40.0) {
        const double lip = s.waterHeightM + 0.05;
        if (height < lip && height > s.waterHeightM - 2.0) { height = lip; }
    }
    // Dry land by the map stays above the sea: the gullies by a coast end a metre over it, and the fine relief laid on them dipped below, a rash of pools behind every beach.
    if (Nature->p.sea && Nature->p.hills > 0.0 && m.heightM > 0.6 && height < 1.1 && !(s.waterHeightM > -0.5 && height < s.waterHeightM + 0.1)) {
        const double gap = 0.4 - height, soft = 0.7;
        const double laid = gap > soft ? 0.4 : height + (gap + soft) * (gap + soft) / (4.0 * soft);
        height = lerpd(height, laid, smoothstep(0.6, 3.0, m.heightM));
    }
    // In the far cold still and running water alike are ice under snow: level ground.
    if (s.waterHeightM > kNoWaterM * 0.5 && height < s.waterHeightM + 0.5) {
        const double ice = 1.0 - smoothstep(-8.5, -6.5, temperatureAt(unitDir, s.waterHeightM));
        if (ice > 0.0) {
            height = std::max(height, lerpd(height, s.waterHeightM + 0.05, ice));
            if (ice >= 1.0) { s.waterHeightM = kNoWaterM; s.riverDistanceM = 1.0e9; }
        }
    }
    // Only sites added after the country was laid reach this far.
    double siteKeep = 1.0;
    bool inPit = false;
    gradeSites(unitDir, unitDir * Params.radiusM, height, siteKeep, inPit, s.bankShare);
    if (inPit || siteKeep < 0.5) { s.waterHeightM = kNoWaterM; s.riverDistanceM = 1.0e6; }
    s.heightM = height;
    if (height < 0.0 && s.waterHeightM < 0.0 && Nature->p.sea && !inPit) { s.waterHeightM = 0.0; }
    double keep = calm * siteKeep;
    if (s.waterHeightM > kNoWaterM * 0.5) { keep *= smoothstep(0.0, 3.0, height - s.waterHeightM); }
    const float fk = static_cast<float>(saturate(keep));
    s.flowMask = land.flowMask * fk;
    s.talusMask = land.talusMask * fk;
    s.wearMask = land.wearMask * fk;
    s.strataMask = land.strataMask * fk;
    s.stampWeight = land.stampWeight * fk;
    return s;
}

TerrainSample TerrainModel::sampleBuilt(const Vec3d& unitDir, double minWavelengthM, bool drawn) const {
    Vec3d then;
    const double share = chartAt(unitDir, then);
    if (share <= 0.0) { return sampleOlder(unitDir, minWavelengthM, *this, unitDir, drawn); }
    const TerrainSample was = Built->land->sampleOlder(then, minWavelengthM, *this, unitDir, drawn);
    return share >= 1.0 ? was : passOver(was, sampleOlder(unitDir, minWavelengthM, *this, unitDir, drawn), 1.0 - share, Params.living);
}

// Judged by a point's own height, hills stopped at every sea cliff and mountain wall with a step of up to 59 m. So from a net, 500 m from knot to knot: each looks about
// itself in two rings, and what lies between is their mean. Each thread keeps those it has asked for; whoever asks, a knot gives the same answer.
double TerrainModel::nearHillsRoom(const Vec3d& unitDir) const {
    struct Kept { uint64_t of = 0, key = 0; float room = 0.0f; };
    static thread_local std::vector<Kept> kept(8192);
    const double r = Params.radiusM; const int n = static_cast<int>(r * (kPi / 2.0) / 500.0);
    const auto knot = [&](int face, int i, int j) {
        const uint64_t key = (static_cast<uint64_t>(face) << 48) | (static_cast<uint64_t>(i) << 24) | static_cast<uint64_t>(j);
        const uint64_t slot = mix64(key) & 8191u;
        if (kept[slot].of != Nature->serial || kept[slot].key != key) {
            const Vec3d at = faceUvToDirection(face, -1.0 + 2.0 * i / n, -1.0 + 2.0 * j / n), east = normalized(cross(std::fabs(at.z) < 0.9 ? Vec3d(0, 0, 1) : Vec3d(1, 0, 0), at)), north = cross(at, east);
            double land = 0.0, steep = 0.0;
            for (int q = 0; q < 13; ++q) {
                const double a = q * 1.0471975512, away = (q == 0 ? 0.0 : (q < 7 ? 330.0 : 700.0)) / r;
                const TerrainSample s = sampleBuilt(normalized(at + (east * std::cos(a) + north * std::sin(a)) * away), 300.0);
                land += smoothstep(1.0, 5.0, s.heightM) / 13.0; steep += s.mountain / 13.0;
            }
            kept[slot].of = Nature->serial; kept[slot].key = key; kept[slot].room = static_cast<float>(smoothstep(0.52, 1.0, land) * (1.0 - smoothstep(0.18, 0.62, steep)));
        }
        return static_cast<double>(kept[slot].room);
    };
    const FaceUv at = directionToFaceUv(unitDir);
    const double x = clampd((at.u + 1.0) * 0.5 * n, 0.0, n - 1.0e-6), y = clampd((at.v + 1.0) * 0.5 * n, 0.0, n - 1.0e-6);
    const int i = static_cast<int>(x), j = static_cast<int>(y); const double u = x - i, v = y - j, su = u * u * (3.0 - 2.0 * u), sv = v * v * (3.0 - 2.0 * v);
    return lerpd(lerpd(knot(at.face, i, j), knot(at.face, i + 1, j), su), lerpd(knot(at.face, i, j + 1), knot(at.face, i + 1, j + 1), su), sv);
}

// How far the last thing built, the water and the end of the low ground are.
void TerrainModel::hillGround(const Vec3d& unitDir, float& heightM, float& waterM, float& homeM, float& bankM, float& room) const {
    const TerrainSample older = sampleBuilt(unitDir, 60.0); double home = 1.0e6, bank = 700.0, lake = -1.0e9;
    if (Nature) { for (const auto& g : Nature->homes) { home = std::min(home, length(unitDir - g.dir) * Params.radiusM - g.nearM); } }
    if (Vec3d then; chartAt(unitDir, then) > 0.5) { bank = Built->land->Water.bankWithinM(then, bank, &lake, older.heightM); } else if (Water.isBuilt()) { bank = Water.bankWithinM(unitDir, bank, &lake, older.heightM); }
    if (older.heightM < lake + 1.5) { bank = 0.0; } // (puddles lie beyond a lake's shore wherever the ground is lower than the lake)
    // (Pools of a few metres fall between the knots of the net, and hollows hold a river's water hundreds of metres from it: the ground between the knots is asked too.)
    if (bank > 0.0 && home > 0.0) {
        const Vec3d east = normalized(cross(Vec3d(0.0, 0.0, 1.0), unitDir)), north = cross(unitDir, east);
        for (int k = 0; k < 49 && bank > 0.0; ++k) { const TerrainSample s = sampleBuilt(normalized(unitDir * Params.radiusM + east * ((k % 7 - 3) * 8.0) + north * ((k / 7 - 3) * 8.0)), 12.0); if (s.underWater() || s.heightM < lake + 1.0) { bank = 0.0; } }
    }
    heightM = static_cast<float>(older.heightM); waterM = static_cast<float>(older.waterHeightM); homeM = static_cast<float>(home); bankM = static_cast<float>(bank); room = static_cast<float>(nearHillsRoom(unitDir));
}

// Woods where hill farmers left them: in the gullies and on the steep flanks, on some of the knolls, seldom on the good flat ground; whole hills stay bare.
double TerrainModel::hillWoodAt(const Vec3d& unitDir, double& ragged) const {
    ragged = 0.0;
    if (!Nature || Nature->p.nearHills <= 0.0 || Nature->homes.empty() || !Nature->map->hills()) { return 0.0; }
    double open = 1.0; const double r = Params.radiusM;
    for (const uint16_t k : Nature->homesNear.at(unitDir)) { open = std::min(open, smoothstep(0.0, 300.0, length(unitDir - Nature->homes[k].dir) * r - Nature->homes[k].nearM)); }
    ragged = open;
    const CarvedHills& hills = *Nature->map->hills(); const double high = hills.at(unitDir, r);
    if (open <= 0.0 || high < 2.0) { return 0.0; }
    const Vec3d east = normalized(cross(Vec3d(0.0, 0.0, 1.0), unitDir)), north = cross(unitDir, east); const double d = 110.0 / r;
    const double e = hills.at(normalized(unitDir + east * d), r), w = hills.at(normalized(unitDir - east * d), r), n = hills.at(normalized(unitDir + north * d), r), s = hills.at(normalized(unitDir - north * d), r);
    const double hollow = clampd((0.25 * (e + w + n + s) - high) / 5.0, -1.0, 1.0), steep = std::hypot(e - w, n - s) / 220.0; const uint32_t seed = Params.seed + 7400u;
    const double torn = 0.62 * gradientNoise3(unitDir * (r / 540.0), seed) + 0.40 * gradientNoise3(unitDir * (r / 210.0), seed + 1u) + 0.30 * gradientNoise3(unitDir * (r / 78.0), seed + 2u) + 0.20 * gradientNoise3(unitDir * (r / 31.0), seed + 3u);
    const double country = smoothstep(-0.22, 0.16, gradientNoise3(unitDir * (r / 3100.0), seed + 4u)), crowned = smoothstep(0.02, 0.22, gradientNoise3(unitDir * (r / 1700.0), seed + 5u));
    const double gully = smoothstep(0.05, 0.50, 0.55 * hollow + 1.5 * steep + 0.9 * torn - 0.12), knoll = crowned * smoothstep(0.10, 0.55, -0.7 * hollow + 1.1 * torn);
    return open * smoothstep(2.0, 11.0, high) * std::max(gully * lerpd(0.35, 1.0, country), knoll);
}

double TerrainModel::nearHillsAt(const Vec3d& unitDir, const TerrainSample& older) const {
    if (!Nature || Nature->p.nearHills <= 0.0 || Nature->homes.empty() || !Nature->map->hills() || older.heightM <= 0.0 || older.underWater()) { return 0.0; }
    double high = Nature->p.nearHills * Nature->map->hills()->at(unitDir, Params.radiusM);
    if (high <= 0.0) { return 0.0; }
    // The map keeps off all of this by itself; between its knots a metre of it could still lie on a road or in a brook.
    for (const uint16_t k : Nature->homesNear.at(unitDir)) {
        const double d = length(unitDir - Nature->homes[k].dir) * Params.radiusM - Nature->homes[k].nearM;
        if (d <= 0.0) { return 0.0; }
        high *= smoothstep(0.0, 160.0, d);
    }
    double bank = 700.0, lake = -1.0e9;
    if (Vec3d then; chartAt(unitDir, then) > 0.5) { bank = Built->land->Water.bankWithinM(then, bank, &lake, older.heightM); }
    else if (Water.isBuilt()) { bank = Water.bankWithinM(unitDir, bank, &lake, older.heightM); }
    // (Only at the lake's own level. Reaching two metres up, it cut pits into dry ground a little above a lake hundreds of metres away: every dip of a decimetre there cost the hill two thirds of a metre.)
    return high * smoothstep(6.0, 60.0, bank) * smoothstep(0.05, 0.6, older.heightM - lake);
}

// From a net of heights 90 m apart, each the ground over 200 m, with a smooth curve laid through them: its rise turns evenly, and gullies that follow it have no corners. Each thread keeps what it has asked for.
Vec3d TerrainModel::nearRiseAt(const Vec3d& unitDir) const {
    struct Kept { uint64_t of = 0, key = 0; double high = 0.0; };
    static thread_local std::vector<Kept> kept(16384);
    const double r = Params.radiusM; const int n = static_cast<int>(r * (kPi / 2.0) / 90.0);
    const FaceUv at = directionToFaceUv(unitDir);
    const double x = clampd((at.u + 1.0) * 0.5 * n, 1.0, n - 1.0), y = clampd((at.v + 1.0) * 0.5 * n, 1.0, n - 1.0);
    const int i = static_cast<int>(std::floor(x + 0.5)), j = static_cast<int>(std::floor(y + 0.5)); const double u = x - i, v = y - j;
    const double wu[3] = {0.5 * (0.5 - u) * (0.5 - u), 0.75 - u * u, 0.5 * (0.5 + u) * (0.5 + u)}, wv[3] = {0.5 * (0.5 - v) * (0.5 - v), 0.75 - v * v, 0.5 * (0.5 + v) * (0.5 + v)}, du[3] = {u - 0.5, -2.0 * u, u + 0.5}, dv[3] = {v - 0.5, -2.0 * v, v + 0.5};
    const auto place = [&](double a, double b) { return faceUvToDirection(at.face, -1.0 + 2.0 * a / n, -1.0 + 2.0 * b / n); };
    double alongU = 0.0, alongV = 0.0;
    for (int b = 0; b < 3; ++b) {
        for (int a = 0; a < 3; ++a) {
            const uint64_t p = static_cast<uint64_t>(i + a - 1), q = static_cast<uint64_t>(j + b - 1), key = (static_cast<uint64_t>(at.face) << 48) | (p << 24) | q;
            Kept& k = kept[mix64(key) & 16383u];
            if (k.of != Nature->serial || k.key != key) {
                const Vec3d dir = place(static_cast<double>(p), static_cast<double>(q));
                const TerrainSample s = sampleBuilt(dir, 200.0);
                k.high = s.heightM + nearHillsAt(dir, s); k.key = key; k.of = Nature->serial;
            }
            alongU += du[a] * wv[b] * k.high; alongV += wu[a] * dv[b] * k.high;
        }
    }
    const Vec3d eu = (place(x + 0.5, y) - place(x - 0.5, y)) * r, ev = (place(x, y + 0.5) - place(x, y - 0.5)) * r;
    const double uu = dot(eu, eu), vv = dot(ev, ev), uv = dot(eu, ev), d = uu * vv - uv * uv;
    return eu * ((alongU * vv - alongV * uv) / d) + ev * ((alongV * uu - alongU * uv) / d);
}

// The older land was made before the open country had its ground, and seventy kilometres round every settlement its slopes lay smooth: between 5 and 100 m across a quarter to a thirtieth of the
// relief there is elsewhere, so that a hillside was only painted (measured along a flight from Valehaven, 29 December). It keeps its hills, roads and waters; what is laid on them here is the same as in
// wildLandAt, only the gullies wider than 250 m are left out, which would move the hills themselves.
void TerrainModel::nearReliefAt(const Vec3d& unitDir, double minWavelengthM, bool evenGullies, TerrainSample& ground) const {
    if (!Nature || Nature->p.nearRelief <= 0.0 || Nature->homes.empty() || ground.heightM <= 1.0 || ground.underWater() || minWavelengthM > 260.0) { return; }
    const NatureParams& n = Nature->p; const double r = Params.radiusM;
    double room = n.nearRelief * smoothstep(1.0, 9.0, ground.heightM);
    for (const uint16_t k : Nature->homesNear.at(unitDir)) {
        const double d = length(unitDir - Nature->homes[k].dir) * r - Nature->homes[k].nearM;
        if (d <= 0.0) { return; }
        room *= smoothstep(0.0, 500.0, d);
    }
    // (How steep it is first: a third of this land lies level and gets nothing, and asking for the waters near by costs more than all the rest.)
    const Vec3d rise = nearRiseAt(unitDir);
    const double slope = length(rise);
    if (slope <= 0.05) { return; }
    double bank = 150.0, lake = -1.0e9;
    if (Vec3d then; chartAt(unitDir, then) > 0.5) { bank = Built->land->Water.bankWithinM(then, bank, &lake, ground.heightM); }
    else if (Water.isBuilt()) { bank = Water.bankWithinM(unitDir, bank, &lake, ground.heightM); }
    room *= smoothstep(8.0, 140.0, bank) * smoothstep(0.3, 5.0, ground.heightM - lake);
    if (room <= 0.0) { return; }
    Vec3d bent;
    NatureSample m = Nature->mapAt(unitDir, minWavelengthM, bent);
    m.uphill = rise; m.heightM = ground.heightM; m.sandM = 0.0; m.flow = 0.0; m.alluvium = 0.0; m.rugged = 0.0;
    const double steepShare = room * smoothstep(0.05, 0.26, slope);
    double carved = 0.0, crest = 0.0, raise = 0.0;
    Vec3d uphill = m.uphill;
    if (steepShare > 0.0) {
        // (No two slopes alike: each size of gully has its own country where it runs deep and another where it is missing, and here and there a whole slope stays smooth. All as strong everywhere they stood
        // side by side like the teeth of a comb.)
        const auto patch = [&](double wide, uint32_t salt) { return gradientNoise3(unitDir * (r / wide), n.seed + 24600u + salt) + 0.5 * gradientNoise3(unitDir * (r / (0.37 * wide)), n.seed + 24620u + salt); };
        const double carvedLand = smoothstep(-0.34, 0.16, patch(2300.0, 0u));
        double wavelength = 245.0;
        for (int i = 2; i < 6; ++i, wavelength *= 0.5) {
            const double weight = terrainOctaveWeight(wavelength * 0.22, minWavelengthM), plain = evenGullies ? std::max(weight, terrainOctaveWeight(wavelength * 0.80, minWavelengthM)) : weight;
            const Vec3d across = cross(unitDir, uphill);
            const double steepness = length(across), most = n.gullyDepth * wavelength * std::min(0.9, steepness) * steepShare * carvedLand * lerpd(0.12, i < 4 ? 1.70 : 0.90, smoothstep(-0.26, 0.32, patch(5.2 * wavelength + 260.0, static_cast<uint32_t>(i))));
            const Vec3d wave = across * (1.35 / (steepness + 0.12));
            const double agreement = gullyAgreement(wave);
            if (evenGullies) { carved += most * (1.0 - plain) * (0.91 * std::min(1.0, 1.18 * agreement * agreement * agreement) - 0.183 - agreement); }
            if (plain <= 0.0) { continue; }
            const GullySample g = gullyWaves(bentDirection(unitDir, r, wavelength * 2.1, wavelength * 0.42, octaveSeed(n.seed + 24100u, i)) * (r / wavelength), wave, octaveSeed(n.seed + 24200u, i));
            const double root = (std::sqrt(saturate(0.5 - 0.5 * g.value) + 0.004) - 0.0632455532) / 0.9387524488, pinched = lerpd(g.value, 1.0 - 2.0 * root, 0.55);
            carved += most * (weight * (pinched - agreement) + (plain - weight) * (0.91 * g.value - 0.183 - agreement));
            uphill = uphill + g.change * (1.1 * most * plain / wavelength); // (the smaller ones run down into the larger)
            if (i < 5) { crest = std::max(crest, weight * smoothstep(0.35, 0.95, pinched) * steepShare); }
        }
        raise += carved;
        if (const double broken = worth(steepShare * smoothstep(0.18, 0.55, slope) * (0.55 + 0.45 * crest)); broken > 0.0) {
            double wide = 190.0 * 0.47, much = 0.11, carry = 1.0;
            for (int i = 1; i < 5; ++i, wide *= 0.47) {
                const double weight = terrainOctaveWeight(wide, minWavelengthM);
                if (weight <= 0.0) { break; }
                const double rib = 1.0 - std::fabs(gradientNoise3(unitDir * (r / wide) + Vec3d(3.7 * i, 1.9 * i, 5.3 * i), octaveSeed(n.seed + 24400u, i))), sharp = rib * rib;
                raise += broken * weight * much * wide * carry * (sharp - 0.62);
                carry = lerpd(1.0, clampd(sharp * 1.5, 0.0, 1.3), 0.7);
            }
        }
        if (terrainOctaveWeight(9.0, minWavelengthM) > 0.0) {
            const double ribs = gradientNoise3(unitDir * (r / 38.0), n.seed + 24510u);
            const double rocky = worth(room * smoothstep(0.20, 0.42, slope) * smoothstep(0.44, 0.86, length(uphill) + 0.42 * ribs) * lerpd(0.30, 1.0, smoothstep(-0.30, 0.10, gradientNoise3(unitDir * (r / 2600.0), n.seed + 24520u))));
            if (rocky > 0.0) { raise = jointedRockAt(n, unitDir, minWavelengthM, rocky, raise); }
        }
    }
    if (n.bumps > 0.0 && minWavelengthM < 130.0) { // (on slopes only: level meadow and pasture keep the gentle ground they have)
        if (const double much = room * n.bumps * smoothstep(0.07, 0.17, slope) * (1.0 - smoothstep(0.16, 0.40, slope)); much > 0.0) { Landform what; raise += bumpsAt(n, unitDir, m, 0.0, much, minWavelengthM, what); }
    }
    // (No gully reaches down to the sea or to a water near by: it runs out above it.)
    if (raise < 0.0) { const double most = 0.6 * (ground.heightM - std::max({0.0, lake, ground.waterHeightM})); raise = -most * (1.0 - std::exp(raise / most)); }
    ground.heightM += raise;
    ground.flowMask = std::max(ground.flowMask, static_cast<float>(0.8 * steepShare * saturate(-carved / 9.0)));
    ground.wearMask = std::max(ground.wearMask, static_cast<float>(0.75 * crest));
    ground.stampWeight = std::max(ground.stampWeight, static_cast<float>(steepShare));
}

double TerrainModel::carvedAt(const Vec3d& unitDir) const { return Nature && Nature->p.nearHills > 0.0 && !Nature->homes.empty() && Nature->map->hills() ? Nature->p.nearHills * Nature->map->hills()->at(unitDir, Params.radiusM) : 0.0; }

TerrainSample TerrainModel::sampleAt(const Vec3d& unitDir, double minWavelengthM) const { return sampleWhole(unitDir, minWavelengthM, false); }
TerrainSample TerrainModel::sampleDrawn(const Vec3d& unitDir, double minWavelengthM) const { return sampleWhole(unitDir, minWavelengthM, Nature && (Nature->p.wholeBluffs > 0.0 || Nature->p.evenGullies > 0.0 || Nature->p.evenCrests > 0.0)); }

TerrainSample TerrainModel::sampleWhole(const Vec3d& unitDir, double minWavelengthM, bool drawn) const {
    const double wild = wildAt(unitDir);
    const bool even = drawn && Nature->p.evenGullies > 0.0, crests = drawn && Nature->p.evenCrests > 0.0;
    if (wild >= 1.0) { return sampleWild(unitDir, minWavelengthM, even, crests); }
    TerrainSample older = sampleBuilt(unitDir, minWavelengthM, drawn && Nature && Nature->p.wholeBluffs > 0.0);
    older.heightM += nearHillsAt(unitDir, older);
    if (Nature && Nature->p.nearRelief > 0.0) { nearReliefAt(unitDir, minWavelengthM, even, older); }
    if (wild <= 0.0) { return older; }
    return passOver(older, sampleWild(unitDir, minWavelengthM, even, crests), wild, Params.living && Nature->p.sea);
}

// Between two lands: heights pass from one to the other, and water that only one of them has sinks away.
TerrainSample TerrainModel::passOver(const TerrainSample& b, TerrainSample a, double share, bool sea) {
    const auto mixd = [share](double from, double to) { return lerpd(from, to, share); };
    const bool wetA = a.waterHeightM > kNoWaterM * 0.5, wetB = b.waterHeightM > kNoWaterM * 0.5;
    a.heightM = mixd(b.heightM, a.heightM);
    a.landness = mixd(b.landness, a.landness);
    a.mountain = mixd(b.mountain, a.mountain);
    a.bankShare = mixd(b.bankShare, a.bankShare);
    if (wetA && wetB) { a.waterHeightM = mixd(b.waterHeightM, a.waterHeightM); }
    else if (wetA) { a.waterHeightM -= 60.0 * (1.0 - share); }
    else if (wetB) { a.waterHeightM = b.waterHeightM - 60.0 * share; }
    if (a.waterHeightM > kNoWaterM * 0.5 && a.waterHeightM < a.heightM - 12.0) { a.waterHeightM = kNoWaterM; }
    if (a.heightM < 0.0 && a.waterHeightM < 0.0 && sea) { a.waterHeightM = 0.0; }
    a.riverDistanceM = a.waterHeightM > kNoWaterM * 0.5 ? std::min(a.riverDistanceM, b.riverDistanceM) : 1.0e9;
    const float w = static_cast<float>(share);
    a.flowMask = b.flowMask + (a.flowMask - b.flowMask) * w;
    a.talusMask = b.talusMask + (a.talusMask - b.talusMask) * w;
    a.wearMask = b.wearMask + (a.wearMask - b.wearMask) * w;
    a.strataMask = b.strataMask + (a.strataMask - b.strataMask) * w;
    a.stampWeight = b.stampWeight + (a.stampWeight - b.stampWeight) * w;
    return a;
}

const NatureMap* TerrainModel::natureMap() const { return Nature ? Nature->map.get() : nullptr; }

NatureMap::Crest TerrainModel::crestAt(const Vec3d& unitDir) const {
    if (!Nature || Nature->p.crestM <= 0.0) { return NatureMap::Crest(); }
    Vec3d bent;
    Nature->mapAt(unitDir, 0.0, bent);
    return Nature->map->crestAt(bent, Nature->p.crestM);
}

NatureSample TerrainModel::natureAt(const Vec3d& unitDir, double minWavelengthM) const {
    if (!Nature) { return NatureSample(); }
    Vec3d bent;
    return Nature->mapAt(unitDir, minWavelengthM, bent);
}
bool TerrainModel::lacksDunes() const { return Nature && Nature->p.tiledDunes && !Nature->dunes; }
DuneLie TerrainModel::dunesLieAt(const Vec3d& unitDir, double sandM, double minWavelengthM) const {
    if (!Nature || !Nature->dunes) { return DuneLie(); }
    return dunesAt(*Nature->dunes, unitDir, Params.radiusM, Nature->p.seed + 28000u, sandM, minWavelengthM, Nature->p.flats);
}

double TerrainModel::duneRoomAt(const Vec3d& unitDir, double sandM, double slopeDeg) const {
    const double before = 1.0 - smoothstep(1.0, 5.0, sandM);
    if (!Nature || Nature->p.duneLife <= 0.0 || sandM <= 1.0) { return before; }
    const DuneLie lie = dunesLieAt(unitDir, sandM, 0.0);
    if (lie.levelM <= 0.0) { return before; }
    const double r = Params.radiusM;
    const uint32_t seed = Nature->p.seed + 28400u;
    const auto noise = [&](double wide, uint32_t salt) { return gradientNoise3(unitDir * (r / wide), seed + salt); };
    const double firm = 1.0 - smoothstep(0.15, 1.1, lie.sandM); // (the gravel between the dunes, whatever the map's mean)
    const double low = 1.0 - smoothstep(0.55, 1.05, lie.sandM / lie.levelM), calm = 1.0 - smoothstep(9.0, 19.0, slopeDeg);
    const double company = smoothstep(0.02, 0.34, noise(260.0, 0u) + 0.55 * noise(83.0, 1u) + 0.30 * noise(29.0, 2u));
    return lerpd(before, std::max({before, 0.85 * firm, 0.55 * low * calm * company}), Nature->p.duneLife);
}
// One place to a cell and well inside it, so that a point asks its own cell only. Of nine lots the one with the most water and the deepest hollow is taken; each thread keeps the cells it has asked for.
double TerrainModel::groveAt(const Vec3d& unitDir) const {
    if (!Nature || Nature->p.groves <= 0.0) { return 0.0; }
    struct Kept { uint64_t of = 0, key = 0; Vec3d at, along; double longM = 0.0, wideM = 0.0; };
    static thread_local std::vector<Kept> kept(1024);
    const double r = Params.radiusM; const int n = std::max(8, static_cast<int>(r * (kPi / 2.0) / 1700.0));
    const FaceUv uv = directionToFaceUv(unitDir);
    const int i = std::min(n - 1, static_cast<int>(clampd((uv.u + 1.0) * 0.5 * n, 0.0, n - 1.0e-6))), j = std::min(n - 1, static_cast<int>(clampd((uv.v + 1.0) * 0.5 * n, 0.0, n - 1.0e-6)));
    const uint64_t key = (static_cast<uint64_t>(uv.face) << 48) | (static_cast<uint64_t>(i) << 24) | static_cast<uint64_t>(j);
    Kept& k = kept[mix64(key) & 1023u];
    if (k.of != Nature->serial || k.key != key) {
        k = Kept(); k.of = Nature->serial; k.key = key;
        uint64_t lots = mix64(key ^ (static_cast<uint64_t>(Params.seed) + 0x6809E5ull));
        const auto lot = [&] { lots = mix64(lots + 1); return hashToUnit(lots); };
        const double luck = lot(), large = lot(), slim = lot();
        double best = -1.0e9; Vec3d at, along;
        for (int q = 0; q < 9; ++q) {
            const double a = (i + 0.20 + 0.60 * lot()) / n, b = (j + 0.20 + 0.60 * lot()) / n;
            const Vec3d d = faceUvToDirection(uv.face, -1.0 + 2.0 * a, -1.0 + 2.0 * b), east = normalized(cross(std::fabs(d.z) < 0.9 ? Vec3d(0, 0, 1) : Vec3d(1, 0, 0), d)), north = cross(d, east);
            const auto high = [&](double x, double y) { return heightAt(normalized(d + (east * x + north * y) * (1.0 / r)), 60.0); };
            const double e = high(120.0, 0.0), w = high(-120.0, 0.0), s = high(0.0, -120.0), o = high(0.0, 120.0), here = high(0.0, 0.0), tilt = std::hypot(e - w, o - s) / 240.0;
            if (here < 9.0 || tilt > 0.14) { continue; }
            const double score = 1.2 * natureAt(d, 400.0).flow + 0.10 * clampd(0.25 * (e + w + s + o) - here, -3.0, 3.0) - 2.0 * tilt;
            if (score > best) { best = score; at = d; const Vec3d down = east * (e - w) + north * (o - s); along = length(down) > 1.0e-6 ? normalized(down) : east; }
        }
        if (best > -1.0e8 && wildAt(at) >= 1.0) {
            const TerrainSample ground = sampleAt(at, 30.0); const Climate air = climateAt(at, ground.heightM);
            // (Some country has many of them and some hardly any; dry land needs the better place.)
            const double country = smoothstep(-0.38, 0.22, gradientNoise3(at * (r / 14000.0), Params.seed + 7461u)), fit = smoothstep(2.5, 5.5, air.temperatureC) * smoothstep(0.09, 0.24, air.moisture);
            if (!ground.underWater() && natureAt(at, 0.0).sandM < 1.0 && luck < Nature->p.groves * fit * lerpd(0.30, 1.0, country)) {
                k.at = at; k.along = along; k.wideM = lerpd(32.0, 92.0, large * large); k.longM = std::min(205.0, k.wideM * lerpd(1.1, 3.4, slim));
            }
        }
    }
    if (k.longM <= 0.0) { return 0.0; }
    const Vec3d off = (unitDir - k.at) * r; const double away = length(off);
    if (away > 1.35 * k.longM) { return 0.0; }
    const double x = dot(off, k.along), y = std::sqrt(std::max(0.0, away * away - x * x));
    const double torn = 0.75 * gradientNoise3(unitDir * (r / 74.0), Params.seed + 7462u) + 0.50 * gradientNoise3(unitDir * (r / 27.0), Params.seed + 7463u);
    return 1.0 - smoothstep(0.45, 0.95, std::hypot(x / k.longM, y / k.wideM) + torn);
}

RiverSample TerrainModel::currentAt(const Vec3d& unitDir, Vec3d& driftMps, Vec3d& surfaceNormal) const {
    return riverAt(unitDir, &driftMps, &surfaceNormal);
}
RiverSample TerrainModel::riverAt(const Vec3d& unitDir, Vec3d* driftMps, Vec3d* surfaceNormal) const {
    if (wildAt(unitDir) > 0.5) { return Nature->rivers->riverAt(unitDir, driftMps, surfaceNormal); }
    // (The tangent planes of the two globes differ by a few hundredths of a degree here: no current shows it.)
    if (Vec3d then; chartAt(unitDir, then) > 0.5) { return Built->land->riverAt(then, driftMps, surfaceNormal); }
    return Water.isBuilt() ? Water.riverAt(unitDir, driftMps, surfaceNormal) : RiverSample();
}
LakeSample TerrainModel::lakeAt(const Vec3d& unitDir) const {
    if (wildAt(unitDir) > 0.5) { return Nature->rivers->isBuilt() ? Nature->rivers->lakeAt(unitDir) : LakeSample(); }
    if (Vec3d then; chartAt(unitDir, then) > 0.5) { return Built->land->lakeAt(then); }
    return Water.isBuilt() ? Water.lakeAt(unitDir) : LakeSample();
}
bool TerrainModel::hasWaterways(const Vec3d& unitDir) const {
    if (wildAt(unitDir) > 0.5) { return Nature->rivers->isBuilt(); }
    if (Vec3d then; chartAt(unitDir, then) > 0.5) { return Built->land->Water.isBuilt(); }
    return Water.isBuilt();
}
const NatureParams* TerrainModel::nature() const { return Nature ? &Nature->p : nullptr; }
