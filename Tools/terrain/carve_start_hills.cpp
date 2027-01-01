// carve_start_hills sample <cells.bin> | carve <cells.bin> <hills.bin> [seed]
// Hills on the older land round Valehaven and Port Meridian, carved by running water (stream power, Braun and Willett 2013), not drawn with noise: the land between everything that must stay
// (built places, rivers, lakes, the sea, the mountains) is lifted and the rain cuts it down to the brooks that are there. Beds of harder and softer rock, tilted, give the ridges their grain and a
// steep and a gentle side. How soon a brook begins and how fast soil creeps change from country to country: broad backs here, close ridges there, calm land between. Nearer to the built places, and between
// the hills, lie long swells of ten to twenty-five metres. What comes out is only the height to add, on a net of 48 m; PlanetCore reads it (CarvedHills).
#include "PlanetNature.h"
#include "PlanetNoise.h"
#include "PlanetSizes.h"
#include "PlanetStamps.h"
#include "PlanetTerrain.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <queue>
#include <string>
#include <thread>
#include <vector>
using namespace planet;
namespace {
constexpr int kSide = 2432; constexpr double kCell = 48.0; // 116.7 km
const Vec3d kMid = normalized(Vec3d(0.878127888489217, 0.070357353223027, -0.473224317110733));
struct Cell { float height, water, homeM, bankM, room; }; // homeM: beyond the last thing built (negative: inside); water: its level, or -1e9
struct Axes { Vec3d east, north; Axes() { east = normalized(cross(Vec3d(0, 0, 1), kMid)); north = cross(kMid, east); } } const kAxes;
Vec3d dirAt(double i, double j, double radius) { return normalized(kMid * radius + kAxes.east * ((i - 0.5 * kSide) * kCell) + kAxes.north * ((j - 0.5 * kSide) * kCell)); }

struct Net { int n; double cell; std::vector<float> base, z, lift, cap, spring, creep; std::vector<uint8_t> fixed; }; // spring: how much land feeds a brook before it cuts

// One stretch of time: who drains to whom, how much land each point drains, and what the water takes.
void carve(Net& g, int steps, double dt, uint32_t seed) {
    const int n = g.n; const size_t all = size_t(n) * n; std::vector<int> to(all), order(all); std::vector<float> area(all), s(all), full(all); std::vector<uint8_t> done(all);
    const int di[8] = {1, 1, 0, -1, -1, -1, 0, 1}, dj[8] = {0, 1, 1, 1, 0, -1, -1, -1}; const double len[8] = {1, 1.41421356, 1, 1.41421356, 1, 1.41421356, 1, 1.41421356};
    const auto jitter = [&](size_t at) { return 0.003f + 0.02f * float(hashToUnit(mix64(at * 7919u + seed))); };
    std::vector<float> gain(all, 1.f);
    for (int step = 0; step < steps; ++step) {
        // Where the crests of a neighbourhood come up to what may stand there, the lifting gives way, so that crests end near that height by themselves. (Cut off, they would be tables.)
        if (step % 4 == 0) {
            const int box = std::max(2, int(1152 / g.cell)), m = (n + box - 1) / box; std::vector<float> top(size_t(m) * m, 0.f);
            for (int j = 0; j < n; ++j) { for (int i = 0; i < n; ++i) { const size_t a = size_t(j) * n + i; if (!g.fixed[a]) { float& t = top[size_t(j / box) * m + i / box]; t = std::max(t, g.z[a] / g.cap[a]); } } }
            const auto near = [&](double y, double x) { x = std::min(std::max(x, 0.), m - 1.001); y = std::min(std::max(y, 0.), m - 1.001); const int u = int(x), v = int(y); const double fx = x - u, fy = y - v; const size_t b = size_t(v) * m + u; return lerpd(lerpd(top[b], top[b + 1], fx), lerpd(top[b + size_t(m)], top[b + size_t(m) + 1], fx), fy); };
            for (int j = 0; j < n; ++j) { for (int i = 0; i < n; ++i) { gain[size_t(j) * n + i] = float(1.0 - smoothstep(0.85, 1.5, near((j + .5) / box - .5, (i + .5) / box - .5))); } }
        }
        for (size_t a = 0; a < all; ++a) { s[a] = g.base[a] + g.z[a]; }
        // Out from everything fixed, lowest first: no hollow stays without a way out.
        using Next = std::pair<float, int>; std::priority_queue<Next, std::vector<Next>, std::greater<Next>> open; std::fill(done.begin(), done.end(), 0); size_t count = 0;
        for (int j = 0; j < n; ++j) { for (int i = 0; i < n; ++i) { const size_t a = size_t(j) * n + i; if (g.fixed[a] || i == 0 || j == 0 || i == n - 1 || j == n - 1) { to[a] = int(a); done[a] = 1; full[a] = s[a]; bool rim = false; for (int q = 0; q < 8; ++q) { const int x = i + di[q], y = j + dj[q]; rim |= x >= 0 && y >= 0 && x < n && y < n && !g.fixed[size_t(y) * n + x]; } if (rim) { open.push({s[a], int(a)}); } else { order[count++] = int(a); } } } }
        while (!open.empty()) {
            const Next one = open.top(); open.pop(); const int a = one.second; order[count++] = a; const int i = a % n, j = a / n;
            for (int q = 0; q < 8; ++q) { const int x = i + di[q], y = j + dj[q]; if (x < 0 || y < 0 || x >= n || y >= n) { continue; } const size_t b = size_t(y) * n + x; if (done[b]) { continue; } done[b] = 1; to[b] = a; full[b] = std::max(s[b], one.first + jitter(b)); open.push({full[b], int(b)}); }
        }
        // (The steepest way down over the hollows filled to their rim: on the bare ground a hollow and its rim would send the water to each other for ever.)
        for (int j = 1; j < n - 1; ++j) { for (int i = 1; i < n - 1; ++i) { const size_t a = size_t(j) * n + i; if (g.fixed[a]) { continue; } double best = 0; for (int q = 0; q < 8; ++q) { const size_t b = size_t(j + dj[q]) * n + i + di[q]; const double f = (full[a] - full[b]) / len[q] * (0.80 + 0.40 * hashToUnit(mix64(a * 8u + q + seed))); if (f > best) { best = f; to[a] = int(b); } } } }
        // Lowest first in the new order of heights (a point's receiver must come before it).
        std::vector<int> from(all + 1, 0), kids(all); for (size_t a = 0; a < all; ++a) { if (to[a] != int(a)) { ++from[size_t(to[a]) + 1]; } } for (size_t a = 0; a < all; ++a) { from[a + 1] += from[a]; }
        { std::vector<int> at(from.begin(), from.end() - 1); for (size_t a = 0; a < all; ++a) { if (to[a] != int(a)) { kids[size_t(at[size_t(to[a])]++)] = int(a); } } }
        count = 0; for (size_t a = 0; a < all; ++a) { if (to[a] == int(a)) { size_t head = count; order[count++] = int(a); while (head < count) { const int b = order[head++]; for (int c = from[size_t(b)]; c < from[size_t(b) + 1]; ++c) { order[count++] = kids[size_t(c)]; } } } }
        if (count != all) { std::printf("%zu points drain nowhere\n", all - count); std::exit(1); }
        std::fill(area.begin(), area.end(), float(g.cell * g.cell)); for (size_t c = count; c-- > 0;) { const int a = order[c]; if (to[size_t(a)] != a) { area[size_t(to[size_t(a)])] += area[size_t(a)]; } }
        for (size_t c = 0; c < count; ++c) {
            const size_t a = size_t(order[c]); if (g.fixed[a] || to[a] == int(a)) { continue; } const int i = int(a % n), j = int(a / n); const size_t b = size_t(to[a]);
            // The beds: they strike one way in one country and another way in the next, and dip six degrees; the water finds the soft ones. (One strike turned slowly drew them together like a fingerprint,
            // far from the middle of the net.)
            const double X = (i - .5 * n) * g.cell, Y = (j - .5 * n) * g.cell; const Vec3d where(X, Y, 0); const double bent = 1500 * gradientNoise3(where * (1 / 6400.), seed + 2) + 380 * gradientNoise3(where * (1 / 1900.), seed + 5) + 9.0 * s[a], other = smoothstep(-.12, .12, gradientNoise3(where * (1 / 13000.), seed + 1));
            const auto bedOf = [&](double turn, double k) { const double along = X * std::cos(turn) + Y * std::sin(turn) + bent; return gradientNoise3(Vec3d(along / 1500., 3.3 + k, 0), seed + 3) + 0.6 * gradientNoise3(Vec3d(along / 620., 7.7 + k, 0), seed + 4); };
            const double bed = (other < 1 ? (1 - other) * bedOf(0.45, 0) : 0) + (other > 0 ? other * bedOf(1.75, 20) : 0), soft = std::exp2(-2.3 * bed);
            const double far = std::hypot(double(i - to[a] % n), double(j - to[a] / n)) * g.cell, F = 0.12 * soft * std::pow(std::max(0.0, double(area[a]) - g.spring[a]), 0.45) * dt / far;
            const double now = (s[a] + g.lift[a] * gain[a] * dt + F * s[b]) / (1 + F); s[a] = float(std::min(std::max(now, double(g.base[a])), s[b] + 0.55 * far + std::max(0.0f, g.base[a] - g.base[b])));
        }
        for (size_t a = 0; a < all; ++a) { g.z[a] = g.fixed[a] ? 0.f : std::max(0.f, s[a] - g.base[a]); }
        // Soil creeps: tops grow round over some seventy metres.
        const double D = *std::max_element(g.creep.begin(), g.creep.end()); const int parts = std::max(1, int(std::ceil(D * dt / (0.22 * g.cell * g.cell)))); const float w = float(dt / parts / (g.cell * g.cell));
        for (int p = 0; p < parts; ++p) { std::vector<float> was(g.z); for (int j = 1; j < n - 1; ++j) { for (int i = 1; i < n - 1; ++i) { const size_t a = size_t(j) * n + i; if (!g.fixed[a]) { g.z[a] = was[a] + w * g.creep[a] * (was[a - 1] + was[a + 1] + was[a - size_t(n)] + was[a + size_t(n)] - 4 * was[a]); } } } }
    }
    // The valley floor: as far as the brook has swung, all is level with it.
    std::vector<float> floorAt(all, 1e9f), near(all, 9.f); for (size_t a = 0; a < all; ++a) { s[a] = g.base[a] + g.z[a]; }
    for (size_t a = 0; a < all; ++a) { if (g.fixed[a] || area[a] < 4.0e5f + g.spring[a]) { continue; } const double wide = std::min(210.0, 26.0 + 62.0 * std::sqrt(area[a] * 1e-6)); const int r = int(1.9 * wide / g.cell) + 1, i = int(a % n), j = int(a / n);
        for (int y = std::max(0, j - r); y <= std::min(n - 1, j + r); ++y) { for (int x = std::max(0, i - r); x <= std::min(n - 1, i + r); ++x) { const double d = std::hypot(double(x - i), double(y - j)) * g.cell / wide; if (d > 1.9) { continue; } const size_t b = size_t(y) * n + x; near[b] = std::min(near[b], float(d)); floorAt[b] = std::min(floorAt[b], float(s[a] + 0.012 * d * wide + (d > 1 ? 40 * (d - 1) : 0))); } } }
    for (size_t a = 0; a < all; ++a) { if (!g.fixed[a] && near[a] < 1.9f && s[a] > floorAt[a]) { const double keep = smoothstep(0.75, 1.85, near[a]); g.z[a] = float(std::max(0.0, floorAt[a] + (s[a] - floorAt[a]) * keep - g.base[a])); } }
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 3) { return 2; }
    const std::string mode = argv[1]; std::vector<Cell> cells(size_t(kSide) * kSide);
    if (mode == "sample") {
        TerrainParams p = makeEarthlikeParams(kArdenRadiusM, 42); auto bank = std::make_shared<StampBank>(); bank->loadManifest("Content/Terrain/Stamps/arden/arden_stamps_manifest.json"); p.stampBank = bank;
        auto map = std::make_shared<NatureMap>(); if (!map->load("Content/Terrain/Stamps/arden/" + std::string(natureFile("arden")))) { return 1; }
        TerrainModel land(p); NatureParams q; natureOf("arden", q); q.nearHills = 1.0; land.setNature(map, q); std::atomic<int> row{0}; std::vector<std::thread> crew;
        for (int t = 0; t < 8; ++t) { crew.emplace_back([&] { for (int j; (j = row++) < kSide;) { for (int i = 0; i < kSide; ++i) { Cell& c = cells[size_t(j) * kSide + i]; land.hillGround(dirAt(i, j, p.radiusM), c.height, c.water, c.homeM, c.bankM, c.room); } } }); } for (auto& t : crew) { t.join(); }
        FILE* f = std::fopen(argv[2], "wb"); const bool ok = f && std::fwrite(cells.data(), sizeof(Cell), cells.size(), f) == cells.size(); if (f) { std::fclose(f); } return ok ? 0 : 1;
    }
    FILE* f = std::fopen(argv[2], "rb"); if (!f || std::fread(cells.data(), sizeof(Cell), cells.size(), f) != cells.size()) { std::puts("no cells"); return 1; } std::fclose(f);
    // A pool keeps a flat rim one cell wide, or the soft curve between the knots would lift its bank.
    { std::vector<uint8_t> wet(cells.size()); for (size_t a = 0; a < cells.size(); ++a) { wet[a] = cells[a].bankM <= 0.f; }
      for (int j = 1; j < kSide - 1; ++j) { for (int i = 1; i < kSide - 1; ++i) { const size_t a = size_t(j) * kSide + i; for (int y = -1; y <= 1; ++y) { for (int x = -1; x <= 1; ++x) { if (wet[a + size_t(y) * kSide + x]) { cells[a].bankM = 0.f; } } } } } }
    // What stands behind the hills, seen from each of the two towns: before a mountain they reach somewhat over half its height, under an empty sky they may stand 4.6 degrees high.
    struct Town { double lat, lon, edgeM, leastRise, x = 0, y = 0, eyeM = 0; double most[360] = {}, edge[360] = {}; struct Peak { double x, y, topM, tall; }; std::vector<Peak> peaks; } towns[2] = {{-28.2438, 4.6784, 240, 0.022}, {-30.5672, 3.4612, 4900, 0.030}};
    for (Town& t : towns) {
        const double la = t.lat * kPi / 180, lo = t.lon * kPi / 180; const Vec3d d(std::cos(la) * std::cos(lo), std::cos(la) * std::sin(lo), std::sin(la)); const double up = dot(d, kMid);
        t.x = dot(d, kAxes.east) / up * kArdenRadiusM / kCell + .5 * kSide; t.y = dot(d, kAxes.north) / up * kArdenRadiusM / kCell + .5 * kSide;
        const auto high = [&](double x, double y) { const int i = std::min(std::max(int(x), 0), kSide - 1), j = std::min(std::max(int(y), 0), kSide - 1); const Cell& c = cells[size_t(j) * kSide + i]; return double(std::max(0.f, std::max(c.height, c.water))); };
        t.eyeM = high(t.x, t.y) + 1.7; double behind[360], raw[360];
        for (int a = 0; a < 360; ++a) { const double c = std::cos(a * kPi / 180), n = std::sin(a * kPi / 180); behind[a] = 0; for (double m = 8000 + t.edgeM; m < 50000; m += 60) { const double x = t.x + c * m / kCell, y = t.y + n * m / kCell; if (x < 0 || y < 0 || x >= kSide || y >= kSide) { break; } behind[a] = std::max(behind[a], (high(x, y) - t.eyeM - m * m / (2 * kArdenRadiusM)) / m); } }
        for (int a = 0; a < 360; ++a) { double least = 1; for (int k = -5; k <= 5; ++k) { const double b = behind[(a + k + 360) % 360]; least = std::min(least, std::min(0.080, std::max(0.50 * b, 0.080 * (1 - smoothstep(0., .05, b))))); } raw[a] = std::max(least, t.leastRise);
            const double c = std::cos(a * kPi / 180), n = std::sin(a * kPi / 180); t.edge[a] = std::min(t.eyeM, high(t.x + c * t.edgeM / kCell, t.y + n * t.edgeM / kCell) + 1.7); } // (whoever stands at the edge of the town may stand lower than its middle)
        // (Jumps from one direction to the next were walls and straight ends in the land.)
        for (int a = 0; a < 360; ++a) { double sum = 0, all = 0; for (int k = -30; k <= 30; ++k) { const double w = std::exp(-k * k / 200.); sum += w * raw[(a + k + 360) % 360]; all += w; } t.most[a] = sum / all; }
        // Its landmarks: mountains that stand three to eight degrees over the town's horizon, a degree and a half above the land fifteen degrees to either side, no two within twelve degrees.
        // (Of the great walls no hill can hide much; it is the mountain standing alone that is lost behind one.)
        for (int a = 0; a < 360; ++a) {
            const double tall = behind[a]; if (tall < 0.052 || tall > 0.140) { continue; } double left = tall, right = tall; bool first = true;
            for (int k = 1; k <= 15; ++k) { const double l = behind[(a + 360 - k) % 360], r = behind[(a + k) % 360]; left = std::min(left, l); right = std::min(right, r); if (k <= 12) { first &= l < tall && r <= tall; } }
            if (!first || std::max(left, right) > tall - 0.026) { continue; }
            const double c = std::cos(a * kPi / 180), n = std::sin(a * kPi / 180); double best = -1, at = 0; for (double m = 8000 + t.edgeM; m < 50000; m += 60) { const double x = t.x + c * m / kCell, y = t.y + n * m / kCell; if (x < 0 || y < 0 || x >= kSide || y >= kSide) { break; } const double v = (high(x, y) - t.eyeM - m * m / (2 * kArdenRadiusM)) / m; if (v > best) { best = v; at = m; } }
            Town::Peak p{t.x + c * at / kCell, t.y + n * at / kCell, 0, best}; p.topM = high(p.x, p.y); t.peaks.push_back(p);
            std::printf("  landmark at %.0f degrees from north, %.1f km off, %.1f degrees tall\n", std::fmod(450. - a, 360.), at / 1000, best * 57.3);
        }
        double mean = 0; for (const double v : t.most) { mean += v / 360; } std::printf("hills may stand %.1f degrees high on the mean from (%.2f, %.2f)\n", mean * 57.3, t.lat, t.lon);
    }
    // How far the sea is: hills die away towards it over one to three kilometres.
    std::vector<float> sea(cells.size()); for (size_t a = 0; a < cells.size(); ++a) { sea[a] = cells[a].height <= 0.5f && cells[a].water <= 1.f ? 0.f : 1e6f; }
    for (int pass = 0; pass < 2; ++pass) {
        const float one = float(kCell), two = float(kCell * 1.41421);
        for (int j = 1; j < kSide; ++j) { for (int i = 1; i < kSide - 1; ++i) { const size_t a = size_t(j) * kSide + i; sea[a] = std::min(sea[a], std::min(std::min(sea[a - 1], sea[a - kSide]) + one, std::min(sea[a - kSide - 1], sea[a - kSide + 1]) + two)); } }
        for (int j = kSide - 2; j >= 0; --j) { for (int i = kSide - 2; i >= 1; --i) { const size_t a = size_t(j) * kSide + i; sea[a] = std::min(sea[a], std::min(std::min(sea[a + 1], sea[a + kSide]) + one, std::min(sea[a + kSide + 1], sea[a + kSide - 1]) + two)); } }
    }
    // On the ways out of a town its landmarks stay in sight. Where a hill within four kilometres and a half would hide more than the lower half of one, all the hills about it are lowered together,
    // each keeping its form. (Held one by one under the line of sight they became planes with sharp edges.)
    const auto openSights = [&](std::vector<float>& z, const std::vector<float>& base, const std::vector<uint8_t>& fixed, int n, double cell) {
        const double skip = cell / kCell; const std::vector<float> first(z);
        for (int turn = 0; turn < 12; ++turn) { std::vector<float> share(z.size(), 1.f); size_t held = 0;
            for (const Town& t : towns) { for (const Town::Peak& p : t.peaks) {
                const auto top = [&](double x, double y) { const int i = std::min(std::max(int(x), 0), n - 2), j = std::min(std::max(int(y), 0), n - 2); const double u = clampd(x - i, 0., 1.), v = clampd(y - j, 0., 1.); const size_t a = size_t(j) * n + i; const auto s = [&](size_t b) { return double(base[b]) + z[b]; }; return lerpd(lerpd(s(a), s(a + 1), u), lerpd(s(a + size_t(n)), s(a + size_t(n) + 1), u), v); };
                const double tx = t.x / skip - .5, ty = t.y / skip - .5, px = p.x / skip - .5, py = p.y / skip - .5; const int reach = int((t.edgeM + 7600) / cell) + 1;
                for (int j = std::max(1, int(ty) - reach); j < std::min(n - 1, int(ty) + reach); ++j) { for (int i = std::max(1, int(tx) - reach); i < std::min(n - 1, int(tx) + reach); ++i) {
                    const size_t a = size_t(j) * n + i; if (fixed[a] || z[a] <= 4.f) { continue; } const double off = std::hypot(i - tx, j - ty) * cell - t.edgeM; if (off > 7500) { continue; }
                    const double far = std::hypot(px - i, py - j) * cell, ux = (px - i) * cell / far, uy = (py - j) * cell / far; double low = 1e9;
                    for (double m = cell; m < 4500; m += cell) { const double x = i - ux * m / cell, y = j - uy * m / cell; if (x < 1 || y < 1 || x > n - 2 || y > n - 2) { break; }
                        const double from = std::hypot(x - tx, y - ty) * cell - t.edgeM, s = top(x, y), all = far + m, up = (p.topM - s - all * all / (2 * kArdenRadiusM)) / all; // (how steeply one looks up at it from there)
                        low = std::min(low, s + 3.0 + std::max(0.012, 0.5 * up) * m + 220 * smoothstep(3800., 6000., from)); }
                    const double less = double(base[a]) + z[a] - low; if (less > 0) { share[a] = std::min(share[a], float(std::max(0.45, 1 - 2.2 * less / z[a]))); ++held; }
                } }
            } }
            std::printf("  sights: %zu points of %.0f m too high\n", held, cell); if (!held) { break; }
            const int r = int(420 / cell); for (int pass = 0; pass < 2; ++pass) { // (the least about a place, then its mean: no edge anywhere)
                for (int way = 0; way < 2; ++way) { std::vector<float> was(share); for (int j = r; j < n - r; ++j) { for (int i = r; i < n - r; ++i) { const size_t a = size_t(j) * n + i; double sum = 0, all = 0; float least = 1; for (int k = -r; k <= r; ++k) { const float v = was[way ? a + ptrdiff_t(k) * n : a + ptrdiff_t(k)]; const double w = 1 + std::cos(k * kPi / (r + 1)); sum += w * v; all += w; if (std::abs(k) <= 150 / cell) { least = std::min(least, v); } } share[a] = pass ? float(sum / all) : least; } } } }
            for (size_t a = 0; a < z.size(); ++a) { z[a] *= share[a]; } }
        double was = 0, is = 0; size_t many = 0; for (size_t a = 0; a < z.size(); ++a) { if (first[a] > z[a] + .5f) { was += first[a]; is += z[a]; ++many; } } if (many) { std::printf("  sights: %.0f square km lowered, from %.0f to %.0f m on the mean\n", many * cell * cell * 1e-6, was / many, is / many); }
    };
    const uint32_t seed = argc > 4 ? uint32_t(std::atoi(argv[4])) : 7u; Net g;
    for (const int skip : {4, 2, 1}) {
        Net now; now.n = kSide / skip; now.cell = kCell * skip; const size_t all = size_t(now.n) * now.n; now.base.resize(all); now.z.assign(all, 0.f); now.lift.resize(all); now.cap.resize(all); now.fixed.resize(all); now.spring.resize(all); now.creep.resize(all); std::vector<float> rise(all, 0.f);
        for (int j = 0; j < now.n; ++j) { for (int i = 0; i < now.n; ++i) {
            const size_t a = size_t(j) * now.n + i; float low = 1e9f, home = 1e9f, bank = 1e9f, room = 1.f, water = -1e9f; for (int y = 0; y < skip; ++y) { for (int x = 0; x < skip; ++x) { const Cell& c = cells[size_t(j * skip + y) * kSide + i * skip + x]; low = std::min(low, c.height); home = std::min(home, c.homeM); bank = std::min(bank, c.bankM); room = std::min(room, c.room); water = std::max(water, c.water > c.height ? c.water : -1e9f); } }
            const double X = (i + .5 - .5 * now.n) * now.cell, Y = (j + .5 - .5 * now.n) * now.cell, out = std::hypot(X, Y); const Vec3d where(X, Y, 0);
            now.base[a] = std::max(low, water); now.fixed[a] = home <= 0 || bank <= 45 || room <= 0.02f || water > -1e8f;
            double sight = 9.0 + 0.045 * std::max(0.f, home); // (from the small places)
            for (const Town& t : towns) {
                const double dx = ((i + .5) * skip - t.x) * kCell, dy = ((j + .5) * skip - t.y) * kCell, off = std::hypot(dx, dy) - t.edgeM; if (off > 16000) { continue; }
                const double a = std::atan2(dy, dx) * 180 / kPi + 360; const int k = int(a) % 360; const double angle = lerpd(t.most[k], t.most[(k + 1) % 360], a - std::floor(a));
                sight = std::min(sight, std::max(5.0, lerpd(t.edge[k], t.edge[(k + 1) % 360], a - std::floor(a)) + 2.0 + angle * std::max(0., off) - double(now.base[size_t(j) * now.n + i])) + 200. * smoothstep(9000., 16000., off));
            }
            const auto noise = [&](double m, uint32_t k) { return double(gradientNoise3(where * (1 / m), seed + k)); };
            // The countries: rugged (close ridges) or broad (long backs), high or calm. And crests of one country are not of one height.
            const double rugged = smoothstep(-.30, .34, noise(7600., 11) + .35 * noise(2900., 13)), lively = smoothstep(-.42, .02, noise(9800., 14) + .40 * noise(3700., 15)), crest = clampd(.80 + 1.05 * noise(2700., 16) + .60 * noise(1150., 17), .22, 1.35);
            const double most = lerpd(130., 330., rugged) * lerpd(.20, 1.0, lively), seaM = sea[size_t(std::min(kSide - 1, j * skip + skip / 2)) * kSide + std::min(kSide - 1, i * skip + skip / 2)];
            const double shore = smoothstep(150., 1900. + 2600. * noise(3300., 18) + 900. * noise(1200., 19), seaM), inland = smoothstep(0.02, 0.6, room) * (1.0 - smoothstep(49000., 56000., out));
            const double hill = crest / std::sqrt(1.0 / (sight * sight) + 1.0 / (most * most)) * inland * shore;
            // The swells: long rises on the ground as it is, with the dips it leaves between them.
            const Vec3d drawn = where + Vec3d(noise(2600., 23), noise(2600., 24), 0) * 1500. + Vec3d(noise(900., 28), noise(900., 29), 0) * 330.; const double other = smoothstep(-.15, .15, noise(5600., 32));
            const auto waves = [&](double turn, double k) { const double along = drawn.x * std::cos(turn) + drawn.y * std::sin(turn), across = -drawn.x * std::sin(turn) + drawn.y * std::cos(turn); return gradientNoise3(Vec3d(along / 640., across / 900., 5.1 + k), seed + 25) + .42 * gradientNoise3(Vec3d(along / 330., across / 440., 9.4 + k), seed + 26); };
            const double wave = lerpd(waves(0.45, 0), waves(1.75, 20), other) * (1 + .5 * other * (1 - other)) + .16;
            const double wide = lerpd(.45, 1., smoothstep(12000., 8000., std::hypot((i + .5) * skip - towns[1].x, (j + .5) * skip - towns[1].y) * kCell)); // (from a small place they start sooner)
            const double swell = 100. * lerpd(.75, 1.15, smoothstep(-.3, .3, noise(5200., 27))) * (std::sqrt(wave * wave + .012) + wave) * .5 * inland * smoothstep(0., wide * std::max(300., 760. + 1500. * noise(1900., 30) + 500. * noise(700., 31)), home) * smoothstep(45., 330., bank) * smoothstep(60., 900., seaM);
            now.spring[a] = float(3.5e4 * std::pow(22., 1. - rugged)); now.creep[a] = float(skip == 1 ? lerpd(170., 120., rugged) : lerpd(620., 130., rugged));
            now.cap[a] = float(hill + 1.7 * swell); now.lift[a] = float(hill / 82.0 * lerpd(0.45, 1.70, rugged)); if (now.cap[a] < 0.2f) { now.fixed[a] = 1; } rise[a] = float(swell);
            if (g.z.empty() && !now.fixed[a]) { now.z[a] = float(std::min(0.7 * now.cap[a], 24.0 + 52.0 * gradientNoise3(where * (1 / 3400.), seed + 21) + 26.0 * gradientNoise3(where * (1 / 1300.), seed + 22) + 6.0 * hashToUnit(mix64(a * 31u + seed)))); }
            if (!g.z.empty()) { const double x = std::max(0., (i + .5) / 2 - .5), y = std::max(0., (j + .5) / 2 - .5); const int u = std::min(int(x), g.n - 2), v = std::min(int(y), g.n - 2); const double fx = std::min(1., x - u), fy = std::min(1., y - v); const size_t b = size_t(v) * g.n + u; now.z[a] = now.fixed[a] ? 0.f : float(lerpd(lerpd(g.z[b], g.z[b + 1], fx), lerpd(g.z[b + size_t(g.n)], g.z[b + size_t(g.n) + 1], fx), fy)); }
        } }
        if (skip == 1) { for (size_t a = 0; a < all; ++a) { if (!now.fixed[a]) { now.z[a] += rise[a] * float(1.0 - 0.80 * smoothstep(10., 55., now.z[a])); } } }
        if (skip == 2) { openSights(now.z, now.base, now.fixed, now.n, now.cell); } // (before the water's last work, so that it cuts the new slopes too)
        g = std::move(now); const int steps = skip == 4 ? 160 : skip == 2 ? 60 : 30; carve(g, steps, skip == 4 ? 6.0 : skip == 2 ? 3.0 : 1.5, seed);
        // (The water knows no line of sight: what stands over it is pressed down, softly, so that a crest stays a crest.)
        size_t over = 0, free = 0; double sum = 0; for (size_t a = 0; a < g.z.size(); ++a) { if (g.fixed[a]) { continue; } ++free; sum += g.z[a]; if (skip == 1 && g.z[a] > 0.6f * g.cap[a]) { const double c = g.cap[a], x = (g.z[a] - 0.6 * c) / (0.4 * c); g.z[a] = float(0.6 * c + 0.4 * c * std::tanh(x)); ++over; } }
        std::printf("%d m: %zu free cells of %zu, mean %.0f m, %zu pressed down\n", int(g.cell), free, g.z.size(), sum / double(std::max<size_t>(1, free)), over); std::fflush(stdout);
    }
    // Nothing that is added climbs by more than one in two, whatever lies beside it, and near the towns, where people walk, by one in three.
    { size_t held = 0; std::vector<float>& z = g.z; const int n = g.n; std::vector<float> rise(z.size()), cut(z.size(), 0.f);
      for (int j = 0; j < n; ++j) { for (int i = 0; i < n; ++i) { double off = 1e9; for (const Town& t : towns) { off = std::min(off, std::hypot(i + .5 - t.x, j + .5 - t.y) * kCell - t.edgeM); } rise[size_t(j) * n + i] = float(kCell * lerpd(.33, .5, smoothstep(3000., 10000., off))); } }
      for (int pass = 0; pass < 2; ++pass) {
        const auto hold = [&](size_t a, size_t b, size_t c, size_t d, size_t e) { const float most = std::min(std::min(z[b], z[c]) + rise[a], std::min(z[d], z[e]) + 1.41421f * rise[a]); if (z[a] > most) { if (z[a] > most + .4f) { cut[a] = .16f; } z[a] = most; ++held; } };
        for (int j = 1; j < n; ++j) { for (int i = 1; i < n - 1; ++i) { const size_t a = size_t(j) * n + i; hold(a, a - 1, a - n, a - n - 1, a - n + 1); } }
        for (int j = n - 2; j >= 0; --j) { for (int i = n - 2; i >= 1; --i) { const size_t a = size_t(j) * n + i; hold(a, a + 1, a + n, a + n + 1, a + n - 1); } } }
      // (Where it was held its flanks are planes: soil rounds them.)
      for (int p = 0; p < 2; ++p) { std::vector<float> was(cut); for (int j = 1; j < n - 1; ++j) { for (int i = 1; i < n - 1; ++i) { const size_t a = size_t(j) * n + i; cut[a] = std::max(was[a], .6f * std::max(std::max(was[a - 1], was[a + 1]), std::max(was[a - size_t(n)], was[a + size_t(n)]))); } } }
      for (int p = 0; p < 5; ++p) { std::vector<float> was(z); for (int j = 1; j < n - 1; ++j) { for (int i = 1; i < n - 1; ++i) { const size_t a = size_t(j) * n + i; if (!g.fixed[a]) { z[a] = was[a] + cut[a] * (was[a - 1] + was[a + 1] + was[a - size_t(n)] + was[a + size_t(n)] - 4 * was[a]); } } } }
      std::printf("%zu points held\n", held); }
    openSights(g.z, g.base, g.fixed, g.n, kCell);
    // Two centimetres to a step.
    std::vector<uint16_t> out(g.z.size()); for (size_t a = 0; a < out.size(); ++a) { out[a] = uint16_t(std::min(65535.0, std::round(double(g.z[a]) * 50.0))); }
    const char mark[8] = {'H', 'I', 'L', 'L', 'S', '0', '1', 0}; const int32_t side = kSide; const double head[4] = {kMid.x, kMid.y, kMid.z, kCell};
    f = std::fopen(argv[3], "wb"); if (!f) { return 1; } bool ok = std::fwrite(mark, 1, 8, f) == 8; ok &= std::fwrite(&side, 4, 1, f) == 1; ok &= std::fwrite(head, 8, 4, f) == 4; ok &= std::fwrite(out.data(), 2, out.size(), f) == out.size(); ok &= std::fclose(f) == 0; std::puts(ok ? "written" : "NOT WRITTEN"); return ok ? 0 : 1;
}
