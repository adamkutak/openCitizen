// Single landforms finer than the baked map, and which regions have them: impact craters, cinder cones and the lava
// around them, wind-cut ridges, tors, sea stacks. Every kind is a number in NatureParams, so a new world needs no new code.
// Part of PlanetTerrain.cpp. Each kind is zero, with no step, wherever its region ends.

namespace {

// How far a region shows a character: 0 outside .. 1. share: how much of the world does.
double regionOf(const NatureParams& n, const Vec3d& dir, double share, uint32_t salt) {
    if (share <= 0.0) { return 0.0; }
    const double wide = gradientNoise3(dir * (n.radiusM / n.regionM), n.seed + salt), need = 0.42 - 0.62 * share;
    if (wide < need - 0.35) { return 0.0; } // (the finer noise cannot make up for it)
    const double x = wide + 0.35 * gradientNoise3(dir * (n.radiusM / (0.31 * n.regionM)), n.seed + salt + 1u);
    return smoothstep(0.0, 0.07, x - need);
}

// The same for lava, which ends in tongues and islands of every size and not in one smooth line: solid in the
// middle of a field (1), scattered single flows towards its edge.
double lavaRegionOf(const NatureParams& n, const Vec3d& dir) {
    if (n.lava <= 0.0) { return 0.0; }
    // (Asked twice for the same place: kept from the first time.)
    struct Last { Vec3d dir; double lava = -1.0, regionM = 0.0, value = 0.0; uint32_t seed = 0; };
    static thread_local Last last;
    if (last.lava == n.lava && last.seed == n.seed && last.regionM == n.regionM && last.dir.x == dir.x && last.dir.y == dir.y && last.dir.z == dir.z) { return last.value; }
    const auto keep = [&](double value) { last.dir = dir; last.lava = n.lava; last.regionM = n.regionM; last.seed = n.seed; last.value = value; return value; };
    const double wide = gradientNoise3(dir * (n.radiusM / n.regionM), n.seed + 27101u), need = 0.42 - 0.62 * n.lava;
    if (wide < need - 0.80) { return keep(0.0); }
    const Vec3d bent = bentDirection(dir, n.radiusM, 0.12 * n.regionM, 0.03 * n.regionM, n.seed + 27105u);
    double x = wide + 0.35 * gradientNoise3(dir * (n.radiusM / (0.31 * n.regionM)), n.seed + 27102u), size = 0.12 * n.regionM, much = 0.22;
    for (uint32_t o = 0; o < 4; ++o, size *= 0.42, much *= 0.62) { x += much * gradientNoise3(bent * (n.radiusM / size), n.seed + 27106u + o); }
    return keep(smoothstep(-0.05, 0.26, x - need));
}

// Things that stand here and there: one at most in every cell of a lattice through the globe. Calls
// fn(middle, lots, distanceM) for each whose middle lies within reach (0.7 cells at most) of the point.
template <typename Fn>
void eachNear(const Vec3d& dir, double r, double cellM, double chance, uint32_t seed, const Fn& fn) {
    const double scale = r / cellM;
    const Vec3d q = dir * scale;
    const double x0 = std::floor(q.x - 0.5), y0 = std::floor(q.y - 0.5), z0 = std::floor(q.z - 0.5);
    // (The things of these eight cells are the same for thousands of neighbouring points, so each thread keeps the last ones.)
    struct Kept { double x = 0.5, y = 0.0, z = 0.0, scale = 0.0, chance = 0.0; uint32_t seed = 0; int count = 0; Vec3d at[8]; uint64_t lots[8] = {}; };
    static thread_local std::unique_ptr<Kept[]> table; // (never the table itself: see stampCellsKept)
    if (!table) { table.reset(new Kept[64]); }
    Kept& kept = table[(static_cast<uint64_t>(static_cast<int64_t>(x0) * 73856093 ^ static_cast<int64_t>(y0) * 19349663 ^ static_cast<int64_t>(z0) * 83492791) ^ seed) % 64u];
    if (kept.x == x0 && kept.y == y0 && kept.z == z0 && kept.scale == scale && kept.chance == chance && kept.seed == seed) {
        for (int k = 0; k < kept.count; ++k) { fn(kept.at[k], kept.lots[k], length(dir - kept.at[k]) * r); }
        return;
    }
    kept.x = x0; kept.y = y0; kept.z = z0; kept.scale = scale; kept.chance = chance; kept.seed = seed; kept.count = 0;
    for (int k = 0; k < 8; ++k) {
        const double x = x0 + (k & 1), y = y0 + ((k >> 1) & 1), z = z0 + (k >> 2);
        const uint64_t id = mix64(static_cast<uint64_t>(static_cast<int64_t>(x)) * 0x9E3779B97F4A7C15ull ^ mix64(static_cast<uint64_t>(static_cast<int64_t>(y)) * 0xC2B2AE3D27D4EB4Full
                                  ^ mix64(static_cast<uint64_t>(static_cast<int64_t>(z)) + seed)));
        if (hashToUnit(id) > chance) { continue; }
        const uint64_t more = mix64(id + 1u);
        const auto lot = [](uint64_t v, int from) { return static_cast<double>((v >> from) & 1023u) / 1023.0; };
        const Vec3d middle(x + 0.5 + 0.5 * (lot(more, 0) - 0.5), y + 0.5 + 0.5 * (lot(more, 10) - 0.5), z + 0.5 + 0.5 * (lot(more, 20) - 0.5));
        const double off = length(middle);
        if (std::fabs(off - scale) > 0.5) { continue; } // (its cell does not hold the ground)
        const Vec3d at = middle * (1.0 / off);
        kept.at[kept.count] = at; kept.lots[kept.count++] = mix64(id + 2u);
    }
    for (int k = 0; k < kept.count; ++k) { fn(kept.at[k], kept.lots[k], length(dir - kept.at[k]) * r); }
}
double lotOf(uint64_t v, int from) { return static_cast<double>((v >> from) & 1023u) / 1023.0; }

// Craters: a bowl or, when large, a flat floor with a peak, slumped walls, a sharp rim and thrown-out ground beyond it.
// Old ones are shallow and round-edged.
double cratersAt(const NatureParams& n, const Vec3d& dir, double region, double minWavelengthM, Landform& what) {
    double raise = 0.0, wide = n.craterM;
    for (int o = 0; o < 4; ++o, wide *= 0.40) {
        if (terrainFormWeight(wide * 0.3, minWavelengthM) <= 0.0) { break; }
        eachNear(dir, n.radiusM, wide * 2.4, 0.38, n.seed + 27000u + static_cast<uint32_t>(o), [&](const Vec3d&, uint64_t lots, double distance) {
            const double rim = wide * (0.32 + 0.18 * lotOf(lots, 0));
            if (distance > 2.7 * rim) { return; }
            const double age = lotOf(lots, 10), km = 2.0 * rim / 1000.0;
            const double ragged = 0.13 * gradientNoise3(dir * (n.radiusM / (0.55 * rim)), n.seed + 27010u) + 0.05 * gradientNoise3(dir * (n.radiusM / (0.17 * rim)), n.seed + 27011u);
            const double x = distance / rim * (1.0 + ragged);
            const double deep = 1000.0 * (km < 3.0 ? 0.17 * km : 0.295 * std::sqrt(km)) * lerpd(1.0, 0.28, age);
            const double lip = 0.24 * deep, seen = terrainFormWeight(rim * 0.6, minWavelengthM);
            double h;
            if (x < 1.0) {
                const double flat = smoothstep(2.0, 5.0, km) * 0.42;
                double wall = clampd((x - flat) / (1.0 - flat), 0.0, 1.0);
                if (km > 2.5) { wall = clampd(wall - 0.035 * std::sin(wall * 2.0 * kPi * 3.0), 0.0, 1.0); } // slumped terraces
                h = lerpd(-deep, lip, lerpd(wall * wall, smoothstep(0.0, 1.0, wall), 0.45 * age));
                if (km > 3.5) { h += 0.38 * deep * std::exp(-(x / 0.15) * (x / 0.15)) * (1.0 + 2.2 * ragged); }
            } else {
                h = lip * std::pow(x, -3.4) * (1.0 - smoothstep(1.35, 2.2, x));
            }
            raise += h * seen * region;
            what.crater = std::max(what.crater, region * (1.0 - age) * (1.0 - smoothstep(0.9, 1.9, x)));
        });
    }
    return raise;
}

// A volcanic field: sheets of lava with steep lobed fronts, humps and broken crust on them, and cones of cinder along the way.
double volcanoesAt(const NatureParams& n, const Vec3d& dir, double region, double minWavelengthM, Landform& what) {
    const double r = n.radiusM;
    double raise = 0.0;
    const Vec3d bent = bentDirection(dir, r, 1500.0, 420.0, n.seed + 27100u);
    double wide = 7600.0;
    for (int o = 0; o < 3; ++o, wide *= 0.62) {
        const double x = fbmOnSphere(bent, r, wide, 5, n.seed + 27110u + static_cast<uint32_t>(o) * 16u, minWavelengthM) + 0.36 * (region - 0.62);
        const double near = terrainOctaveWeight(3000.0, minWavelengthM), full = o == 2 ? 11.0 : 7.0, thick = full * terrainOctaveWeight(60.0, minWavelengthM);
        double front = 0.012;
        if (x > 0.0 && x < 0.16 && near > 0.0) {
            // Its front is a slope of rubble. The noise alone fell to the ground within two metres in places, a wall cut with a knife; so how fast it falls is asked here, and the
            // front made as wide as its height wants, wider in one place than in the next.
            const Vec3d east = normalized(cross(Vec3d(0.31, 0.22, 0.925), bent)), north = cross(bent, east);
            const auto ask = [&](const Vec3d& to) { return fbmOnSphere(normalized(bent + to * (6.0 / r)), r, wide, 5, n.seed + 27110u + static_cast<uint32_t>(o) * 16u, minWavelengthM); };
            const double here = x - 0.36 * (region - 0.62), falls = std::hypot(ask(east) - here, ask(north) - here) / 6.0;
            front = std::max(front, falls * full * lerpd(1.7, 4.6, smoothstep(-0.30, 0.40, gradientNoise3(dir * (r / 130.0), n.seed + 27115u))));
        }
        const double t = clampd(x / (front + 0.10 * (1.0 - near)), 0.0, 1.0); double sheet = t * (2.0 - t);
        if (n.farShares > 0.0) { // (what the noise lost to the texel still parts the sheet into tongues and gaps)
            double lost = 0.0, much = 1.0, all = 0.0, size = wide; for (int k = 0; k < 5; ++k, size *= 0.5, much *= 0.5) { lost += much * much * (1.0 - terrainOctaveWeight(size, minWavelengthM)); all += much; }
            if (const double loose = 0.36 * std::sqrt(lost) / all * 1.1; loose > 0.02) { sheet = lerpd(sheet, smoothstep(-1.6 * loose, 1.6 * loose + 0.02, x), n.farShares * smoothstep(0.02, 0.08, loose)); }
        }
        what.aside = std::max(what.aside, smoothstep(-0.12, 0.004, x));
        if (sheet <= 0.0) { continue; }
        raise += sheet * thick * (0.75 + 1.3 * std::min(0.4, x)); // (thickest behind its front)
        what.lava = std::max(what.lava, sheet);
        what.fresh = lerpd(what.fresh, o == 2 ? 1.0 : 0.35 * o, sheet);
    }
    // Whole fields are young or old: the old ones are worn smooth and half buried in soil and dust.
    const double age = gradientNoise3(dir * (r / (0.55 * n.regionM)), n.seed + 27170u) + 0.3 * gradientNoise3(dir * (r / (0.13 * n.regionM)), n.seed + 27171u)
                                              + 0.25 * fbmOnSphere(bent, r, 0.05 * n.regionM, 4, n.seed + 27172u, minWavelengthM);
    if (n.lavaTone > 0.0 && what.lava > 0.0) { what.hue = what.fresh * smoothstep(-0.34, 0.36, age + 0.40 * gradientNoise3(bent * (r / (0.21 * n.regionM)), n.seed + 27174u) + 0.45 * fbmOnSphere(bent, r, 0.09 * n.regionM, 4, n.seed + 27176u, minWavelengthM)); }
    what.fresh *= smoothstep(-0.07, 0.09, age);
    if (what.lava > 0.0) {
        const double humps = terrainOctaveWeight(50.0, minWavelengthM), crust = terrainOctaveWeight(9.0, minWavelengthM), blocks = terrainOctaveWeight(3.2, minWavelengthM);
        double skin = 0.0;
        if (humps > 0.0) { const double a = gradientNoise3(bent * (r / 85.0), n.seed + 27160u); skin += humps * (3.4 * (0.22 - std::fabs(a)) + 5.0 * a * smoothstep(0.1, 0.4, a)); }
        const double back = skin; // (the great humps alone)
        if (crust > 0.0) {
            // Smooth skin here, a jumble of tilted slabs there; one size of crack all over would look like a brain.
            const double jumble = smoothstep(-0.22, 0.30, gradientNoise3(dir * (r / 46.0), n.seed + 27163u) + 0.5 * gradientNoise3(dir * (r / 19.0), n.seed + 27164u));
            const Vec3d torn = bentDirection(dir, r, 9.0, 2.4, n.seed + 27165u);
            skin += crust * (0.5 + 1.1 * jumble) * (0.22 - std::fabs(gradientNoise3(torn * (r / 21.0), n.seed + 27161u) + 0.45 * gradientNoise3(torn * (r / 8.3), n.seed + 27166u)));
            if (blocks > 0.0) {
                skin += blocks * jumble * 0.85 * jointedBlocks(torn * (r / 4.2), Vec3d(0.5, -0.4, 0.3), n.seed + 27162u, minWavelengthM / 4.2, 0.8);
                skin += blocks * (1.0 - jumble) * 0.13 * gradientNoise3(torn * (r / 3.4), n.seed + 27167u);
            }
        }
        what.pocket = lerpd(0.5, 1.0 - smoothstep(-0.30, 0.34, skin - back + 0.22 * (back - 0.45)), crust);
        raise += what.lava * skin * lerpd(0.45, 1.0, what.fresh);
    }
    // (Where its country ends on a steeper slope the sheet thins out. It was laid ten metres thick up to the very line, and stood there as a wall.)
    raise *= smoothstep(0.0, 0.3, region);
    if (n.cones > 0.0) {
        eachNear(dir, r, 2500.0, 0.55 * n.cones, n.seed + 27200u, [&](const Vec3d& at, uint64_t lots, double distance) {
            const double foot = 240.0 + 520.0 * lotOf(lots, 0) * lotOf(lots, 10);
            if (distance > 1.35 * foot) { return; }
            const double ragged = 0.10 * gradientNoise3(dir * (r / (0.7 * foot)), n.seed + 27210u) + 0.035 * gradientNoise3(dir * (r / (0.16 * foot)), n.seed + 27211u);
            const double x = distance / foot * (1.0 + ragged), tall = foot * (0.44 + 0.16 * lotOf(lots, 20)), mouth = 0.20 + 0.10 * lotOf(lots, 30);
            // One side is often broken down where the lava ran out.
            const Vec3d side(lotOf(lots, 40) - 0.5, lotOf(lots, 50) - 0.5, lotOf(lots, 5) - 0.5), from = dir - at;
            const double breach = smoothstep(0.45, 0.95, dot(from, side) / std::max(1.0e-12, length(from) * length(side))) * smoothstep(0.35, 0.6, lotOf(lots, 25));
            double h;
            if (x > mouth) { const double t = clampd((1.0 - x) / (1.0 - mouth), -0.35, 1.0); h = t > 0.12 ? t : (t + 0.35 > 0.0 ? (t + 0.35) * (t + 0.35) / (4.0 * 0.235) * 0.51 : 0.0); }
            else { h = 1.0 - 0.52 * mouth / 0.25 * (1.0 - (x / mouth) * (x / mouth)); }
            h *= 1.0 - 0.45 * breach * (1.0 - smoothstep(0.5, 1.0, x));
            const double seen = terrainFormWeight(foot * 0.5, minWavelengthM) * region;
            // Rain has cut rills straight down its sides: none at the rim, deepest halfway, fanned out and filled again at the foot.
            if (x > mouth && x < 1.1 && distance > 1.0) {
                const Vec3d ray = from * (1.0 / length(from));
                const double down = clampd((x - mouth) / (1.0 - mouth), 0.0, 1.0), deep = smoothstep(0.05, 0.45, down) * (1.0 - smoothstep(0.70, 1.05, down)) * (1.0 - 0.6 * lotOf(lots, 35));
                double about = 6.5, much = 0.050;
                for (uint32_t i = 0; i < 3; ++i, about *= 2.1, much *= 0.52) {
                    const double weight = terrainOctaveWeight(2.4 * x * foot / about, minWavelengthM);
                    if (weight <= 0.0) { break; }
                    h += deep * weight * much * (0.30 - std::fabs(gradientNoise3(ray * about + side * (0.8 * down), n.seed + 27220u + i)) * 1.6);
                }
            }
            raise += tall * h * seen;
            const double on = seen * (1.0 - smoothstep(0.92, 1.12, x));
            what.cone = std::max(what.cone, on);
            what.cinders = std::max(what.cinders, on);
            what.aside = std::max(what.aside, seen * (1.0 - smoothstep(0.98, 1.33, x)));
            what.fresh = std::max(what.fresh, on * lotOf(lots, 35)); what.hue = std::max(what.hue, on * lotOf(lots, 35));
        });
    }
    what.lava *= smoothstep(0.0, 0.3, region);
    what.aside *= smoothstep(0.0, 0.3, region);
    what.cone *= smoothstep(0.0, 0.3, region);
    what.cinders = std::min(what.cinders, what.cone);
    what.aside *= smoothstep(0.0, 0.3, region);
    return raise;
}

// Soft rock planed by a wind that never turns: long keels with blunt heads, all pointing one way.
double yardangsAt(const NatureParams& n, const Vec3d& dir, double region, double minWavelengthM) {
    const double r = n.radiusM;
    const Vec3d pole(0.0, 0.0, 1.0), east = normalized(cross(pole, dir) + Vec3d(1.0e-9, 0.0, 0.0));
    const double turn = 1.5 * gradientNoise3(dir * (r / 260000.0), n.seed + 27300u);
    const Vec3d wind = east * std::cos(turn) + cross(dir, east) * std::sin(turn), across = cross(dir, wind);
    double h = 0.0;
    for (int o = 0; o < 5; ++o) {
        const bool small = o >= 3; // (three fleets of great ones through each other, and small ones in the lanes between)
        const double reach = small ? 150.0 - 40.0 * (o - 3) : 520.0 - 90.0 * o, tall = small ? 9.0 : 38.0 - 6.0 * o;
        const double seen = terrainFormWeight(0.16 * reach, minWavelengthM);
        if (seen <= 0.0) { break; }
        // The hull's outline is gnawed a little, or a fleet looks cast from one mould.
        const Vec3d place = bentDirection(dir, r, 0.30 * reach, 0.045 * reach, n.seed + 27310u + static_cast<uint32_t>(o));
        double hull = 0.0;
        eachNear(place, r, reach, small ? 0.7 : 0.95, n.seed + 27320u + static_cast<uint32_t>(o), [&](const Vec3d& at, uint64_t lots, double distance) {
            const double length = reach * (0.60 + 0.39 * lotOf(lots, 0)); // (never past the cells that eachNear looks into)
            if (distance > 0.7 * length) { return; }
            const Vec3d from = place - at;
            const double u = dot(from, wind) * r / length, v = std::fabs(dot(from, across)) * r, half = length * (0.100 + 0.050 * lotOf(lots, 10));
            if (u < -0.30 || u > 0.70) { return; }
            // A blunt head against the wind, widest just behind it, then a long tail that sinks and narrows to nothing.
            const double beam = u < 0.0 ? std::sqrt(std::max(0.0, 1.0 - u * u / 0.09)) : std::pow(1.0 - u / 0.70, 0.75);
            const double x = v / std::max(1.0e-6, half * beam);
            if (x >= 1.25) { return; }
            const double spine = smoothstep(-0.30, -0.17, u) * (1.0 - 0.72 * std::max(0.0, u) / 0.70);
            const double side = 0.80 * (1.0 - smoothstep(0.50, 1.25, x)) + 0.20 * (1.0 - std::min(1.0, x) * std::min(1.0, x));
            // (Never taller than its breadth allows: flanks beyond some fifty degrees are more than the ground's mesh can draw.)
            hull = std::max(hull, side * std::min(tall * spine * (0.55 + 0.45 * lotOf(lots, 20)), 0.72 * half * beam * std::min(1.0, 1.6 * spine)));
        });
        h = std::max(h, seen * hull);
    }
    return h * region;
}

// A great canyon: cliffs and slopes by turns from the rim down to a flat floor, with side arms that come in from both sides and
// die out in the tableland. Every cliff is a form in plan, tens of metres wide, and no step of the height, so a mesh can draw it.
// Returns how far down a place lies, 0 at the rim .. 1 on the floor.
double chasmAt(const NatureParams& n, const Vec3d& dir, double region, double minWavelengthM, Landform& what) {
    const double r = n.radiusM, wide = 34000.0, narrow = 7800.0, wall = 1150.0, bottom = 210.0;
    const double seen = terrainFormWeight(1400.0, minWavelengthM);
    if (seen <= 0.0) { return 0.0; }
    const Vec3d pole = std::fabs(dir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), u = normalized(cross(pole, dir)), v = cross(dir, u);
    // Metres to the line where a wandering noise is nought: its value over its own slope there.
    const auto line = [&](double size, double wander, double sway, uint32_t salt, double within) {
        const auto value = [&](const Vec3d& at) { return gradientNoise3(bentDirection(at, r, wander, sway, n.seed + salt) * (r / size), n.seed + salt + 8u); };
        const double here = value(dir);
        if (std::fabs(here) * size > 2.2 * within) { return 1.0e9; }
        const double step = 60.0, a = (value(dir + u * (step / r)) - here) / step, b = (value(dir + v * (step / r)) - here) / step;
        return std::fabs(here) / std::max(0.35 / size, std::sqrt(a * a + b * b));
    };
    const double main = line(wide, 7000.0, 1500.0, 27610u, 9000.0);
    if (main > 9000.0) { return 0.0; }
    // (0 at the rim, 1 at the foot; an arm is cut less deep the further it reaches back.)
    double e = 1.0 - (main - bottom) / wall;
    const double back = smoothstep(1200.0, 6800.0, main);
    if (back < 1.0) { e = std::max(e, (1.0 - (line(narrow, 2400.0, 420.0, 27630u, 1500.0) - 40.0) / (0.62 * wall)) * (1.0 - back)); }
    if (e < -0.35) { return 0.0; }
    // Buttresses and alcoves.
    double size = 900.0, much = 0.30 * smoothstep(-0.05, 0.22, e); // (none by themselves where an arm has died out)
    for (uint32_t o = 0; o < 5; ++o, size *= 0.42, much *= 0.50) {
        const double w = terrainOctaveWeight(size * 0.5, minWavelengthM);
        if (w <= 0.0) { break; }
        e += w * much * (0.24 - std::fabs(gradientNoise3(dir * (r / size), n.seed + 27650u + o)));
    }
    static constexpr double kAt[][2] = {{0.0, 0.0}, {0.05, 0.03}, {0.085, 0.25}, {0.27, 0.40}, {0.30, 0.55}, {0.345, 0.57}, {0.37, 0.67}, {0.62, 0.90}, {0.80, 0.975}, {1.0, 1.0}};
    double deep = e <= 0.0 ? 0.0 : 1.0;
    for (int k = 0; k + 1 < 10 && e > 0.0 && e < 1.0; ++k) {
        if (e < kAt[k + 1][0]) { deep = lerpd(kAt[k][1], kAt[k + 1][1], (e - kAt[k][0]) / (kAt[k + 1][0] - kAt[k][0])); break; }
    }
    deep = lerpd(smoothstep(0.0, 0.8, e), deep, terrainFormWeight(60.0, minWavelengthM)) * seen;
    what.canyon = std::max(what.canyon, region * smoothstep(0.0, 0.04, deep));
    what.floor = std::max(what.floor, region * smoothstep(0.93, 0.985, deep));
    what.aside = std::max(what.aside, region * smoothstep(-0.30, 0.0, e));
    return deep;
}

// Where a low coast meets the sea. In sheltered water the tide leaves mud, and drains off it through creeks that branch
// upward and die out in the marsh; on an open shore the waves throw up ridge behind ridge along the beach, and bars before it.
double strandAt(const NatureParams& n, const CreekTree* creeks, const Vec3d& dir, double h, double mapM, double sheltered, double minWavelengthM) {
    const double r = n.radiusM;
    double raise = 0.0;
    if (sheltered > 0.0) {
        double cut = 0.0, wide = 760.0;
        if (creeks) { cut = creeks->cutAt(dir, h, clampd(1.0 - 0.38 * h, 0.2, 1.25), minWavelengthM); }
        for (int i = 0; i < 4 && !creeks; ++i, wide *= 0.44) {
            const double w = 0.030 * wide * clampd(1.0 - 0.38 * h, 0.2, 1.25); // half its width: they open toward the sea
            const double seen = terrainOctaveWeight(3.0 * w, minWavelengthM);
            if (seen <= 0.0 || w <= 0.0) { break; }
            const Vec3d q = bentDirection(dir, r, 0.9 * wide, 0.20 * wide, n.seed + 27600u + static_cast<uint32_t>(i));
            const double off = std::fabs(gradientNoise3(q * (r / wide), n.seed + 27610u + static_cast<uint32_t>(i))) * 0.42 * wide;
            // (The small ones begin beside the great ones and never reach the open flat's middle.)
            const double top = 2.0 - 0.28 * i;
            const double here = (1.0 - smoothstep(top - 0.9, top, h)) * smoothstep(-2.6, -0.7, h);
            cut = std::max(cut, seen * here * (0.95 - 0.17 * i) * (1.0 - smoothstep(0.25 * w, 1.25 * w, off)));
        }
        // The marsh stands a step above the mud.
        const double edge = h - 0.80 - 0.22 * gradientNoise3(dir * (r / 210.0), n.seed + 27630u) - 0.10 * gradientNoise3(dir * (r / 47.0), n.seed + 27631u) * terrainOctaveWeight(47.0, minWavelengthM);
        raise += sheltered * (0.32 * smoothstep(-0.05, 0.05, edge) * (1.0 - smoothstep(1.2, 2.6, h)) - cut);
        // When the tide has gone water stays behind in every low place of the flat, in pools from some metres to a hundred across, a hand or two deep. (They
        // reach below the sea's level, and its sheet shows there.)
        const double flat = creeks ? sheltered * smoothstep(0.02, 0.14, h) * (1.0 - smoothstep(0.42, 0.78, h)) * (1.0 - smoothstep(0.02, 0.25, cut)) : 0.0;
        if (flat > 0.0) {
            const Vec3d q = bentDirection(dir, r, 26.0, 7.0, n.seed + 27650u);
            const double much = 0.10 + 0.22 * smoothstep(-0.25, 0.30, gradientNoise3(dir * (r / 310.0), n.seed + 27651u)); // (some stretches full of them, others nearly dry)
            double pool = 0.0; int i = 0;
            for (const double across : {74.0, 27.0, 9.5}) {
                const double seen = terrainOctaveWeight(0.6 * across, minWavelengthM);
                if (seen > 0.0) { pool = std::max(pool, seen * smoothstep(0.40 - much, 0.66 - much, gradientNoise3(q * (r / across), n.seed + 27652u + static_cast<uint32_t>(i)) + 0.04 * i)); }
                ++i;
            }
            raise -= flat * pool * (std::max(h, 0.0) + 0.24 * pool);
        }
    }
    if (sheltered < 1.0) {
        const double much = (1.0 - sheltered) * (1.0 - n.shores) * terrainOctaveWeight(70.0, minWavelengthM); // (shoreForm lays its own)
        const double sway = 0.5 * gradientNoise3(dir * (r / 900.0), n.seed + 27640u) + 0.16 * gradientNoise3(dir * (r / 210.0), n.seed + 27641u);
        // (Counted along the map's own height, so that they run with the coast as it was when each was the beach.)
        const double line = 0.5 + 0.5 * std::cos(2.0 * kPi * (mapM / 0.85 + sway));
        raise += much * 0.75 * line * line * smoothstep(1.0, 2.0, h) * (1.0 - smoothstep(4.5, 9.0, h));
        const double bar = 0.5 + 0.5 * std::cos(2.0 * kPi * (mapM / 1.1 + 1.6 * sway));
        raise += much * 0.85 * bar * bar * bar * smoothstep(-2.6, -1.0, h) * (1.0 - smoothstep(-0.5, 0.2, h)) * smoothstep(-0.15, 0.25, gradientNoise3(dir * (r / 640.0), n.seed + 27642u));
    }
    return raise * n.strand;
}

} // namespace

// Rise over run of the broad ground round a place, from a ring wide enough that it never drops to nothing on the top of a swell.
template <class Broad>
double ringSlope(const Vec3d& dir, double radiusM, const Broad& broad) {
    const double step = 220.0 / radiusM, here = broad(dir);
    const Vec3d e = normalized(cross(std::fabs(dir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), dir)), n = cross(dir, e);
    double sum = 0.0;
    for (const Vec3d& to : {e, e * -1.0, n, n * -1.0}) { const double d = broad(normalized(dir + to * step)) - here; sum += d * d; }
    return std::sqrt(0.5 * sum) / 220.0;
}

// Where the land runs into the sea at a slope of one in thousands, every bump of a hand's breadth is an island: the shore breaks up into
// specks of land and water half a kilometre wide. No real shore does: the waves lay the sand they stir up along one line. How far that
// line is follows from height and slope of the broad ground, and the beach is laid along it: a foreshore of one in fourteen, the berm,
// the dunes with their gaps, low dry ground behind; before it a terrace with a bar, and then water deep enough to be sea.
double TerrainModel::shoreForm(const Vec3d& dir, double heightM, double slope, double open, double minWavelengthM, double& quiet) const {
    const double r = Params.radiusM;
    const uint32_t seed = Params.seed + 27700u;
    // (The slope is that of a wide ring, hinterland and all: a beach before hills reads far steeper than it is.)
    const double low = (1.0 - smoothstep(1.0 / 11.0, 1.0 / 5.0, slope)) * (1.0 - smoothstep(3.6, 5.6, std::fabs(heightM)));
    const double room = 1.0 - smoothstep(1.0 / 60.0, 1.0 / 22.0, slope); // for dunes behind the beach and a bar before it
    quiet = lerpd(1.0, lerpd(0.03, 1.0, smoothstep(0.0, 1.1, std::fabs(heightM))), low);
    const double share = low * open;
    if (share <= 0.0) { return heightM; }
    // Metres to the waterline, seaward below 0; the waves draw it in long bights and in cusps some thirty metres apart.
    const double off = heightM / std::max(slope, 2.0e-5) + 11.0 * gradientNoise3(dir * (r / 230.0), seed + 6u) + 3.0 * gradientNoise3(dir * (r / 38.0), seed + 7u) * terrainOctaveWeight(38.0, minWavelengthM);
    const double sway = gradientNoise3(dir * (r / 420.0), seed), wide = 1.0 + 0.45 * gradientNoise3(dir * (r / 1900.0), seed + 1u);
    double formed;
    if (off >= 0.0) {
        const double x = off / wide, seen = terrainOctaveWeight(30.0, minWavelengthM);
        const double berm = 1.25 + 0.35 * sway, beach = berm * (1.0 - std::exp(-x / 16.0)) - 0.30 * smoothstep(24.0, 48.0, x);
        // (Two ridges: the young one near the beach is broken by gaps, the old one behind it lower and rounder.)
        const double lump = gradientNoise3(dir * (r / 95.0), seed + 2u) + 0.35 * gradientNoise3(dir * (r / 33.0), seed + 3u) * terrainOctaveWeight(33.0, minWavelengthM);
        const double a = (x - 78.0 - 14.0 * sway) / 24.0, b = (x - 158.0 - 34.0 * sway) / 42.0;
        const double stand = lerpd(0.25, 1.0, smoothstep(-0.42, 0.10, lump)) * smoothstep(-0.30, 0.10, gradientNoise3(dir * (r / 2600.0), seed + 4u));
        const double dunes = room * seen * stand * (3.6 * std::exp(-a * a) + 2.2 * std::exp(-b * b)) * (1.0 + 0.5 * lump);
        const double back = beach * (1.0 - 0.45 * smoothstep(60.0, 260.0, x)); // what the ground behind is lifted to
        const double soft = 0.5, gap = heightM - back;
        const double ground = gap > soft ? heightM : gap < -soft ? back : back + (gap + soft) * (gap + soft) / (4.0 * soft);
        formed = ground + dunes;
    } else {
        const double x = -off / wide, bar = (x - 92.0 - 16.0 * sway) / 20.0;
        const double floor = -1.1 * (1.0 - std::exp(-x / 13.0)) - 2.9 * smoothstep(40.0, 620.0, x)
                             + 0.75 * room * std::exp(-bar * bar) * smoothstep(-0.25, 0.15, gradientNoise3(dir * (r / 240.0), seed + 5u)) * terrainOctaveWeight(40.0, minWavelengthM);
        const double soft = 0.4, gap = floor - heightM;
        formed = gap > soft ? heightM : gap < -soft ? floor : floor - (gap + soft) * (gap + soft) / (4.0 * soft);
    }
    return lerpd(heightM, formed, share);
}

// A wave grows with the open water the wind has before it (its fetch), and a swell comes in only from where there is sea. So: how far one
// sees over water, all round, on the map's own heights.
double TerrainModel::openWaterAt(const Vec3d& dir) const {
    if (!Nature) { return 1.0; }
    constexpr double kReach[] = {350.0, 800.0, 1500.0, 2600.0, 4200.0, 6500.0}; constexpr int kWays = 12;
    const NatureMap& map = *Nature->map;
    const Vec3d east = normalized(cross(std::fabs(dir.z) < 0.98 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), dir)), north = cross(dir, east);
    double sum = 0.0;
    for (int k = 0; k < kWays; ++k) {
        const double a = 2.0 * kPi * k / kWays; const Vec3d way = east * std::cos(a) + north * std::sin(a); double seen = 0.0;
        for (const double far : kReach) { if (map.formAt(normalized(dir + way * (far / Nature->p.radiusM)), 0.3 * far).heightM > 0.0) { break; } seen = far; }
        sum += seen / kReach[5];
    }
    return smoothstep(0.17, 0.42, sum / kWays);
}

// How far a shore is closed in by land, 0 to 1.
double TerrainModel::shelterAt(const Vec3d& dir) const {
    if (!Nature) { return 0.0; }
    const NatureMap& map = *Nature->map;
    const double sway = gradientNoise3(dir * (Nature->p.radiusM / 5200.0), Nature->p.seed + 27650u), wide = map.formAt(dir, 7000.0).heightM;
    if (Nature->p.shores <= 0.0) { return smoothstep(-16.0, 0.0, wide + 9.0 * sway); }
    // (The height alone would call all that lies inland a bay and all before it open sea, with the change along the waterline itself. In a
    // bay the land stands higher the wider one looks; on a straight coast it is the same at every width, on the beach as before and behind it.)
    const NatureSample near = map.at(dir, 2500.0);
    return smoothstep(0.30, 0.62, 0.42 + 0.030 * (wide - near.heightM) + 0.40 * sway + 0.25 * (near.alluvium - 0.4));
}

// What stands on the map's own ground at a place, and what it is made of, for the height and for the colour alike.
// A plain is not flat to a walker: the last storm ran over it in tracks side by side straight down the fall, each cut a little into
// the ground, and between them it swells and sinks, with mounds where scrub has caught the dust.
double plainsAt(const NatureParams& n, const Vec3d& dir, const NatureSample& m, double open, double minWavelengthM, Landform& what) {
    const double r = n.radiusM, fall = length(m.uphill);
    double raise = 0.0;
    if (n.washes > 0.0 && terrainOctaveWeight(17.0, minWavelengthM) > 0.0) {
        const double ran = open * smoothstep(0.003, 0.010, fall) * smoothstep(-0.25, 0.15, gradientNoise3(dir * (r / 2600.0), n.seed + 28110u));
        if (ran > 0.0) {
            const Vec3d down = m.uphill * (-1.0 / fall);
            const Vec3d q = dir + Vec3d(gradientNoise3(dir * (r / 170.0), n.seed + 28111u), gradientNoise3(dir * (r / 170.0), n.seed + 28112u), gradientNoise3(dir * (r / 170.0), n.seed + 28113u)) * (24.0 / r);
            double wide = 52.0, deep = 1.0;
            for (uint32_t i = 0; i < 2; ++i, wide *= 0.36, deep *= 0.38) {
                const double weight = terrainOctaveWeight(0.55 * wide, minWavelengthM);
                if (weight <= 0.0) { break; }
                double here = 0.0;
                for (int k = -4; k <= 4; ++k) { here += gradientNoise3((q + down * (0.9 * k * wide / r)) * (r / wide), n.seed + 28114u + i); }
                const double cut = smoothstep(0.85, 1.40, here) * ran * weight; // (a flat bed between low banks)
                raise -= n.washes * deep * cut * lerpd(0.45, 1.0, smoothstep(1.1, 2.6, here));
                what.wash = std::max(what.wash, cut * (i == 0 ? 1.0 : 0.7));
            }
        }
    }
    if (n.hummocks > 0.0 && n.bumps <= 0.0) {
        double wide = 120.0, much = 0.85;
        for (int i = 0; i < 3; ++i, wide *= 0.40, much *= 0.46) {
            const double weight = terrainOctaveWeight(wide, minWavelengthM);
            if (weight <= 0.0) { return raise; }
            const double swell = open * weight * much * gradientNoise3(dir * (r / wide), octaveSeed(n.seed + 28120u, i));
            raise += n.hummocks * swell;
        }
        if (const double weight = terrainOctaveWeight(4.0, minWavelengthM); weight > 0.0) {
            const double crowd = smoothstep(-0.05, 0.35, gradientNoise3(dir * (r / 85.0), n.seed + 28130u)) * (1.0 - what.wash);
            if (crowd > 0.0) {
                const double mound = open * weight * crowd * smoothstep(0.22, 0.62, gradientNoise3(dir * (r / 9.0), n.seed + 28131u));
                raise += n.hummocks * 0.42 * mound;
            }
        }
    }
    return raise;
}

// How lively a stretch of country is, and its swells. Their hollows are narrower than their backs and longer down the fall than across it.
constexpr double kSwellWideM[] = {210.0, 84.0}, kSwellTallM[] = {2.6, 0.50}, kDrySwellTallM[] = {6.6, 2.5}; // (green country lies gentle: about 0.5 to 3 m in 30 to 150; a desert world's plains are livelier)
double swellTall(const NatureParams& n, int i) { return n.sea ? kSwellTallM[i] : kDrySwellTallM[i]; }
double livelyAt(const NatureParams& n, const Vec3d& dir, const NatureSample& m) {
    const double r = n.radiusM;
    return lerpd(0.40, 1.75, smoothstep(-0.42, 0.46, gradientNoise3(dir * (r / 5200.0), n.seed + 28600u) + 0.55 * gradientNoise3(dir * (r / 1300.0), n.seed + 28601u))) * (1.0 - 0.55 * smoothstep(0.30, 0.75, m.alluvium)) * (n.sea ? lerpd(0.55, 1.0, smoothstep(0.26, 0.48, m.rain)) : 1.0);
}
double swellBack(const NatureParams& n, const Vec3d& dir, const NatureSample& m, int i) {
    const double r = n.radiusM, fall = length(m.uphill), wide = kSwellWideM[i];
    const uint32_t seed = n.seed + 28600u, k = static_cast<uint32_t>(i);
    const auto noise = [&](const Vec3d& at, double w, uint32_t salt) { return gradientNoise3(at * (r / w), seed + salt); };
    const Vec3d down = fall > 1.0e-6 ? m.uphill * (-1.0 / fall) : Vec3d(0.0, 0.0, 0.0);
    const Vec3d q = dir + Vec3d(noise(dir, 1.7 * wide, 4 + 3 * k), noise(dir, 1.7 * wide, 5 + 3 * k), noise(dir, 1.7 * wide, 6 + 3 * k)) * (0.45 * wide / r);
    const double drawn = smoothstep(0.008, 0.05, fall) * 0.55 * wide / r;
    const double x = (noise(q - down * drawn, wide, 10 + k) + noise(q, wide, 10 + k) + noise(q + down * drawn, wide, 10 + k)) / 3.0;
    return 0.62 * x + 0.24 * (1.0 - std::exp(-x * x / 0.018)) - 0.13; // (the line where the wave crosses nought is a hollow)
}
double swellAt(const NatureParams& n, const Vec3d& dir, const NatureSample& m, int i) { return n.bumps * livelyAt(n, dir, m) * swellTall(n, i) * swellBack(n, dir, m, i); }

// No ground that anybody walks on is level. What it does has causes, and each kind of country has its own (measured beside lidar surveys,
// Tools/planet_lab/lidar.py and more/bumps.cpp): backs with hollows between them that lead down the fall; on valley floors the beds that the river
// has left; in old woods the pit and the mound of every tree that a storm has thrown; tussocks in the wet, earth caught by bushes in the dry.
// Some stretches are lively and some are calm. Nowhere steeper than one walks.
// wood: 1 where trees stand. There the ground is that of old roots and pits; the turf outside is what beasts, wind and frost leave of it, a hand high.
double bumpsAt(const NatureParams& n, const Vec3d& dir, const NatureSample& m, double wood, double much, double minWavelengthM, Landform& what) {
    const double r = n.radiusM;
    const uint32_t seed = n.seed + 28600u;
    const auto noise = [&](const Vec3d& at, double wide, uint32_t salt) { return gradientNoise3(at * (r / wide), seed + salt); };
    const double wet = smoothstep(0.34, 0.56, m.rain), valley = smoothstep(0.30, 0.75, m.alluvium);
    const double lively = livelyAt(n, dir, m);
    const auto open = [&](double share) { return n.sea ? lerpd(share * n.turf, 1.0, wood) : n.turf; };
    double raise = 0.0, lie = 0.0;
    for (int i = 0; i < 2; ++i) {
        const double weight = terrainOctaveWeight(0.42 * kSwellWideM[i], minWavelengthM);
        if (weight <= 0.0) { return much * raise; }
        const double back = swellBack(n, dir, m, i);
        raise += lively * weight * swellTall(n, i) * back;
        lie += weight * (i == 0 ? 2.4 : 1.6) * back;
    }
    what.rise = clampd(what.rise + much * std::min(1.0, lively) * lie, -1.0, 1.0);
    // Beds that the river has left on its valley's floor: they wind, run dry and are half filled.
    if (const double weight = terrainOctaveWeight(16.0, minWavelengthM); weight > 0.0 && valley > 0.0) {
        const Vec3d q = dir + Vec3d(noise(dir, 95.0, 20), noise(dir, 95.0, 21), noise(dir, 95.0, 22)) * (34.0 / r);
        const double x = noise(q, 330.0, 23), kept = smoothstep(-0.12, 0.22, noise(dir, 240.0, 24)), bed = std::exp(-x * x / 0.006) * kept;
        raise += weight * valley * (0.25 * kept * std::exp(-x * x / 0.03) - 0.85 * bed);
        what.rise = clampd(what.rise - much * weight * valley * bed, -1.0, 1.0);
    }
    // Hummocks, in patches: one runs into the next, with trampled hollows between them.
    if (const double weight = terrainOctaveWeight(13.0, minWavelengthM); weight > 0.0) {
        const double patch = smoothstep(-0.20, 0.32, noise(dir, 260.0, 30) + 0.5 * noise(dir, 70.0, 31));
        const double a = noise(dir, 26.0, 32), b = noise(dir, 11.0, 33);
        const double high = lerpd(n.turf * (0.34 * a + 0.12 * b), 1.35 * a + 0.50 * b + 0.45 * patch * smoothstep(0.02, 0.42, a + 0.4 * b), n.sea ? wood : n.turf);
        raise += weight * lerpd(0.80, 1.0, wet) * std::min(1.3, lively) * (0.25 + 0.75 * patch) * high;
        what.hump = (1.0 - wood) * weight * (0.25 + 0.75 * patch) * (1.35 * a + 0.50 * b);
    }
    if (const double weight = terrainOctaveWeight(4.5, minWavelengthM); weight > 0.0) {
        // Where a tree went over its roots tore out a pit and left the earth beside it, all to the same side, that of the storm. Old ones are nearly healed.
        // (Not on a desert world: its damp poles never bore a tree.)
        if (const double old = n.sea ? wet * smoothstep(-0.25, 0.20, noise(dir, 190.0, 40)) : 0.0; old > 0.0) {
            const Vec3d storm = normalized(cross(dir, Vec3d(0.31, 0.22, 0.925))) * (2.6 / r);
            const auto thrown = [&](const Vec3d& at) { return smoothstep(0.17, 0.46, noise(at, 5.6, 41)); };
            raise += open(0.12) * weight * old * (0.50 * thrown(dir) - 0.38 * thrown(dir + storm));
            // Between them the feet of trees that stand or stood here, one to every few strides, with trodden and washed hollows between.
            if (const double fine = terrainOctaveWeight(2.4, minWavelengthM); fine > 0.0) {
                raise += open(0.25) * fine * old * 0.27 * (smoothstep(-0.10, 0.42, noise(dir, 2.9, 44)) - 0.35);
            }
        }
        // Earth and sand that bushes have caught about their feet.
        if (wet < 1.0) {
            const double crowd = smoothstep(-0.05, 0.35, noise(dir, 85.0, 42)) * (1.0 - what.wash), mound = crowd * smoothstep(0.20, 0.62, noise(dir, 8.0, 43));
            raise += open(0.18) * weight * (1.0 - wet) * 0.75 * mound;
            what.mound = much * weight * (1.0 - wet) * mound;
        }
    }
    // Tussocks and worn ground, a stride across.
    if (const double weight = terrainOctaveWeight(2.6, minWavelengthM); weight > 0.0) {
        const double damp = wet * smoothstep(-0.1, 0.4, noise(dir, 48.0, 50) - 0.45 * what.rise);
        raise += open(0.35) * weight * lerpd(0.16, 0.34, damp) * (noise(dir, 3.4, 51) + 0.6 * noise(dir, 6.1, 52));
    }
    return much * raise;
}

// Hills and low ridges of the low country, 20 to 150 m high and half a kilometre to five wide, so that something stands on the skyline from most places (measured against
// surveyed ordinary country: more/skyline.cpp, skyline.py). By region: old rock worn to round hills; beds that lean, whose broken edge stands up as a long ridge, steep on one
// side with a band of rock along its top, a gentle back on the other; and between them plains that stay plains. clear: RiverSample::clear; no hill stands in a river's way.
double hillsAt(const NatureParams& n, const Vec3d& dir, const NatureSample& m, double clear, double minWavelengthM, double within6 = 0.0) { // (within6: how rugged over 6 km)
    if (n.hills <= 0.0 || clear <= 0.0 || terrainFormWeight(700.0, minWavelengthM) <= 0.0) { return 0.0; }
    const double much = (1.0 - smoothstep(0.075, 0.15, m.rugged)) * (n.sea ? smoothstep(14.0, 70.0, m.heightM) : 1.0) * (1.0 - smoothstep(2.0, 14.0, m.sandM)) * (1.0 - smoothstep(0.45, 0.90, m.alluvium))
                      * (1.0 - 0.75 * smoothstep(0.30, 0.52, m.flow));
    if (much <= 0.0) { return 0.0; }
    const double r = n.radiusM;
    const uint32_t seed = n.seed + 28900u;
    const auto noise = [&](const Vec3d& at, double wide, uint32_t salt) { return gradientNoise3(at * (r / wide), seed + salt); };
    const double where = noise(dir, 62000.0, 0) + 0.45 * noise(dir, 19000.0, 1), need = 0.30 - 0.62 * n.hills - 0.24 * n.downs, region = smoothstep(need - 0.10, need + 0.22, where);
    if (region <= 0.0) { return 0.0; }
    const double tall = lerpd(30.0 + 30.0 * n.downs, 155.0 + 80.0 * n.downs, smoothstep(-0.35, 0.50, noise(dir, 13000.0, 2) + 0.4 * noise(dir, 5200.0, 3))), leaning = smoothstep(-0.05, 0.10, noise(dir, 41000.0, 4) + 0.35 * (m.hard - 0.3));
    double raise = 0.0;
    if (n.downs > 0.0) { // (what the hills stand on: long backs with broad valleys between, which the brooks then follow)
        const Vec3d q = bentDirection(dir, r, 5200.0, 850.0, seed + 31u);
        const double x = noise(q, 5400.0, 32) + 0.34 * noise(q, 2500.0, 33), on = clampd((x + 0.30) / 0.95, 0.0, 1.0);
        raise += n.downs * lerpd(70.0, 170.0, smoothstep(-0.3, 0.4, noise(dir, 24000.0, 34))) * on * on * (3.0 - 2.0 * on);
    }
    if (leaning < 1.0) {
        const Vec3d q = bentDirection(dir, r, 2100.0, 320.0, seed + 5u);
        double x = noise(q, 2200.0, 8) + 0.50 * noise(q, 1000.0, 9);
        if (const double w = terrainOctaveWeight(520.0, minWavelengthM); w > 0.0) { x += 0.22 * w * noise(q, 520.0, 10); }
        const double on = clampd((x + 0.10) / 0.85, 0.0, 1.0);
        raise += (1.0 - leaning) * tall * on * (0.35 + 1.05 * on - 0.40 * on * on);
    }
    if (leaning > 0.0) {
        // (Drawn out along their strike, which bends over tens of kilometres; the lines where the noise crosses nought are the edges.)
        // (Their edges ran dead straight for kilometres: seen from the air as scratches. Two answers mixed, not two measures: a measure that changes along the way would press the hills together.)
        const bool kLoose = n.flanks > 0.0;
        double asWasAt(const NatureParams& n, const Vec3d& dir);
        const double loose = kLoose ? asWasAt(n, dir) * smoothstep(0.072, 0.096, within6) : 0.0; // (only with the new slopes: elsewhere the edges stay where they were)
        const Vec3d axis(0.48, 0.62, 0.62), turned = bentDirection(dir, r, 30000.0, 9000.0, seed + 11u);
        const auto lineOf = [&](double bend, double drawn, double fine) { const Vec3d b = bentDirection(turned, r, 2600.0, bend, seed + 14u); return noise(b - axis * (drawn * dot(b, axis)), 2900.0, 17) + fine * noise(dir, 700.0, 18); };
        double s = loose <= 0.0 ? lineOf(260.0, 0.72, 0.06) : loose >= 1.0 ? lineOf(560.0, 0.50, 0.16) : lerpd(lineOf(260.0, 0.72, 0.06), lineOf(560.0, 0.50, 0.16), loose);
        const double near = terrainOctaveWeight(120.0, minWavelengthM);
        if (near > 0.0) { s += near * (0.016 * noise(dir, 170.0, 19) + 0.007 * noise(dir, 62.0, 20)); } // (spurs and notches of the edge)
        const double kept = smoothstep(-0.42, 0.12, noise(dir, 5600.0, 21) + 0.35 * noise(dir, 1700.0, 22)); // (streams have cut through it here and there)
        const double scarp = smoothstep(-0.125, 0.004, s), back = s > 0.0 ? std::exp(-s * s / 0.055) * (1.0 - smoothstep(0.35, 0.60, s)) : 1.0, high = tall * kept * (0.62 + 0.38 * scarp);
        // The hard bed itself: a wall of some metres under the top, whole for a stretch and then fallen.
        const double band = terrainOctaveWeight(26.0, minWavelengthM), stands = band > 0.0 ? band * smoothstep(-0.10, 0.20, noise(dir, 420.0, 23)) * smoothstep(0.25, 0.6, kept) : 0.0, bed = 3.0 + 0.085 * tall;
        raise += leaning * (high * (scarp - 0.10 * smoothstep(-0.125, -0.05, s)) * back + stands * bed * (smoothstep(-0.0065, 0.0, s) - 0.8 * smoothstep(-0.05, 0.004, s)) * back);
    }
    return much * region * clear * raise;
}

// Drainage finer than the baked map's cells: points strewn one to a cell over a cube face, each sending its water to the lowest of its eight neighbours on
// the map's own height. That makes real trees of lines, none of which closes on itself, broader the more land they drain, and places where nothing runs
// out. A finer net sees the coarser one's lines as low ground and runs into them. The same answer for everyone: what a point drains is counted eight steps up only.
struct RunoffNet {
    static constexpr int kSide = 32, kMargin = 11, kAll = kSide + 2 * kMargin;
    struct Point { Vec3d at; double height = 0.0; int to = -1; float drains = 0.0f; float lot = 0.0f; Vec3d run; double runs = 1.0, least = 0.0; }; // (run: to where its water goes, runs: that squared, least: the lower end)
    const void* map = nullptr;
    int face = -1, i0 = 0, j0 = 0, cells = 0;
    std::vector<Point> points;
};
struct Runoff { double offM = 1.0e9, drains = 0.0, panAt = 1.0e9, panM = 0.0; }; // (panAt: how far from the nearest pan's middle, in radii of panM metres)

constexpr double kRunoffApartM[] = {390.0, 105.0, 1100.0, 430.0}; // (2 and 3: the side valleys of hill country and the hollows between its ribs, flankedAt)
struct Lie { Vec3d up; double foot = 0.0, crest = 0.0, crag = 0.0; }; // which way it rises; 0 on a valley's floor .. 1 up on the flank; 0 on the line where two flanks meet .. 1 away from it
double flankedAt(const NatureMap& map, const NatureParams& n, const Vec3d& at, int order, double rise, Lie* lies);
double flankRise(double rugged, const Vec3d& uphill);
double sheerAt(const NatureMap& map, const Vec3d& at, double nearby, double wide);
double bluffAt(const NatureParams& n, const Vec3d& dir);
double raisedAt(const NatureMap& map, const Vec3d& at, const NatureSample& m);
double asWasAt(const NatureParams& n, const Vec3d& dir);
double gorgeCountry(const NatureParams& n, const Vec3d& dir);
Runoff runoffAt(const NatureMap& map, const NatureParams& n, const Vec3d& dir, int order);
int runoffCells(const NatureParams& n, int order) { return static_cast<int>(std::round(n.radiusM * (kPi / 2.0) / kRunoffApartM[order])); }

const RunoffNet& runoffNetAt(const NatureMap& map, const NatureParams& n, const FaceUv& uv, int i, int j, int order) {
    const double r = n.radiusM, apart = kRunoffApartM[order];
    const int cells = runoffCells(n, order);
    static thread_local std::unique_ptr<RunoffNet[]> kept;
    if (!kept) { kept.reset(new RunoffNet[32]); }
    const int bi = i / RunoffNet::kSide, bj = j / RunoffNet::kSide, i0 = bi * RunoffNet::kSide - RunoffNet::kMargin, j0 = bj * RunoffNet::kSide - RunoffNet::kMargin;
    RunoffNet& net = kept[static_cast<size_t>(8 * order + ((bi + 3 * bj + 5 * uv.face) & 7))];
    constexpr int A = RunoffNet::kAll;
    if (net.map != &map || net.face != uv.face || net.i0 != i0 || net.j0 != j0 || net.cells != cells) {
        std::vector<RunoffNet::Point> points(static_cast<size_t>(A * A));
        const uint32_t seed = n.seed + 28400u + 40u * static_cast<uint32_t>(order);
        for (int b = 0; b < A; ++b) {
            for (int a = 0; a < A; ++a) {
                RunoffNet::Point& p = points[static_cast<size_t>(b * A + a)];
                const uint64_t id = mix64((static_cast<uint64_t>(static_cast<uint32_t>(i0 + a)) << 32 | static_cast<uint32_t>(j0 + b)) ^ mix64(static_cast<uint64_t>(seed) * 8u + static_cast<uint64_t>(uv.face)));
                const double jx = 0.12 + 0.76 * hashToUnit(id), jy = 0.12 + 0.76 * hashToUnit(mix64(id + 1u));
                p.at = faceUvToDirection(uv.face, (i0 + a + jx) * 2.0 / cells - 1.0, (j0 + b + jy) * 2.0 / cells - 1.0);
                p.lot = static_cast<float>(hashToUnit(mix64(id + 2u)));
                if (order == 3) { continue; } // (below)
                const NatureSample here = map.at(p.at, 0.0);
                p.height = here.heightM + 0.0022 * apart * gradientNoise3(p.at * (r / (2.6 * apart)), seed + 1u);
                if (order == 2) { p.height = here.heightM + raisedAt(map, p.at, here); continue; }
                if (n.draws > 0.0) { // (water goes round a hill, and the small lines round the swells too)
                    p.height += hillsAt(n, p.at, here, 1.0, 200.0, n.flanks > 0.0 ? map.at(p.at, 6000.0).rugged : 0.0);
                    if (order > 0) { p.height += swellAt(n, p.at, here, 0); }
                }
            }
        }
        if (order == 3) { for (RunoffNet::Point& p : points) { const NatureSample wide = map.at(p.at, 3000.0); p.height = flankedAt(map, n, p.at, 2, flankRise(wide.rugged, wide.uphill), nullptr); } } // (the small ones run down the flanks of the large)
        if (order == 1) { // (asked after the loop above, which the coarser net does not touch: it is kept in its own places of the table)
            for (RunoffNet::Point& p : points) { const Runoff big = runoffAt(map, n, p.at, order - 1); p.height -= 2.6 * std::exp(-big.offM / 130.0) * smoothstep(0.5, 4.0, big.drains); }
        }
        std::vector<float> now(points.size(), 1.0f), next(points.size());
        for (int b = 1; b + 1 < A; ++b) {
            for (int a = 1; a + 1 < A; ++a) {
                RunoffNet::Point& p = points[static_cast<size_t>(b * A + a)];
                double low = p.height;
                for (int q = -1; q <= 1; ++q) { for (int s = -1; s <= 1; ++s) { const int k = (b + q) * A + a + s; if (points[static_cast<size_t>(k)].height < low) { low = points[static_cast<size_t>(k)].height; p.to = k; } } }
            }
        }
        for (int step = 0; step < 8; ++step) {
            std::fill(next.begin(), next.end(), 0.0f);
            for (size_t k = 0; k < points.size(); ++k) { points[k].drains += now[k]; if (points[k].to >= 0) { next[static_cast<size_t>(points[k].to)] += now[k]; } }
            now.swap(next);
        }
        for (RunoffNet::Point& p : points) { const RunoffNet::Point& end = p.to < 0 ? p : points[static_cast<size_t>(p.to)]; p.run = end.at - p.at; p.runs = std::max(dot(p.run, p.run), 1.0e-30); p.least = std::min(p.height, end.height); }
        net.map = &map; net.face = uv.face; net.i0 = i0; net.j0 = j0; net.cells = cells;
        net.points.swap(points);
    }
    return net;
}

Runoff runoffAt(const NatureMap& map, const NatureParams& n, const Vec3d& dir, int order) {
    constexpr int A = RunoffNet::kAll;
    const double r = n.radiusM, apart = kRunoffApartM[order];
    const int cells = runoffCells(n, order);
    const FaceUv uv = directionToFaceUv(dir);
    const int i = std::min(cells - 1, static_cast<int>((uv.u + 1.0) * 0.5 * cells)), j = std::min(cells - 1, static_cast<int>((uv.v + 1.0) * 0.5 * cells));
    const RunoffNet& net = runoffNetAt(map, n, uv, i, j, order);
    const int i0 = net.i0, j0 = net.j0;
    Runoff out;
    double best = 1.0e9;
    for (int b = j - j0 - 2; b <= j - j0 + 2; ++b) {
        for (int a = i - i0 - 2; a <= i - i0 + 2; ++a) {
            const RunoffNet::Point& p = net.points[static_cast<size_t>(b * A + a)];
            const Vec3d off = dir - p.at;
            // Pans: where nothing runs out, and strung along the slack stretches of a line, of all sizes, many small and few great.
            const double lot = static_cast<double>(p.lot);
            const double pan = p.to < 0 ? (lot < 0.55 ? 24.0 + 30.0 * std::sqrt(static_cast<double>(p.drains)) * (0.3 + lot) : 0.0) : p.drains >= 3.0f && lot < 0.20 ? 9.0 + 3300.0 * lot * lot : 0.0;
            if (pan > 0.0 && length(off) * r < out.panAt * pan) { out.panAt = length(off) * r / pan; out.panM = pan; }
            if (p.to < 0) { continue; }
            const RunoffNet::Point& q = net.points[static_cast<size_t>(p.to)];
            const Vec3d& run = p.run;
            const double t = saturate(dot(off, run) / p.runs), d = length(off - run * t) * r;
            const double drains = lerpd(static_cast<double>(p.drains), std::min(static_cast<double>(q.drains), static_cast<double>(p.drains) + 1.0), t), score = d - 0.03 * apart * std::sqrt(drains);
            if (score < best) { best = score; out.offM = d; out.drains = drains; }
        }
    }
    return out;
}

// The lines wind: by a third of their distance in wide bends and by a sixth in small ones.
Vec3d runoffBent(const NatureParams& n, const Vec3d& dir, int order) {
    const double r = n.radiusM, apart = kRunoffApartM[order];
    const uint32_t seed = n.seed + 28340u + 8u * static_cast<uint32_t>(order);
    const auto bend = [&](double wide, uint32_t salt) { return Vec3d(gradientNoise3(dir * (r / wide), seed + salt), gradientNoise3(dir * (r / wide), seed + salt + 1u), gradientNoise3(dir * (r / wide), seed + salt + 2u)) * (wide / r); };
    // (The flanks and the fans ask for the same place: kept from the first time.)
    struct Last { Vec3d dir, value; uint32_t seed = 0; double r = 0.0; };
    static thread_local Last kept[4];
    Last& last = kept[order & 3];
    if (last.seed != seed || last.r != r || last.dir.x != dir.x || last.dir.y != dir.y || last.dir.z != dir.z) { last.value = normalized(dir + bend(0.62 * apart, 0u) * 0.30 + bend(0.17 * apart, 3u) * 0.26); last.dir = dir; last.seed = seed; last.r = r; }
    return last.value;
}
double runoffRegion(const NatureParams& n, const Vec3d& dir, double soil) { // (ground that drinks its rain has fewer lines)
    return smoothstep(-0.42, 0.05, gradientNoise3(dir * (n.radiusM / 4300.0), n.seed + 28326u) + 0.15 * soil);
}
double faceEdgeFade(const NatureParams& n, const Vec3d& dir) { // (along the edges of the cube's faces the nets do not meet, and end)
    const FaceUv uv = directionToFaceUv(dir);
    return smoothstep(150.0, 900.0, (1.0 - std::max(std::fabs(uv.u), std::fabs(uv.v))) * n.radiusM * 0.75);
}

// The small valleys of ordinary country. Waviness without a cause reads as level ground however high it is; what the eye takes for relief are hollows that lead
// somewhere: a floor, a flank, the break where it meets the back above, and the old bed of a stream with its cut banks. They lie along the very lines that
// plainsMarks colours. Every line counts and the deepest wins, so that nothing steps where one line gives way to the next.
double drawsAt(const NatureMap& map, const NatureParams& n, const Vec3d& dir, const NatureSample& m, double much, double minWavelengthM, Landform& what) {
    const double r = n.radiusM, dry = 1.0 - smoothstep(0.30, 0.50, m.rain);
    const uint32_t seed = n.seed + 28380u;
    // (Deeply cut in one region, hardly in the next: there have to be plains as well.)
    const double worn = lerpd(0.22, 1.25, smoothstep(-0.34, 0.36, gradientNoise3(dir * (r / 14000.0), seed + 5u) + 0.5 * gradientNoise3(dir * (r / 4700.0), seed + 6u)));
    // In open level country a flank rises about one in fourteen, as real meadows do; only hill country has steep ones. What is steep there is the stream's own bank.
    const double hilly = smoothstep(0.035, 0.085, m.rugged);
    double raise = 0.0;
    for (int order = 0; order < 2; ++order) {
        const double seen = terrainOctaveWeight(order == 0 ? 130.0 : 23.0, minWavelengthM);
        if (seen <= 0.0) { break; }
        const int cells = runoffCells(n, order);
        const Vec3d q = runoffBent(n, dir, order);
        const FaceUv uv = directionToFaceUv(q);
        const int i = std::min(cells - 1, static_cast<int>((uv.u + 1.0) * 0.5 * cells)), j = std::min(cells - 1, static_cast<int>((uv.v + 1.0) * 0.5 * cells));
        const RunoffNet& net = runoffNetAt(map, n, uv, i, j, order);
        // One flank is steep with an edge above it, the other drawn out: which, changes along the way.
        const double steep = saturate(0.5 + 1.3 * gradientNoise3(dir * (r / (order == 0 ? 230.0 : 90.0)), seed + 1u) + 0.25 * dry) * lerpd(0.45, 1.0, hilly);
        const double brookSeen = terrainOctaveWeight(order == 0 ? 7.0 : 4.0, minWavelengthM);
        // (No stream bed is a trench of one width: it widens at bends and into pools, narrows between them, and in places grass has closed over it.)
        const double bank = gradientNoise3(dir * (r / 21.0), seed + 7u), pool = smoothstep(0.16, 0.40, gradientNoise3(dir * (r / 47.0), seed + 8u) + 0.25 * bank);
        const double broad = lerpd(0.60, 1.65, saturate(0.5 + 1.4 * bank)) * (1.0 + 1.5 * pool), grownOver = smoothstep(-0.38, -0.12, gradientNoise3(dir * (r / 160.0), seed + 9u));
        const double wander = brookSeen > 0.0 ? 1.0 : 0.0;
        const Vec3d brookAt = wander > 0.0 ? q + Vec3d(gradientNoise3(dir * (r / 34.0), seed + 2u), gradientNoise3(dir * (r / 34.0), seed + 3u), gradientNoise3(dir * (r / 34.0), seed + 4u)) * ((order == 0 ? 11.0 : 4.0) / r) : q;
        double valley = 0.0, brook = 0.0, floor = 0.0, beside = 0.0, within = 0.0;
        constexpr int A = RunoffNet::kAll;
        for (int b = j - net.j0 - 2; b <= j - net.j0 + 2; ++b) {
            for (int a = i - net.i0 - 2; a <= i - net.i0 + 2; ++a) {
                const RunoffNet::Point& p = net.points[static_cast<size_t>(b * A + a)];
                if (p.to < 0) { continue; }
                const RunoffNet::Point& end = net.points[static_cast<size_t>(p.to)];
                const Vec3d run = end.at - p.at, off = q - p.at;
                const double along = saturate(dot(off, run) / std::max(dot(run, run), 1.0e-30)), away = length(off - run * along) * r;
                if (away > (order == 0 ? 190.0 : 38.0)) { continue; }
                const double drains = lerpd(static_cast<double>(p.drains), std::min(static_cast<double>(end.drains), static_cast<double>(p.drains) + 1.0), along);
                const double root = std::sqrt(std::max(0.0, drains - 0.9)), grown = smoothstep(0.9, 2.4, drains);
                const double half = order == 0 ? std::min(185.0, 62.0 + 27.0 * root) : std::min(34.0, 11.0 + 4.6 * root);
                const double deep = grown * std::min(lerpd((order == 0 ? 0.036 : 0.026) * lerpd(1.0, 0.6, dry), 1.0, hilly * hilly) * half, order == 0 ? std::min(24.0, 4.0 + 3.6 * root) : std::min(5.0, 1.1 + 0.95 * root));
                const double x = saturate((away / half - 0.10) / 0.90); // (a floor a tenth of it wide)
                const double flank = lerpd(1.0 - x * x * (3.0 - 2.0 * x), 1.0 - std::pow(std::min(1.0, x / 0.62), 0.85), steep);
                if (deep * flank > valley) { valley = deep * flank; floor = grown * (1.0 - smoothstep(0.0, 0.35, x)); }
                if (brookSeen > 0.0 && grown > 0.0) {
                    const Vec3d bo = brookAt - p.at;
                    const double at = saturate(dot(bo, run) / std::max(dot(run, run), 1.0e-30)), d = length(bo - run * at) * r, wide = broad * (order == 0 ? 0.35 + 0.80 * root : 0.20 + 0.45 * root);
                    const double cut = lerpd(lerpd(0.36, 0.30, dry), 1.0, hilly) * std::min(2.0, (order == 0 ? 0.30 : 0.16) + 0.40 * root) * lerpd(1.0, 1.35, dry) * lerpd(0.45, 1.15, saturate(0.5 - 1.1 * bank)) * (1.0 + 0.35 * pool) * grownOver;
                    const double on = grown * (1.0 - smoothstep(wide, wide + lerpd(1.7, 0.8, hilly) * cut + 0.45, d));
                    brook = std::max(brook, cut * on);
                    within = std::max(within, on * smoothstep(0.15, 0.40, cut));
                    beside = std::max(beside, grown * lerpd(0.35, 1.0, grownOver) * (1.0 - smoothstep(wide + 1.0, 3.0 * wide + 4.0, d)));
                }
            }
        }
        raise -= seen * (worn * valley + brookSeen * brook);
        what.rise = clampd(what.rise - much * seen * (order == 0 ? 0.85 : 0.55) * floor, -1.0, 1.0);
        what.brook = std::max(what.brook, much * brookSeen * beside); what.cut = std::max(what.cut, much * brookSeen * within);
        // The steeper flank and its edge: here turf slips and breaks (brokenAt).
        const double edge = seen * much * steep * smoothstep(0.12, 0.45, worn * valley / lerpd(2.0, 4.0, hilly)) * (1.0 - floor);
        what.scar = std::max(what.scar, edge);
    }
    return n.draws * much * raise;
}

// Hill country the way running water leaves it: first the valleys, then the land between them (Genevaux and others 2013). Each bed falls from point to point of the net, whose heights are the map's own,
// and ends in a river or a hollow of the map; from every bed the ground rises in even flanks until it meets the one that comes up from the next valley. That line is the crest, sharp and without a
// gap, on the great divides too, where the map with its cells of half a kilometre holds a level back two kilometres wide. The lowest of all flanks counts, so nothing steps where one gives way to the next.
// (Views and landing places that have been judged good keep their ground: 0 there .. 1 outside.)
double asWasAt(const NatureParams& n, const Vec3d& dir) {
    struct Place { Vec3d at; double from, to; Place(double lat, double lon, double a, double b) : at(std::cos(lat * kPi / 180.0) * std::cos(lon * kPi / 180.0), std::cos(lat * kPi / 180.0) * std::sin(lon * kPi / 180.0), std::sin(lat * kPi / 180.0)), from(a), to(b) {} };
    static const Place kPlaces[] = {{28.8968, 100.6139, 17.0, 27.0}, {7.21, -71.08, 4.0, 9.0}, {-47.42, 108.05769, 5.0, 11.0}, {28.7711, 100.65981, 5.0, 11.0}, {21.55322, -59.77268, 6.0, 12.0}, {-25.13049, 68.39966, 5.0, 11.0}};
    double keep = 1.0;
    for (const auto& p : kPlaces) {
        const double away = length(dir - p.at) * n.radiusM * 0.001;
        if (away < p.to) { keep = std::min(keep, smoothstep(p.from, p.to, away)); }
    }
    return keep;
}
// (A slot with sheer walls is the exception in a hill country, not every river's way: one region in five or so has them.)
double gorgeCountry(const NatureParams& n, const Vec3d& dir) { return smoothstep(0.16, 0.30, gradientNoise3(dir * (n.radiusM / 38000.0), n.seed + 30110u) + 0.3 * gradientNoise3(dir * (n.radiusM / 11000.0), n.seed + 30111u)); }
// (Where the high country stands sheer, today's walls are the finest thing in sight: even flanks would lay them down to slopes. 1: there.)
double sheerAt(const NatureMap& map, const Vec3d& at, double nearby, double wide) { // (how rugged over 3 and over 6 km)
    static constexpr double kOn = 1.0, kFrom = 0.29, kTo = 0.43;
    const double high = smoothstep(0.15, 0.23, nearby), lofty = smoothstep(0.105, 0.145, wide);
    // (And the high mountains keep their shape as a whole: on even steep flanks they would lose the snow and the green about their feet.)
    static constexpr double kHigh = 1.0;
    const double alps = kHigh * std::max(smoothstep(0.147, 0.166, std::max(nearby, wide - 0.004)), lofty > 0.0 ? smoothstep(1150.0, 1450.0, map.formAt(at, 6000.0).heightM) * lofty : 0.0);
    if (alps >= 1.0) { return alps; } // (nothing is sheerer; and what the map says over the wide is asked for only where it counts)
    return std::max(alps, high > 0.0 ? kOn * high * smoothstep(kFrom, kTo, length(map.formAt(at, 900.0).uphill)) : 0.0);
}
// (On one stretch in three, now on this side and now on that, a river has cut under the high ground, and that stands as a wall.)
double bluffAt(const NatureParams& n, const Vec3d& dir) { return smoothstep(0.03, 0.17, gradientNoise3(dir * (n.radiusM / 2300.0), n.seed + 30120u) + 0.45 * gradientNoise3(dir * (n.radiusM / 760.0), n.seed + 30121u)); }
// Middle country gets taller hills: what stands above the country about it is raised, the plains and the rivers' own ground stay.
double raisedAt(const NatureMap& map, const Vec3d& at, const NatureSample& m) {
    static constexpr double kLift = 1.0;
    const double wide = map.at(at, 6000.0).rugged, middle = smoothstep(0.030, 0.070, wide) * (1.0 - 0.75 * smoothstep(0.15, 0.24, wide));
    if (middle <= 0.0) { return 0.0; }
    const double over = map.formAt(at, 1000.0).heightM - map.formAt(at, 9000.0).heightM;
    return kLift * middle * std::max(0.0, over) * (1.0 - smoothstep(0.24, 0.42, m.flow)) * (1.0 - smoothstep(0.2, 0.6, m.alluvium));
}
double flankRise(double rugged, const Vec3d& uphill) { // (both over 3 km)
    static constexpr double kLeast = 0.08, kMore = 2.2;
    return clampd(kLeast + kMore * std::max(rugged, length(uphill)), 0.0, 0.60); // (steeper than the map's own slope, or a bed far below would win)
}
double squared(double v) { return v * v; }
double eighth(double v) { return v <= 0.0 ? 0.0 : squared(squared(squared(v))); } // (exp(-8 (1 - v)), near enough, and it ends)
double flankedAt(const NatureMap& map, const NatureParams& n, const Vec3d& at, int order, double rise, Lie* lies) {
    const double r = n.radiusM, apart = kRunoffApartM[order];
    const int cells = runoffCells(n, order);
    const Vec3d q = runoffBent(n, at, order);
    const FaceUv uv = directionToFaceUv(q);
    const int i = std::min(cells - 1, static_cast<int>((uv.u + 1.0) * 0.5 * cells)), j = std::min(cells - 1, static_cast<int>((uv.v + 1.0) * 0.5 * cells));
    const RunoffNet& net = runoffNetAt(map, n, uv, i, j, order);
    constexpr int A = RunoffNet::kAll;
    struct Flank { double h, foot, crag; Vec3d up; } all[25];
    int count = 0;
    double low = 1.0e30;
    const double soft = order == 2 ? 20.0 : 12.0;
    // (What lies this much above the least has no share in anything below: such beds are passed over, most of them before their distance is known. The nearest are asked first.)
    static constexpr double kRound = 3.0; const double round = (order == 2 ? 5.0 : 3.0) * kRound, enough = std::max(8.0 * round, lies ? 0.12 * apart : 0.0), widest = 0.10 * apart;
    // (In places a small valley has cut into rock: crags of ten to twenty-five metres stand along its bed, now on both sides, now on one. The sides are raised and not the bed cut, so that water still runs out.)
    static constexpr double kCrag = 25.0;
    // (One side at a time: with both raised, a short bed lay between them as a slot, and a valley's head as a round pit. And no low ones: a step of three metres was a pale scratch down the slope.)
    const double side = order != 2 ? 0.0 : gradientNoise3(at * (r / 900.0), n.seed + 30150u) + 0.16 * gradientNoise3(at * (r / 170.0), n.seed + 30152u);
    const auto cragOf = [&](double on) { const double high = kCrag * smoothstep(0.04, 0.22, on) * smoothstep(0.08, 0.15, rise) * (1.0 - 0.75 * smoothstep(0.30, 0.40, rise)); return high * smoothstep(5.0, 11.0, high); };
    const double cragLeft = cragOf(side), cragRight = cragOf(-side), strand = cragLeft + cragRight <= 0.0 ? 0.0 : 7.0 + 22.0 * saturate(0.5 + 1.3 * gradientNoise3(at * (r / 210.0), n.seed + 30156u));
    static constexpr signed char kNear[25][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}, {2, 0}, {-2, 0}, {0, 2}, {0, -2},
                                                 {2, 1}, {2, -1}, {-2, 1}, {-2, -1}, {1, 2}, {-1, 2}, {1, -2}, {-1, -2}, {2, 2}, {-2, 2}, {2, -2}, {-2, -2}};
    {
        for (const auto& at2 : kNear) {
            const int a = i - net.i0 + at2[0], b = j - net.j0 + at2[1];
            const RunoffNet::Point& p = net.points[static_cast<size_t>(b * A + a)];
            const double within = (low + enough - p.least) / rise + widest + soft;
            if (within <= 0.0) { continue; }
            const Vec3d& run = p.run; const Vec3d off = q - p.at;
            const double along = p.to < 0 ? 0.0 : saturate(dot(off, run) / p.runs);
            const Vec3d away = off - run * along;
            const double far2 = dot(away, away) * r * r;
            if (far2 > within * within) { continue; }
            const RunoffNet::Point& end = p.to < 0 ? p : net.points[static_cast<size_t>(p.to)];
            const double distance = std::sqrt(far2);
            const double drains = lerpd(static_cast<double>(p.drains), std::min(static_cast<double>(end.drains), static_cast<double>(p.drains) + 1.0), along);
            // A floor some strides wide, wider where more water comes together.
            const double x = std::max(0.0, distance - std::min(0.10 * apart, 0.018 * apart * std::sqrt(drains))), up = std::sqrt(x * x + soft * soft) - soft;
            Flank& one = all[count++];
            // (Only the beds about here are asked. On a long steep slope one far below still lay lower than the near ones, and where it left the circle of those asked the ground stepped: it fades before that.)
            // (A bed's fall changes at each of its bends; eased there, or a crease runs from the bend all the way up the flank.)
            static constexpr double kEase = 0.8;
            static constexpr double kReach = 1.0;
            const double beyond = kReach * std::max(distance - 1.0 * apart, length(off) * r - 1.35 * apart);
            one.h = lerpd(p.height, end.height, lerpd(along, smoothstep(0.0, 1.0, along), kEase)) + rise * up + (beyond > 0.0 ? beyond * beyond / (0.20 * apart) : 0.0);
            if (order == 2) { const double here = dot(cross(run, away), q) > 0.0 ? cragLeft : cragRight; one.crag = here * smoothstep(strand, strand + 2.0 + 0.85 * here, distance) * (1.0 - smoothstep(110.0, 400.0, distance)) * smoothstep(1.5, 4.0, drains); } else { one.crag = 0.0; }
            low = std::min(low, one.h);
            one.foot = smoothstep(0.0, 0.17 * apart, x);
            if (lies) { one.up = distance > 0.01 ? away * (rise * x / std::sqrt(x * x + soft * soft) * r / distance) : Vec3d(); if (p.to >= 0) { const double l = std::max(1.0, length(run) * r); one.up = one.up + run * ((end.height - p.height) * r / (l * l)); } }
        }
    }
    // (The least of them, rounded over some metres, the same whichever is asked first.)
    count = static_cast<int>(std::remove_if(all, all + count, [&](const Flank& f) { return f.h > low + enough; }) - all); // (whichever was asked first)
    double sum = 0.0, foot = 0.0, nearest = 0.0, stands = 0.0; Vec3d lean;
    for (int k = 0; k < count; ++k) { const double w = eighth(1.0 - (all[k].h - low) / (8.0 * round)); sum += w; nearest = std::max(nearest, w); if (lies) { lean = lean + all[k].up * w; foot += all[k].foot * w; stands += all[k].crag * w; } }
    if (lies) {
        // (How much lower the least of them lies than the next that comes from another side.)
        // (Any other side counts, the more the farther it is turned: gullies follow the fall, and where that turned at once by half a right angle they stood as a wall along the line.)
        double crest = 1.0; const double leans = std::max(1.0e-9, length(lean));
        for (int k = 0; k < count; ++k) {
            if (all[k].h - low >= 0.055 * apart) { continue; }
            const double turned = smoothstep(0.10, 0.45, length(all[k].up * (1.0 / std::max(leans * (1.0 / sum), length(all[k].up))) - lean * (1.0 / (sum * std::max(leans * (1.0 / sum), length(all[k].up))))));
            if (turned > 0.0) { crest = std::min(crest, lerpd(1.0, smoothstep(0.0, 0.055 * apart, all[k].h - low), turned)); }
        }
        // (Gullies ask for the way up over a wider stretch than the height does, so that they curl towards the line.)
        double wide = 0.0; Vec3d eased;
        for (int k = 0; k < count; ++k) { const double w = squared(squared(std::max(0.0, 1.0 - (all[k].h - low) / (0.12 * apart)))); wide += w; eased = eased + all[k].up * w; }
        lies->up = eased * (1.0 / wide); lies->foot = foot / sum; lies->crest = crest; lies->crag = stands / sum;
    }
    return low - round * std::log(sum) + round * 0.7; // (and the land as a whole stays as high as it was)
}

// What breaks smooth turf at a stride's scale. A slope trodden and slipped into low steps that follow its contours; crescents where the turf has torn and bare
// soil stands a foot high; heaps that moles and ants have thrown up. On flanks and beside streams first, elsewhere in patches. (what.scar: in, where flanks are; out, where soil shows.)
double brokenAt(const NatureParams& n, const Vec3d& dir, const NatureSample& m, double lieM, double much, double minWavelengthM, Landform& what) {
    // Asked without a fineness, it is the ground one stands on: the finest patch (levelForEdgeLength of 19 m), with 32 pieces to its edge. What is smaller lives in the
    // light and shade alone. (Else a crate, a tuft or a stone stood on hummocks that are not there, 10 cm up in the air.)
    if (minWavelengthM <= 0.0) { const double quarter = 0.5 * kPi * n.radiusM; minWavelengthM = 2.0 / 32.0 * quarter * std::exp2(-std::round(std::log2(quarter / 19.0) + 0.085)); }
    const double flank = what.scar, weight = terrainOctaveWeight(1.7, minWavelengthM);
    what.scar = 0.0;
    if (weight <= 0.0 || much <= 0.0) { return 0.0; }
    const double r = n.radiusM, wet = smoothstep(0.34, 0.56, m.rain);
    const uint32_t seed = n.seed + 29700u;
    const auto noise = [&](double wide, uint32_t salt) { return gradientNoise3(dir * (r / wide), seed + salt); };
    double raise = 0.0, soil = 0.0;
    const double trodden = smoothstep(0.34, 0.45, m.rain) * (1.0 - smoothstep(0.515, 0.565, m.rain)); // (a pasture: see bumpsAt)
    // On dry ground clumps stand on level gravel and crust, which is a good third of it.
    const double level = (1.0 - wet) * smoothstep(0.0, 0.10, noise(8.5, 45) + 0.45 * noise(3.4, 46) - 0.045);
    // About a third of any turf lies quiet, in patches of 15 to 60 m: mown by wind and beasts, or drier. Rough towards wet ground, banks and the foot of slopes.
    const double damp = std::max({saturate(1.4 * flank), what.brook, 0.7 * smoothstep(0.30, 0.42, m.flow)});
    const double rough = std::max(smoothstep(-0.16, 0.14, noise(74.0, 18) + 0.55 * noise(29.0, 19) + 0.20 * noise(11.0, 20) + 0.45 * damp + 0.075), 0.22);
    const double patch = smoothstep(-0.02, 0.26, noise(62.0, 0) + 0.5 * noise(23.0, 1)), where = rough * saturate(std::max(flank * 1.25, 0.8 * what.brook) * lerpd(0.45, 1.0, patch) + 0.45 * patch * patch);
    // Steps: their height is a fifth of a metre to a third, and no two run far without breaking off.
    if (flank > 0.05) {
        const double tall = lerpd(0.42, 0.75, saturate(0.5 + noise(140.0, 2))), at = (lieM + 0.55 * noise(9.0, 3) + 0.22 * noise(3.1, 4)) / tall, part = at - std::floor(at);
        const double on = flank * smoothstep(-0.12, 0.16, noise(17.0, 5));
        raise += weight * on * lerpd(0.60, 0.34, trodden) * lerpd(0.45, 1.0, wet) * (1.0 - 0.9 * level) * tall * (smoothstep(0.62, 0.98, part) - part + 0.31);
        soil = std::max(soil, 0.75 * on * smoothstep(0.66, 0.74, part) * smoothstep(0.98, 0.88, part) * smoothstep(-0.05, 0.25, noise(4.3, 6)));
    }
    if (where > 0.02) {
        // Torn turf: an upright little edge on one side, running out on the other.
        // (Short crescents: the line where one noise passes a height runs on and on, and from the air it was a crack in the ground.)
        const double x = noise(6.5, 7) + 0.35 * noise(2.3, 8), side = smoothstep(0.10, 0.30, noise(7.7, 12) + 0.35 * noise(3.3, 13));
        const double torn = where * side * smoothstep(0.16, 0.24, x) * (1.0 - smoothstep(0.24, 0.52, x));
        raise -= weight * lerpd(0.38, 0.24, trodden) * (1.0 - 0.7 * level) * torn; soil = std::max(soil, 0.95 * smoothstep(0.25, 0.7, torn));
        // Heaps.
        const double heap = smoothstep(0.38, 0.62, noise(1.9, 9) + 0.22 * noise(11.0, 10)) * where;
        raise += weight * lerpd(0.16, 0.24, wet) * heap; soil = std::max(soil, 0.8 * smoothstep(0.35, 0.8, heap));
    }
    // The great humps are not round all over: their crest is worn uneven, and one flank has slipped and stands as an edge of turf a foot high over its own scar.
    if (what.hump > 0.05) {
        const double height = what.hump + 0.13 * noise(4.4, 25) + 0.08 * noise(1.7, 26), one = smoothstep(-0.10, 0.06, noise(13.0, 27) + 0.3 * noise(5.0, 28));
        const double slip = one * smoothstep(0.06, 0.24, height) * (1.0 - smoothstep(0.25, 0.32, height));
        raise -= weight * lerpd(0.46, 0.20, trodden) * lerpd(0.25, 1.0, wet) * slip; soil = std::max(soil, 0.9 * smoothstep(0.45, 0.85, slip));
        raise -= (1.0 - 0.4 * trodden) * lerpd(0.25, 1.0, wet) * (1.0 - 0.9 * level) * smoothstep(0.16, 0.40, height) * (terrainOctaveWeight(2.2, minWavelengthM) * 0.26 * smoothstep(-0.04, 0.14, noise(2.9, 29)) + terrainOctaveWeight(1.2, minWavelengthM) * 0.12 * smoothstep(-0.02, 0.16, noise(1.3, 30)));
    }
    // Nowhere is turf a lawn. What lies quiet has the same forms lower and wider: tussocks of a hand's height, a sunken path, a step that is nearly healed.
    {
        const double calm = 1.0 - rough, low = lerpd(0.45, 1.0, calm);
        // (Tussocks stand up with steep sides out of worn ground between them; a soft wave of the same height reads as sand. The two finest are smaller than the
        // mesh and live in light and shade.)
        const auto tuft = [&](double wide, uint32_t salt, double tall) { const double seen = terrainOctaveWeight(wide, minWavelengthM); return seen > 0.0 ? seen * tall * (smoothstep(-0.03, 0.15, noise(wide, salt)) - 0.45) : 0.0; };
        const double lumps = terrainOctaveWeight(3.6, minWavelengthM) * 0.24 * noise(3.9, 31) + tuft(2.3, 32, 0.13) + tuft(1.2, 33, 0.11) + tuft(0.62, 40, 0.075) + tuft(0.31, 41, 0.04);
        const double line = std::fabs(noise(52.0, 34) + 0.13 * noise(9.0, 35)), path = weight * (1.0 - smoothstep(0.012, 0.022, line)) * smoothstep(0.0, 0.18, noise(130.0, 36));
        const double at = noise(19.0, 37) + 0.25 * noise(5.5, 38), step = smoothstep(0.07, 0.13, at) * (1.0 - smoothstep(0.16, 0.50, at)) * smoothstep(-0.05, 0.12, noise(33.0, 39));
        raise += low * lerpd(0.55, 1.0, wet) * (1.0 - 0.35 * trodden) * (1.0 - 0.9 * level) * lumps - 0.17 * path + 0.18 * calm * weight * (1.0 - 0.95 * level) * step;
        soil = std::max({soil, 0.6 * level, 0.55 * path, 0.35 * calm * (1.0 - level) * smoothstep(0.02, 0.4, step) * (1.0 - smoothstep(0.4, 0.9, step))});
    }
    // Hummocks: grass grows on its own old roots, and between two of them one's foot goes down a hand's breadth. Higher where it is wet, flatter on dry ground.
    const double small = terrainOctaveWeight(1.1, minWavelengthM), broad = terrainOctaveWeight(2.4, minWavelengthM);
    if (broad > 0.0) {
        // (Their size drifts from place to place, or from the air they are the skin of an orange.)
        const double wide = smoothstep(-0.15, 0.15, noise(41.0, 21) + 0.4 * noise(13.0, 22)), kin = rough * lerpd(0.55, 1.25, smoothstep(-0.25, 0.30, noise(19.0, 16) + 0.5 * noise(6.0, 17)));
        const double fine = small * (1.0 - wide) > 0.0 ? small * (1.0 - wide) * (smoothstep(-0.18, 0.30, noise(1.25, 14) + 0.45 * noise(0.62, 15)) - 0.45) : 0.0;
        const double large = wide > 0.0 ? broad * wide * (smoothstep(-0.20, 0.32, 1.15 * noise(2.6, 23) + 0.40 * small * noise(1.1, 24)) - 0.45) : 0.0;
        raise += lerpd(0.12, 0.20, wet) * (1.0 - 0.9 * level) * kin * (fine + large);
    }
    what.scar = much * weight * soil * std::min(1.0, n.turf);
    return (n.sea ? lerpd(0.20, 0.30, smoothstep(0.26, 0.48, m.rain)) : 0.60) * n.turf * much * raise;
}

// Where trees stand, near enough for the ground beneath them: the greater shapes of wildWoods (PlanetScatter.cpp), which asks this ground in its turn.
double TerrainModel::woodedAt(const Vec3d& dir, const NatureSample& m) const {
    const double r = Params.radiusM, cold = temperatureAt(dir, m.heightM), rain = saturate(m.rain + Params.moistureBias), hardship = 1.0 - smoothstep(-1.5, 5.0, cold);
    const uint32_t seed = Params.seed + 7300u;
    const double shade = clampd(-3.0 * dot(m.uphill, Vec3d(0.0, 0.0, dir.z >= 0.0 ? 1.0 : -1.0)), -1.0, 1.0);
    const double site = 2.6 * (rain - 0.47) + 0.75 * (m.flow - 0.30) + 0.34 * shade + 0.25 * smoothstep(0.02, 0.12, m.rugged) - 1.5 * hardship * hardship - 1.1 * hardship - 0.5 * smoothstep(24.0, 34.0, cold) * (1.0 - rain);
    if (site < -1.2) { return 0.0; }
    const double w1 = gradientNoise3(dir * (r / 4100.0), seed), w2 = gradientNoise3(dir * (r / 1300.0), seed + 1u);
    const Vec3d bent = dir + Vec3d(w1 + 0.5 * w2, w2 - 0.6 * w1, 0.7 * w1 - w2) * (280.0 / r);
    double chance = 0.62 * w1 + 0.52 * w2, part = 0.46, wide = 560.0;
    for (uint32_t i = 2; i < 5u; ++i, part *= 0.80, wide *= 0.42) { chance += part * gradientNoise3(bent * (r / wide), seed + i); }
    const double cover = smoothstep(-0.16, 0.20, site + 0.95 * chance);
    if (cover <= 0.0) { return 0.0; }
    const double fell = 0.66 * gradientNoise3(bent * (r / 1500.0), seed + 11u) + 0.475 * gradientNoise3(bent * (r / 570.0), seed + 12u) + 0.342 * gradientNoise3(bent * (r / 216.6), seed + 13u);
    return cover * (1.0 - smoothstep(0.17, 0.33, fell));
}

// (The canyon, the great wall and the mesas of Kharis have been judged good and keep their ground: 0 there .. 1 outside.)
double tablelandFree(const NatureParams& n, const Vec3d& dir) {
    static const double kPlaces[][2] = {{1.33, -118.88}, {0.8744, -121.01244}, {-44.632, -30.4056}, {22.09629, 130.16229}};
    double keep = 1.0;
    for (const auto& p : kPlaces) {
        const double a = p[0] * kPi / 180.0, o = p[1] * kPi / 180.0;
        const double away = length(dir - Vec3d(std::cos(a) * std::cos(o), std::cos(a) * std::sin(o), std::sin(a))) * n.radiusM * 0.001;
        keep = std::min(keep, smoothstep(6.0, 12.0, away));
    }
    return keep;
}

// What is left of an old tableland: flat-topped rests in front of one another, all as high as the land once was, rubble leaning against the foot and a wall above it.
// They stand in groups of ten to thirty kilometres and between them is open country. Broad noise says where the cap rock has held; where it has not, the ground is as it was.
double outliersAt(const NatureMap& map, const NatureParams& n, const Vec3d& dir, const NatureSample& m, double region, double minWavelengthM, Landform& what) {
    const double r = n.radiusM, seen = terrainFormWeight(260.0, minWavelengthM);
    if (seen <= 0.0) { return 0.0; }
    const auto noise = [&](double wide, uint32_t salt) { return gradientNoise3(dir * (r / wide), n.seed + salt); };
    // (x is about one in a thousand metres: how far inside the wall a place lies, so that the wall is a line in plan and no step of the height.)
    const double broad = noise(3400.0, 27511u) + 0.42 * noise(1250.0, 27512u), edge = lerpd(0.75, 0.30, region);
    if (broad < edge - 0.50) { return 0.0; }
    double x = broad - edge + 0.15 * terrainOctaveWeight(430.0, minWavelengthM) * noise(430.0, 27513u);
    if (x < -0.40) { return 0.0; }
    // (With one ripple of 130 m and one of 42 m all along it a wall looked like a curtain. Long stretches of it are nearly plain, others stand in broken prows, and in places a narrow cleft goes deep into
    // it. The upper wall has prows of its own: behind the ledge it does not repeat the lower one.)
    const double fold = terrainOctaveWeight(130.0, minWavelengthM), crease = terrainOctaveWeight(42.0, minWavelengthM);
    double above = 0.0;
    if (fold > 0.0) {
        const double torn = smoothstep(-0.10, 0.32, noise(870.0, 27518u)), worn = smoothstep(0.02, 0.34, noise(330.0, 27519u));
        const double cleft = 1.0 - smoothstep(0.0, 0.055, std::fabs(noise(290.0, 27520u))), deep = smoothstep(0.05, 0.30, noise(610.0, 27521u));
        x += fold * (lerpd(0.006, 0.055, torn) * (worn < 0.5 ? noise(170.0, 27514u) : noise(105.0, 27524u)) * std::fabs(2.0 * worn - 1.0) - 0.075 * cleft * deep) + crease * 0.017 * torn * worn * noise(42.0, 27515u);
        above = fold * (0.05 * noise(210.0, 27522u) + 0.022 * worn * noise(76.0, 27523u));
    }
    if (x < -0.26) { return 0.0; }
    // As high as the tableland was, not so and so high above each place: in a hollow they are tall, against a hill they come to nothing.
    const double tall = lerpd(55.0, 165.0, smoothstep(-0.35, 0.40, noise(15000.0, 27516u))) + 0.8 * std::min(m.sandM, 80.0);
    const double gain = clampd(map.formAt(dir, 9000.0).heightM + tall - m.heightM, 0.0, 1.4 * tall);
    const double soft = std::max(0.012, 0.0009 * minWavelengthM), lean = saturate((x + 0.26) / 0.26), split = 0.05 + 0.05 * noise(2100.0, 27517u);
    const double rubble = 0.42 * lean * lean, lower = 0.34 * smoothstep(-soft, soft, x), bench = 0.04 * saturate(x / 0.10), upper = 0.20 * smoothstep(-soft, soft, x + above - std::max(0.0, split));
    const double on = region * seen * smoothstep(8.0, 30.0, gain);
    what.mesa = std::max(what.mesa, on * smoothstep(-0.14, -0.02, x));
    what.aside = std::max(what.aside, on * smoothstep(-0.20, -0.02, x));
    return on * gain * (rubble + lower + bench + upper);
}

double TerrainModel::landformsAt(const Vec3d& dir, const NatureSample& m, double minWavelengthM, Landform& what) const {
    const NatureParams& n = Nature->p;
    const double r = n.radiusM, slope = lerpd(length(m.uphill), what.calmSlope, what.flanked);
    double raise = 0.0;
    const double ashore = n.sea ? smoothstep(20.0, 90.0, m.heightM) : 1.0, free = (1.0 - smoothstep(3.0, 20.0, m.sandM)) * ashore;
    if (const double region = regionOf(n, dir, n.craters, 27001u) * ashore; region > 0.0) { raise += cratersAt(n, dir, region, minWavelengthM, what); }
    if (const double region = lavaRegionOf(n, dir) * ashore * (1.0 - smoothstep(0.10, 0.28, slope)); region > 0.0) { raise += volcanoesAt(n, dir, region, minWavelengthM, what); }
    if (const double region = regionOf(n, dir, n.yardangs, 27301u) * free * (1.0 - smoothstep(0.05, 0.14, slope)) * (1.0 - 0.8 * m.alluvium); region > 0.0) {
        raise += yardangsAt(n, dir, region, minWavelengthM) * (1.0 - what.lava);
        what.yardang = region * (1.0 - what.lava);
    }
    if (const double region = regionOf(n, dir, n.outliers, 27501u) * ashore * (1.0 - smoothstep(0.10, 0.20, m.rugged)) * (1.0 - smoothstep(0.36, 0.50, m.flow)) * (1.0 - std::max({what.lava, what.cone, what.crater})) * (n.outliers > 0.0 ? tablelandFree(n, dir) : 0.0); region > 0.0) {
        raise += outliersAt(*Nature->map, n, dir, m, region, minWavelengthM, what);
    }
    // Tors: what is left of the hilltops where the ground around them has rotted away, blocks piled on blocks.
    if (const double region = regionOf(n, dir, n.tors, 27401u) * free * smoothstep(0.02, 0.06, m.rugged) * (1.0 - smoothstep(0.2, 0.34, slope)) * (1.0 - smoothstep(0.30, 0.42, m.flow)) * (1.0 - m.alluvium);
        region > 0.0 && terrainOctaveWeight(14.0, minWavelengthM) > 0.0) {
        eachNear(dir, r, 330.0, 0.30, n.seed + 27410u, [&](const Vec3d&, uint64_t lots, double distance) {
            const double foot = 16.0 + 34.0 * lotOf(lots, 0);
            if (distance > 1.4 * foot) { return; } // (its ragged foot reaches out to there; cut off sooner it ended in a wall)
            const Vec3d q = dir * r;
            const double pile = jointedBlocks(Vec3d(q.x, q.y, q.z) * (1.0 / 6.5), Vec3d(0.1, -0.08, 0.05), n.seed + 27420u, minWavelengthM / 6.5, 0.8);
            const double x = distance / foot + 0.30 * gradientNoise3(dir * (r / 11.0), n.seed + 27430u);
            const double on = 1.0 - smoothstep(0.45, 0.80, x + 0.22 * pile);
            const double seen = terrainOctaveWeight(14.0, minWavelengthM) * region;
            raise += seen * on * (3.0 + 8.0 * lotOf(lots, 10) + 3.4 * pile);
            what.tor = std::max(what.tor, seen * on);
        });
    }
    // A band of hard rock carries its ground a little higher; the rock itself is laid upon it (scatterFieldRocks).
    if (n.outcrops > 0.0 && free > 0.0 && minWavelengthM < 90.0) {
        double line = 1.0;
        if (const double whole = outcropBandAt(n, dir, line); whole > 0.0 && std::fabs(line) < 0.16) {
            const double x = line / 0.16, on = 1.0 - x * x, seen = terrainOctaveWeight(60.0, minWavelengthM) * free * (1.0 - smoothstep(0.22, 0.40, slope)) * (1.0 - std::max({what.lava, what.cone, what.crater}));
            const double high = seen * whole * on * on * (3.4 + 2.6 * gradientNoise3(dir * (r / 310.0), n.seed + 29320u));
            raise += high;
        }
    }
    // (Not on lava or in a crater, not where sand lies, nor on the bed of a real river.)
    const double open = free * (1.0 - smoothstep(0.06, 0.16, slope)) * (1.0 - std::max({what.lava, what.cone, what.crater, what.tor})) * (1.0 - smoothstep(0.42, 0.62, m.flow)) * (1.0 - smoothstep(0.55, 0.9, m.alluvium));
    if (open > 0.0 && minWavelengthM < 120.0) { raise += plainsAt(n, dir, m, open, minWavelengthM, what); }
    if (n.draws > 0.0 && minWavelengthM < 260.0) {
        const double much = (1.0 - what.flanked) * free * (1.0 - smoothstep(0.12, 0.32, slope)) * (1.0 - std::max({what.lava, what.cone, what.crater, what.tor})) * (1.0 - smoothstep(0.42, 0.60, m.flow)) * (1.0 - smoothstep(0.50, 0.85, m.alluvium))
                          * faceEdgeFade(n, dir) * runoffRegion(n, dir, 0.0);
        if (much > 0.0) { raise += drawsAt(*Nature->map, n, dir, m, much, minWavelengthM, what); }
    }
    if (n.bumps > 0.0 && minWavelengthM < 130.0) {
        // (Up to hillsides, whose rock has relief of its own. Low by a great river, whose banks are its own work, and by the sea.)
        const double much = n.bumps * (1.0 - smoothstep(3.0, 20.0, m.sandM)) * (n.sea ? smoothstep(1.5, 13.0, m.heightM) : 1.0) * (1.0 - smoothstep(0.16, 0.40, slope))
                          * (1.0 - std::max({what.lava, what.cone, what.crater, what.tor})) * (1.0 - 0.50 * smoothstep(0.46, 0.64, m.flow)) * (1.0 - 0.8 * smoothstep(0.11, 0.20, m.rugged));
        const double flank = what.scar;
        const double wood = much > 0.0 && n.sea && minWavelengthM < 13.0 ? woodedAt(dir, m) : 0.0;
        if (much > 0.0) { raise += bumpsAt(n, dir, m, wood, much, minWavelengthM, what); }
        what.scar = flank;
        if (n.draws > 0.0) { raise += brokenAt(n, dir, m, m.heightM + raise, (n.sea ? much : 0.6 * much) * (1.0 - wood), minWavelengthM, what); } else { what.scar = 0.0; }
    }
    return raise;
}

// What marks a plain from the air and tells a walker where he is. Too little rain for a wood does not make one tone of it: water gathers in lines down
// the fall and the scrub follows them, stony backs lie between clays, and where nothing runs out it dries in pans.
void plainsMarks(const NatureMap& map, const NatureParams& n, const Vec3d& dir, const NatureSample& m, double fineM, Landform& what) {
    const double r = n.radiusM, slope = length(m.uphill), fine = std::max(fineM, 0.5);
    const double level = n.plains * (1.0 - smoothstep(0.05, 0.13, slope)) * (1.0 - smoothstep(3.0, 20.0, m.sandM)) * (1.0 - std::max({what.lava, what.cone, what.crater, what.tor}))
                       * smoothstep(4.0, 14.0, m.heightM);
    if (level <= 0.0) { return; }
    const uint32_t seed = n.seed + 28300u;
    // Soils: provinces of some kilometres with tongues of a few hundred metres into one another.
    const Vec3d bent = dir + Vec3d(gradientNoise3(dir * (r / 1700.0), seed), gradientNoise3(dir * (r / 1700.0), seed + 1u), gradientNoise3(dir * (r / 1700.0), seed + 2u)) * (900.0 / r);
    const auto seen = [&](double wide) { return smoothstep(1.0, 2.5, wide / fine); };
    const double soil = 0.95 * seen(5600.0) * gradientNoise3(bent * (r / 5600.0), seed + 3u) + 0.60 * seen(1500.0) * gradientNoise3(bent * (r / 1500.0), seed + 4u)
                      + 0.32 * seen(380.0) * gradientNoise3(bent * (r / 380.0), seed + 5u);
    what.soil = level * clampd(3.0 * soil, -1.0, 1.0);
    const double iron = 1.1 * seen(34000.0) * gradientNoise3(dir * (r / 34000.0), seed + 9u) + 0.55 * seen(9000.0) * gradientNoise3(bent * (r / 9000.0), seed + 6u) + 0.42 * seen(2300.0) * gradientNoise3(bent * (r / 2300.0), seed + 7u) + 0.24 * seen(600.0) * gradientNoise3(bent * (r / 600.0), seed + 8u);
    what.iron = level * clampd(2.6 * iron, -1.0, 1.0);
    const double runs = faceEdgeFade(n, dir) * runoffRegion(n, dir, what.soil) * (1.0 - smoothstep(0.50, 0.66, m.flow));
    if (runs <= 0.0) { return; }
    for (int order = 0; order < 2; ++order) {
        const double broad = order == 0 ? 17.0 : 5.5; // (metres across, for each root of a cell drained)
        if (0.5 * fine > broad * 5.0) { break; }
        const Vec3d q = runoffBent(n, dir, order);
        const Runoff run = runoffAt(map, n, q, order);
        const double wide = broad * std::sqrt(std::max(0.0, run.drains - 0.8)), half = 0.5 * std::max(wide, fine), kept = std::min(1.0, wide / fine); // (a line finer than the asker sees lends its share of the colour)
        const double on = level * runs * kept * smoothstep(0.9, 2.6, run.drains) * (order == 0 ? 1.0 : 0.8);
        what.swale = std::max(what.swale, on * (1.0 - smoothstep(0.45 * half, 1.6 * half, run.offM)));
        // (Pale silt in many threads, wider and more broken the more land they drain.)
        const double thread = 0.5 * gradientNoise3(dir * (r / (1.3 * wide + 9.0)), seed + 33u) + 0.35 * gradientNoise3(dir * (r / (0.4 * wide + 4.0)), seed + 34u);
        what.bed = std::max(what.bed, on * (n.draws > 0.0 && n.sea ? 1.0 - smoothstep(0.26, 0.36, m.rain) : 1.0) * smoothstep(2.0, 6.0, run.drains) * (1.0 - smoothstep(0.16, 0.62, run.offM / half + 0.9 * thread * kept)) * smoothstep(0.20, 0.6, kept));
        if (order == 0 && run.panAt < 3.0 && fine < 400.0) {
            const double radius = run.panM, blur = std::max(0.10, 0.5 * fine / radius);
            // (Its shore is frayed at every size, and drawn out in fans to where the lines run in.)
            const double x = run.panAt + 0.62 * gradientNoise3(dir * (r / (1.1 * radius)), seed + 31u) + 0.34 * gradientNoise3(dir * (r / (0.38 * radius)), seed + 32u) + 0.20 * gradientNoise3(dir * (r / (0.13 * radius)), seed + 35u)
                           - 0.50 * std::exp(-run.offM / (0.16 * radius + 6.0)) * (1.0 - smoothstep(1.6, 2.6, run.panAt));
            const double in = level * runs * (1.0 - smoothstep(0.012, 0.03, slope)) * std::min(1.0, 2.0 * radius / fine) * (1.0 - smoothstep(0.24, 0.32, m.flow))
                            * smoothstep(0.02, 0.16, gradientNoise3(dir * (r / 16000.0), seed + 36u) + 0.45 * gradientNoise3(dir * (r / 5200.0), seed + 37u)) * lerpd(0.60, 1.0, smoothstep(40.0, 130.0, radius)); // (basins of them, and none between; not in the valleys, whose rivers carry their mud away)
            what.pan = in * (1.0 - smoothstep(0.35, 1.0 + blur, x));
            what.rim = in * smoothstep(0.85, 1.0 + blur, x) * (1.0 - smoothstep(1.10, 1.55 + blur, x));
        }
    }
}

Landform TerrainModel::landformAt(const Vec3d& dir, double minWavelengthM) const {
    Landform what;
    if (Nature) {
        // (The colour of a place and its plants ask one after the other: each thread keeps its last answer.)
        struct Last { uint64_t land = 0; Vec3d dir; double wave = -1.0; Landform what; };
        static thread_local std::unique_ptr<Last> last;
        if (!last) { last.reset(new Last); }
        if (last->land == Nature->serial && last->wave == minWavelengthM && last->dir.x == dir.x && last->dir.y == dir.y && last->dir.z == dir.z) { return last->what; }
        const NatureSample m = natureAt(dir, minWavelengthM);
        if (Nature->p.lifeToTowns > 0.0 && wildAt(dir) < 0.5) { last->land = Nature->serial; last->dir = dir; last->wave = minWavelengthM; last->what = what; return what; }
        landformsAt(dir, m, minWavelengthM, what);
        if (Nature->p.plains > 0.0) { plainsMarks(*Nature->map, Nature->p, dir, m, minWavelengthM, what); }
        if (const double region = canyonRegion(dir, m); region > 0.0) { chasmAt(Nature->p, dir, region, minWavelengthM, what); }
        last->land = Nature->serial; last->dir = dir; last->wave = minWavelengthM; last->what = what;
    }
    return what;
}
