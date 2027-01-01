#include "PlanetNature.h"
#include "PlanetNoise.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "PlanetCubeSphere.h"

namespace planet {

namespace {

constexpr int kBorder = 3;
constexpr int kMarks = 7; // flow, sand, alluvium, rain, rock, hard, rugged
constexpr double kQuarter = kPi / 4.0;

struct FileHeader {
    char magic[8]; // "PNATURE2"
    uint32_t cells;
    uint32_t marks;
    uint32_t seed;
    float radiusM;
    float lowM;
    float highM;
};

// Weights of four neighbouring values on a curve through the middle two, and the curve's slope.
void curve(double t, double* w, double* d) {
    const double t2 = t * t, t3 = t2 * t;
    w[0] = 0.5 * (-t3 + 2.0 * t2 - t);
    w[1] = 0.5 * (3.0 * t3 - 5.0 * t2 + 2.0);
    w[2] = 0.5 * (-3.0 * t3 + 4.0 * t2 + t);
    w[3] = 0.5 * (t3 - t2);
    d[0] = 0.5 * (-3.0 * t2 + 4.0 * t - 1.0);
    d[1] = 0.5 * (9.0 * t2 - 10.0 * t);
    d[2] = 0.5 * (-9.0 * t2 + 8.0 * t + 1.0);
    d[3] = 0.5 * (3.0 * t2 - 2.0 * t);
}

} // namespace

NatureParams ardenNature() {
    NatureParams p;
    p.seed = 42;
    p.radiusM = kArdenRadiusM;
    p.cells = SPACE_FULL_SIZE_WORLDS ? 3072 : 2048;
    p.plates = SPACE_FULL_SIZE_WORLDS ? 20 : 14;
    p.lakes = 0.6;
    p.iceAgeC = 7.0;
    p.strata = 0.42; // trap country in some regions: stair-stepped hills and valley walls
    p.strataStepM = 52.0;
    p.strataBroken = 1.0;
    p.strataLowOnly = 1.0;
    p.crestM = 420.0;
    p.hummocks = 1.1;
    p.bumps = 1.0;
    p.gullyDepth = 0.16;
    p.outcrops = 0.80;
    p.woodEdges = 1.0;
    p.snowfields = 1.0;
    p.greenLedges = 1.0;
    p.oldWoods = 1.0;
    p.riverLoops = 1.0;
    p.strand = 1.0;
    p.stacks = 0.45;
    p.gorges = 0.5;
    p.gorgeLedges = 1.0;
    p.terraces = 1.0;
    p.lava = 0.13;
    p.plains = 1.0;
    p.hills = 1.05;
    p.draws = 1.0;
    p.cones = 0.35;
    if (SPACE_FULL_SIZE_WORLDS) {
        p.coastM = 130000.0;
        p.beltM = 4100.0;
        p.beltWidthM = 84000.0;
    }
    return p;
}

NatureParams kharisNature() {
    NatureParams p;
    p.seed = 73;
    p.radiusM = kKharisGroundM;
    p.cells = SPACE_FULL_SIZE_WORLDS ? 3072 : 2048;
    p.sea = false;
    p.plates = SPACE_FULL_SIZE_WORLDS ? 22 : 11;
    p.beltM = 2600.0;
    p.beltWidthM = 38000.0;
    p.riftM = 1500.0;
    p.swellM = 700.0;
    p.swellWavelengthM = 330000.0;
    p.baseM = 1450.0;
    p.wear = 1.35;
    p.steepest = 0.70;
    p.strata = 0.85;
    p.strataStepM = 120.0;
    p.rainfall = 0.12;
    p.sand = 0.46;
    p.tiledDunes = true;
    p.crestM = 340.0;
    p.gullyDepth = 0.12;
    p.gullyWavelengthM = 720.0;
    p.rollM = 14.0;
    p.washes = 2.1;
    p.flats = 0.42;
    p.hummocks = 1.8;
    p.bumps = 1.0;
    p.hills = 0.40;
    p.draws = 0.55;
    p.craters = 0.38;
    p.lava = 0.27;
    p.cones = 0.9;
    p.yardangs = 0.42;
    p.gorges = 0.8;
    p.gorgeLedges = 1.0;
    p.terraces = 0.6;
    p.tors = 0.25;
    return p;
}

double outcropBandAt(const NatureParams& n, const Vec3d& unitDir, double& line) {
    line = 1.0;
    if (n.outcrops <= 0.0) { return 0.0; }
    const uint32_t seed = n.seed + 29300u;
    const auto noise = [&](const Vec3d& at, double wide, uint32_t salt) { return gradientNoise3(at * (n.radiusM / wide), seed + salt); };
    const double where = noise(unitDir, 23000.0, 0) + 0.40 * noise(unitDir, 6500.0, 1), need = 0.68 - 0.62 * n.outcrops, region = smoothstep(need - 0.04, need + 0.10, where); // (some country is full of them, some has none for a day's walk)
    if (region <= 0.0) { return 0.0; }
    const double stretch = noise(unitDir, 420.0, 2) + 0.45 * noise(unitDir, 150.0, 3), whole = region * smoothstep(0.12, 0.34, stretch);
    if (whole <= 0.0) { return 0.0; }
    const Vec3d axis(0.48, 0.62, 0.62), p = unitDir * (n.radiusM / 2600.0), bent = unitDir + Vec3d(gradientNoise3(p, seed + 4u), gradientNoise3(p, seed + 5u), gradientNoise3(p, seed + 6u)) * (300.0 / n.radiusM);
    const Vec3d q = bent - axis * (0.70 * dot(bent, axis));
    line = noise(q, 900.0, 7);
    return whole;
}

bool natureOf(const std::string& world, NatureParams& out) {
    if (world == "arden") { out = ardenNature(); return true; }
    if (world == "kharis") { out = kharisNature(); return true; }
    return false;
}

Vec3d NatureMap::cellDirection(int n, int face, double i, double j) {
    return faceUvToDirection(face, -1.0 + 2.0 * i / n, -1.0 + 2.0 * j / n);
}

void NatureMap::locate(const Vec3d& unitDir, int& face, double& a, double& b) {
    const FaceUv uv = directionToFaceUv(unitDir);
    face = uv.face;
    a = uv.u;
    b = uv.v;
}

size_t NatureMap::memoryBytes() const {
    size_t sum = 0;
    for (const Level& level : Height) { sum += level.height.size() * 2 + level.marks.size(); }
    return sum;
}

// Fills the border of every face from the faces it meets.
void NatureMap::finish(Level& level) const {
    const int n = level.n, w = n + 2 * kBorder;
    for (int face = 0; face < kFaceCount; ++face) {
        for (int j = -kBorder; j < n + kBorder; ++j) {
            for (int i = -kBorder; i < n + kBorder; ++i) {
                if (i >= 0 && j >= 0 && i < n && j < n) { i = n - 1; continue; }
                int f = 0;
                double a = 0.0, b = 0.0;
                locate(cellDirection(n, face, i + 0.5, j + 0.5), f, a, b);
                const int si = std::clamp(static_cast<int>((a + 1.0) * 0.5 * n), 0, n - 1);
                const int sj = std::clamp(static_cast<int>((b + 1.0) * 0.5 * n), 0, n - 1);
                const size_t to = static_cast<size_t>((face * w + j + kBorder) * w + i + kBorder);
                const size_t from = static_cast<size_t>((f * w + sj + kBorder) * w + si + kBorder);
                level.height[to] = level.height[from];
                if (!level.marks.empty()) {
                    std::memcpy(&level.marks[to * kMarks], &level.marks[from * kMarks], kMarks);
                }
            }
        }
    }
    // That was the nearest cell. The grids of two faces meet at an angle, so now read the neighbour at the very place.
    std::vector<std::pair<size_t, uint16_t>> better;
    for (int face = 0; face < kFaceCount; ++face) {
        for (int j = -kBorder; j < n + kBorder; ++j) {
            for (int i = -kBorder; i < n + kBorder; ++i) {
                if (i >= 0 && j >= 0 && i < n && j < n) { i = n - 1; continue; }
                int f = 0;
                double a = 0.0, b = 0.0;
                locate(cellDirection(n, face, i + 0.5, j + 0.5), f, a, b);
                const double x = (a + 1.0) * 0.5 * n - 0.5, y = (b + 1.0) * 0.5 * n - 0.5;
                const int si = std::clamp(static_cast<int>(std::floor(x)), -1, n - 1), sj = std::clamp(static_cast<int>(std::floor(y)), -1, n - 1);
                double wx[4], wy[4], d[4], h = 0.0;
                curve(x - si, wx, d);
                curve(y - sj, wy, d);
                for (int q = 0; q < 4; ++q) {
                    for (int c = 0; c < 4; ++c) { h += wy[q] * wx[c] * level.height[static_cast<size_t>((f * w + sj - 1 + q + kBorder) * w + si - 1 + c + kBorder)]; }
                }
                better.emplace_back(static_cast<size_t>((face * w + j + kBorder) * w + i + kBorder), static_cast<uint16_t>(clampd(h + 0.5, 0.0, 65535.0)));
            }
        }
    }
    for (const auto& [to, height] : better) { level.height[to] = height; }
}

bool NatureMap::save(const std::string& path, const NatureParams& params, const std::vector<float>& heightM,
                     const std::vector<uint8_t>& marks, int marksPerFace, const std::vector<RiverReach>& reaches,
                     const std::vector<LakeCell>& lakes) {
    float low = 1.0e9f, high = -1.0e9f;
    for (const float h : heightM) { low = std::min(low, h); high = std::max(high, h); }
    FileHeader head{};
    std::memcpy(head.magic, "PNATURE3", 8);
    head.cells = static_cast<uint32_t>(params.cells);
    head.marks = static_cast<uint32_t>(marksPerFace);
    head.seed = params.seed;
    head.radiusM = static_cast<float>(params.radiusM);
    head.lowM = low;
    head.highM = high;
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) { return false; }
    std::vector<uint16_t> packed(heightM.size());
    for (size_t i = 0; i < packed.size(); ++i) {
        packed[i] = static_cast<uint16_t>((heightM[i] - low) / std::max(1.0f, high - low) * 65535.0f + 0.5f);
    }
    bool ok = std::fwrite(&head, sizeof head, 1, file) == 1;
    ok = ok && std::fwrite(packed.data(), 2, packed.size(), file) == packed.size();
    ok = ok && std::fwrite(marks.data(), 1, marks.size(), file) == marks.size();
    const uint32_t count = static_cast<uint32_t>(reaches.size());
    ok = ok && std::fwrite(&count, sizeof count, 1, file) == 1;
    ok = ok && std::fwrite(reaches.data(), sizeof(RiverReach), reaches.size(), file) == reaches.size();
    const uint32_t wet = static_cast<uint32_t>(lakes.size());
    ok = ok && std::fwrite(&wet, sizeof wet, 1, file) == 1;
    ok = ok && std::fwrite(lakes.data(), sizeof(LakeCell), lakes.size(), file) == lakes.size();
    return std::fclose(file) == 0 && ok;
}

bool CarvedHills::load(const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) { return false; }
    char mark[8] = {}; int32_t side = 0; double head[4] = {};
    bool ok = std::fread(mark, 1, 8, file) == 8 && std::memcmp(mark, "HILLS01", 8) == 0 && std::fread(&side, 4, 1, file) == 1 && side >= 64 && side <= 8192 && std::fread(head, 8, 4, file) == 4 && head[3] > 1.0 && head[3] < 1000.0;
    std::vector<uint16_t> added;
    if (ok) { added.resize(static_cast<size_t>(side) * static_cast<size_t>(side)); ok = std::fread(added.data(), 2, added.size(), file) == added.size() && std::fgetc(file) == EOF; }
    std::fclose(file);
    if (!ok) { return false; }
    Side = side; CellM = head[3]; Mid = normalized(Vec3d(head[0], head[1], head[2])); East = normalized(cross(Vec3d(0.0, 0.0, 1.0), Mid)); North = cross(Mid, East); Added.swap(added);
    return true;
}

double CarvedHills::at(const Vec3d& unitDir, double radiusM) const {
    const double up = dot(unitDir, Mid);
    if (Side == 0 || up < 0.9) { return 0.0; }
    const double x = dot(unitDir, East) / up * radiusM / CellM + 0.5 * Side, y = dot(unitDir, North) / up * radiusM / CellM + 0.5 * Side;
    if (!(x > 2.0 && y > 2.0 && x < Side - 3.0 && y < Side - 3.0)) { return 0.0; }
    // (A curve through sixteen knots with no kink in its slope: the light would show every knot.)
    const int i = static_cast<int>(x), j = static_cast<int>(y);
    const auto weights = [](double t, double* w) { const double u = 1.0 - t; w[0] = u * u * u / 6.0; w[1] = (3.0 * t * t * t - 6.0 * t * t + 4.0) / 6.0; w[2] = (3.0 * u * u * u - 6.0 * u * u + 4.0) / 6.0; w[3] = t * t * t / 6.0; };
    double wx[4], wy[4], sum = 0.0; weights(x - i, wx); weights(y - j, wy);
    for (int b = 0; b < 4; ++b) { const uint16_t* row = &Added[static_cast<size_t>(j - 1 + b) * static_cast<size_t>(Side) + static_cast<size_t>(i - 1)]; sum += wy[b] * (wx[0] * row[0] + wx[1] * row[1] + wx[2] * row[2] + wx[3] * row[3]); }
    return sum * 0.02;
}

bool NatureMap::load(const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) { return false; }
    Path = path;
    Hills.reset(); { auto carved = std::make_shared<CarvedHills>(); if (carved->load(path.substr(0, path.find_last_of("/\\") + 1) + "start_hills.bin")) { Hills = carved; } }
    FileHeader head{};
    bool ok = std::fread(&head, sizeof head, 1, file) == 1 && (std::memcmp(head.magic, "PNATURE2", 8) == 0 || std::memcmp(head.magic, "PNATURE3", 8) == 0) &&
              head.cells >= 64 && head.cells <= 8192 && head.marks >= 64 && head.marks <= head.cells && head.radiusM > 1000.0f;
    std::vector<Level> levels;
    if (ok) {
        RadiusM = static_cast<double>(head.radiusM);
        LowM = static_cast<double>(head.lowM);
        HighM = static_cast<double>(head.highM);
        Seed = head.seed;
        CellM = RadiusM * kPi * 0.5 / head.cells;
        for (int n = static_cast<int>(head.cells); n >= 32; n /= 2) {
            Level level;
            level.n = n;
            const size_t count = static_cast<size_t>(kFaceCount) * static_cast<size_t>(n + 2 * kBorder) * static_cast<size_t>(n + 2 * kBorder);
            level.height.assign(count, 0);
            if (n <= static_cast<int>(head.marks)) { level.marks.assign(count * kMarks, 0); }
            if (n == static_cast<int>(head.marks)) { FirstMarks = static_cast<int>(levels.size()); }
            levels.push_back(std::move(level));
        }
        const auto at = [](int n, int face, int i, int j) {
            const int w = n + 2 * kBorder;
            return static_cast<size_t>((face * w + j + kBorder) * w + i + kBorder);
        };
        const int n = levels[0].n;
        for (int face = 0; ok && face < kFaceCount; ++face) {
            for (int j = 0; ok && j < n; ++j) {
                ok = std::fread(&levels[0].height[at(n, face, 0, j)], 2, static_cast<size_t>(n), file) == static_cast<size_t>(n);
            }
        }
        Level& first = levels[static_cast<size_t>(FirstMarks)];
        for (int face = 0; ok && face < kFaceCount; ++face) {
            for (int j = 0; ok && j < first.n; ++j) {
                const size_t bytes = static_cast<size_t>(first.n) * kMarks;
                ok = std::fread(&first.marks[at(first.n, face, 0, j) * kMarks], 1, bytes, file) == bytes;
            }
        }
        uint32_t count = 0;
        ok = ok && std::fread(&count, sizeof count, 1, file) == 1 && count < 20000000u;
        if (ok) {
            Reaches.resize(count);
            ok = std::fread(Reaches.data(), sizeof(RiverReach), count, file) == count;
        }
        Lakes.clear();
        LakeBlocks.clear();
        if (ok && head.magic[7] == '3') {
            ok = std::fread(&count, sizeof count, 1, file) == 1 && count < 100000000u;
            if (ok) {
                Lakes.resize(count);
                ok = std::fread(Lakes.data(), sizeof(LakeCell), count, file) == count;
            }
            const uint32_t cells = head.cells, blocks = (cells + 7) / 8;
            if (ok && count) { LakeBlocks.assign((static_cast<size_t>(kFaceCount) * blocks * blocks + 63) / 64, 0); }
            for (const LakeCell& c : Lakes) {
                const uint32_t face = c.cell / (cells * cells), i = c.cell % cells, j = c.cell / cells % cells;
                if (face >= static_cast<uint32_t>(kFaceCount)) { ok = false; break; }
                const size_t b = (static_cast<size_t>(face) * blocks + j / 8) * blocks + i / 8;
                LakeBlocks[b / 64] |= uint64_t{1} << (b % 64);
            }
        }
        for (size_t l = 1; ok && l < levels.size(); ++l) {
            const Level& up = levels[l - 1];
            Level& down = levels[l];
            const bool marked = static_cast<int>(l) > FirstMarks;
            for (int face = 0; face < kFaceCount; ++face) {
                for (int j = 0; j < down.n; ++j) {
                    for (int i = 0; i < down.n; ++i) {
                        const size_t s[4] = {at(up.n, face, 2 * i, 2 * j), at(up.n, face, 2 * i + 1, 2 * j),
                                             at(up.n, face, 2 * i, 2 * j + 1), at(up.n, face, 2 * i + 1, 2 * j + 1)};
                        const size_t to = at(down.n, face, i, j);
                        down.height[to] = static_cast<uint16_t>((up.height[s[0]] + up.height[s[1]] + up.height[s[2]] + up.height[s[3]] + 2) / 4);
                        for (int m = 0; marked && m < kMarks; ++m) {
                            const size_t k = static_cast<size_t>(m);
                            down.marks[to * kMarks + k] = static_cast<uint8_t>(
                                (up.marks[s[0] * kMarks + k] + up.marks[s[1] * kMarks + k] + up.marks[s[2] * kMarks + k] + up.marks[s[3] * kMarks + k] + 2) / 4);
                        }
                    }
                }
            }
        }
        for (Level& level : levels) { finish(level); }
        // The coast, for the nodes that are to draw it finer: cells of the map with land on one side and sea on the other, and the nodes above them.
        constexpr int kCoastLevels = 11;
        Coast.levels.assign(kCoastLevels, {});
        for (int l = 0; l < kCoastLevels; ++l) { Coast.levels[static_cast<size_t>(l)].assign(((static_cast<size_t>(kFaceCount) << (2 * l)) + 63) / 64, 0); }
        const double sea = -LowM / std::max(1.0, HighM - LowM) * 65535.0;
        for (int face = 0; ok && LowM < 0.0 && face < kFaceCount; ++face) {
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) {
                    const auto wet = [&](int a, int b) { return static_cast<double>(levels[0].height[at(n, face, a, b)]) < sea; };
                    const bool here = wet(i, j);
                    if (here == wet(i + 1, j) && here == wet(i, j + 1)) { continue; }
                    for (int l = kCoastLevels - 1; l >= 0; --l) {
                        for (const auto& [a, b] : {std::pair{i, j}, std::pair{std::min(i + 1, n - 1), j}, std::pair{i, std::min(j + 1, n - 1)}}) {
                            Coast.set(face, l, static_cast<uint32_t>((static_cast<int64_t>(a) << l) / n), static_cast<uint32_t>((static_cast<int64_t>(b) << l) / n));
                        }
                    }
                }
            }
        }
    }
    std::fclose(file);
    if (ok) { Height = std::move(levels); }
    return ok;
}

double NatureMap::lakeAt(const Vec3d& unitDir) const {
    if (Lakes.empty()) { return kNoWaterM; }
    int face = 0;
    double a = 0.0, b = 0.0;
    locate(unitDir, face, a, b);
    const uint32_t n = static_cast<uint32_t>(Height[0].n), blocks = (n + 7) / 8;
    const auto step = [n](double v) { return static_cast<uint32_t>(clampd((v + 1.0) * 0.5 * n, 0.0, n - 1.0)); };
    const uint32_t i = step(a), j = step(b);
    const size_t block = (static_cast<size_t>(face) * blocks + j / 8) * blocks + i / 8;
    if (!(LakeBlocks[block / 64] >> (block % 64) & 1u)) { return kNoWaterM; }
    const uint32_t cell = (static_cast<uint32_t>(face) * n + j) * n + i;
    const auto at = std::lower_bound(Lakes.begin(), Lakes.end(), cell, [](const LakeCell& c, uint32_t v) { return c.cell < v; });
    return at != Lakes.end() && at->cell == cell ? static_cast<double>(at->levelM) : kNoWaterM;
}

double NatureMap::clearOfLakes(const Vec3d& unitDir) const {
    if (Lakes.empty()) { return 1.0; }
    int face = 0;
    double a = 0.0, b = 0.0;
    locate(unitDir, face, a, b);
    const int n = Height[0].n;
    const double x = (a + 1.0) * 0.5 * n, y = (b + 1.0) * 0.5 * n;
    const int i = static_cast<int>(clampd(x, 0.0, n - 1.0)), j = static_cast<int>(clampd(y, 0.0, n - 1.0));
    // (Mostly there is none about: the blocks of eight cells say so at once.)
    if (i > 0 && j > 0 && i + 1 < n && j + 1 < n) {
        const uint32_t blocks = (static_cast<uint32_t>(n) + 7) / 8;
        bool any = false;
        for (int v = (j - 1) / 8; v <= (j + 1) / 8; ++v) { for (int u = (i - 1) / 8; u <= (i + 1) / 8; ++u) { const size_t block = (static_cast<size_t>(face) * blocks + static_cast<size_t>(v)) * blocks + static_cast<size_t>(u); any = any || (LakeBlocks[block / 64] >> (block % 64) & 1u); } }
        if (!any) { return 1.0; }
    }
    double near = 1.0;
    for (int v = j - 1; v <= j + 1; ++v) {
        for (int u = i - 1; u <= i + 1; ++u) {
            const double dx = std::max({0.0, u - x, x - (u + 1.0)}), dy = std::max({0.0, v - y, y - (v + 1.0)}), away = dx * dx + dy * dy;
            if (away < near && lakeAt(cellDirection(n, face, u + 0.5, v + 0.5)) > kNoWaterM * 0.5) { near = away; } // (over the cube's edge the neighbour's cell answers)
        }
    }
    return smoothstep(0.0, 1.0, std::sqrt(near));
}

NatureMap::Crest NatureMap::crestAt(const Vec3d& unitDir, double reachM, double roundM) const {
    Crest none;
    if (Height.empty()) { return none; }
    int face = 0;
    double a = 0.0, b = 0.0;
    locate(unitDir, face, a, b);
    const Level& level = Height[0];
    const int n = level.n, w = n + 2 * kBorder;
    const double inside = (1.0 - std::max(std::fabs(a), std::fabs(b))) * 0.5 * n - 1.0; // (two faces do not know each other's curve)
    if (inside <= 0.0) { return none; }
    // A curve whose bend goes over smoothly from cell to cell, a little rounder than the one the height is read by.
    const double x = (a + 1.0) * 0.5 * n - 0.5, y = (b + 1.0) * 0.5 * n - 0.5;
    const int i = std::clamp(static_cast<int>(std::floor(x)), 0, n - 1), j = std::clamp(static_cast<int>(std::floor(y)), 0, n - 1);
    const auto spline = [](double t, double* v, double* d, double* dd) {
        const double s = 1.0 - t;
        v[0] = s * s * s / 6.0; v[1] = (4.0 + t * t * (3.0 * t - 6.0)) / 6.0; v[2] = (4.0 + s * s * (3.0 * s - 6.0)) / 6.0; v[3] = t * t * t / 6.0;
        d[0] = -0.5 * s * s; d[1] = t * (1.5 * t - 2.0); d[2] = -s * (1.5 * s - 2.0); d[3] = 0.5 * t * t;
        dd[0] = s; dd[1] = 3.0 * t - 2.0; dd[2] = 3.0 * s - 2.0; dd[3] = t;
    };
    double vx[4], dx[4], ddx[4], vy[4], dy[4], ddy[4];
    spline(x - i, vx, dx, ddx);
    spline(y - j, vy, dy, ddy);
    double ga = 0.0, gb = 0.0, haa = 0.0, hbb = 0.0, hab = 0.0;
    for (int q = 0; q < 4; ++q) {
        const uint16_t* row = &level.height[static_cast<size_t>((face * w + j - 1 + q + kBorder) * w + i - 1 + kBorder)];
        double line = 0.0, lean = 0.0, bend = 0.0;
        for (int k = 0; k < 4; ++k) { line += vx[k] * row[k]; lean += dx[k] * row[k]; bend += ddx[k] * row[k]; }
        ga += vy[q] * lean; gb += dy[q] * line;
        haa += vy[q] * bend; hbb += ddy[q] * line; hab += dy[q] * lean;
    }
    // From steps of the map to metres along the ground, along the face's first axis and square to it.
    Vec3d fn, fu, fv;
    faceAxes(face, fn, fu, fv);
    const double tu = std::tan(a * kQuarter), tv = std::tan(b * kQuarter), inv = RadiusM * 2.0 / n * kQuarter / std::sqrt(1.0 + tu * tu + tv * tv);
    const Vec3d ea = (fu - unitDir * dot(unitDir, fu)) * ((1.0 + tu * tu) * inv), eb = (fv - unitDir * dot(unitDir, fv)) * ((1.0 + tv * tv) * inv);
    const double la = length(ea);
    const Vec3d ex = ea * (1.0 / la), ey = normalized(eb - ex * dot(eb, ex));
    const double px = dot(eb, ex), py = dot(eb, ey), scale = (HighM - LowM) / 65535.0;
    // (A step in x is a step in a; one in y is a step in b less what of it lies along x.)
    const double ax = 1.0 / la, ay = -px / (la * py), by = 1.0 / py;
    const double gx = scale * ga * ax, gy = scale * (ga * ay + gb * by);
    const double hxx = scale * haa * ax * ax, hxy = scale * (haa * ax * ay + hab * ax * by), hyy = scale * (haa * ay * ay + 2.0 * hab * ay * by + hbb * by * by);
    // The way the ground bends down most sharply is the way across a ridge.
    const double middle = 0.5 * (hxx + hyy), apart = std::sqrt(0.25 * (hxx - hyy) * (hxx - hyy) + hxy * hxy), most = middle - apart;
    if (most >= -1.0e-6 || apart <= 1.0e-9) { return none; }
    // (A dome has no such way; it is left round.)
    // (Nor is a swell a ridge: the two slopes must differ by enough to be seen, or an edge would run where the land only just turns.)
    const double ridge = smoothstep(0.15, 0.70, 2.0 * apart / -most) * smoothstep(0.06, 0.20, -most * reachM) * saturate(inside);
    Vec3d across = std::fabs(hxx - most) > std::fabs(hyy - most) ? ex * -hxy + ey * (hxx - most) : ex * (hyy - most) + ey * -hxy;
    across = normalized(across);
    // The round top z = -c x^2 becomes the two straight slopes that touch it at reachM on either side.
    // (Rounded again over roundM: a grid cannot carry an edge finer than its cells.)
    const double c = -0.5 * most, slope = dot(ex * gx + ey * gy, across), off = std::fabs(slope) / (2.0 * c), soft = std::sqrt(off * off + roundM * roundM), left = reachM - soft;
    if (left <= 0.0 || ridge <= 0.0) { return none; }
    return {c * left * left * ridge, off, ridge, across * ((slope < 0.0 ? -1.0 : 1.0) * 2.0 * c * left * ridge)};
}

void NatureMap::ruggedAt(const Vec3d& unitDir, double wideM, double widerM, double& wide, double& wider) const {
    wide = wider = 0.0;
    if (Height.empty()) { return; }
    int face = 0;
    double a = 0.0, b = 0.0;
    locate(unitDir, face, a, b);
    for (const double metres : {wideM, widerM}) {
        double& out = metres == wideM ? wide : wider;
        const double wanted = metres > 2.0 * CellM ? std::log2(metres / (2.0 * CellM)) : 0.0;
        const double depth = std::min(wanted, static_cast<double>(Height.size() - 1)), edge = 2.0 / Height[static_cast<size_t>(static_cast<int>(depth))].n;
        if (std::max(std::fabs(a), std::fabs(b)) > 1.0 - edge) { out = at(unitDir, metres).rugged; continue; } // (where the faces pass into each other)
        const double depthOfMarks = std::max(depth, static_cast<double>(FirstMarks));
        const int first = static_cast<int>(depthOfMarks);
        const double part = depthOfMarks - first;
        double mark = 0.0;
        for (int l = first; l <= first + (part > 0.0 ? 1 : 0); ++l) {
            const double share = l == first ? 1.0 - part : part;
            const Level& level = Height[static_cast<size_t>(l)];
            const int n = level.n, w = n + 2 * kBorder;
            const double x = (a + 1.0) * 0.5 * n, y = (b + 1.0) * 0.5 * n;
            const int i = std::clamp(static_cast<int>(x), 0, n - 1), j = std::clamp(static_cast<int>(y), 0, n - 1);
            const double fx = x - i, fy = y - j;
            const double wx[3] = {0.5 * (1.0 - fx) * (1.0 - fx), 0.5 + fx * (1.0 - fx), 0.5 * fx * fx};
            const double wy[3] = {0.5 * (1.0 - fy) * (1.0 - fy), 0.5 + fy * (1.0 - fy), 0.5 * fy * fy};
            for (int q = 0; q < 3; ++q) {
                const uint8_t* row = &level.marks[static_cast<size_t>((face * w + j - 1 + q + kBorder) * w + i - 1 + kBorder) * kMarks];
                for (int c = 0; c < 3; ++c) { const double k = share * wy[q] * wx[c]; mark += k * row[c * kMarks + 6]; } // (added up in the order of at(), to the last digit)
            }
        }
        out = mark / 255.0;
    }
}

template <bool Marks> NatureSample NatureMap::read(const Vec3d& unitDir, double minWavelengthM, bool evenSeabed) const {
    NatureSample out;
    if (Height.empty()) { return out; }
    const double wanted = minWavelengthM > 2.0 * CellM ? std::log2(minWavelengthM / (2.0 * CellM)) : 0.0;
    const double depth = std::min(wanted, static_cast<double>(Height.size() - 1));
    const int first = static_cast<int>(depth);
    const double part = depth - first;
    const double span = (HighM - LowM) / 65535.0;

    double marks[kMarks] = {};
    // Along the edges of the cube two faces (three at a corner) pass into each other, or each edge would stand as a long low step.
    struct Sheet { int face; double a, b, much; };
    Sheet parts[3];
    int count = 1;
    locate(unitDir, parts[0].face, parts[0].a, parts[0].b);
    parts[0].much = 1.0;
    const double edge = 2.0 / Height[static_cast<size_t>(first)].n;
    if (std::max(std::fabs(parts[0].a), std::fabs(parts[0].b)) > 1.0 - edge) {
        count = 0;
        double all = 0.0;
        for (int f = 0; f < kFaceCount && count < 3; ++f) {
            Vec3d fn, fu, fv;
            faceAxes(f, fn, fu, fv);
            const double up = dot(unitDir, fn);
            if (up < 0.3) { continue; }
            const double u = std::atan(dot(unitDir, fu) / up) / kQuarter, v = std::atan(dot(unitDir, fv) / up) / kQuarter;
            const double much = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, std::max(std::fabs(u), std::fabs(v)));
            if (much > 0.0) { parts[count++] = {f, u, v, much}; all += much; }
        }
        for (int k = 0; k < count; ++k) { parts[k].much /= all; }
    }
    for (int leaf = 0; leaf < count; ++leaf) {
        const int face = parts[leaf].face;
        const double a = parts[leaf].a, b = parts[leaf].b, much = parts[leaf].much;
        double height = 0.0, da = 0.0, db = 0.0;
        for (int l = first; l <= first + (part > 0.0 ? 1 : 0); ++l) {
            const double share = l == first ? 1.0 - part : part;
            const Level& level = Height[static_cast<size_t>(l)];
            const int n = level.n, w = n + 2 * kBorder;
            const double x = (a + 1.0) * 0.5 * n - 0.5, y = (b + 1.0) * 0.5 * n - 0.5;
            const int i = std::clamp(static_cast<int>(std::floor(x)), -2, n), j = std::clamp(static_cast<int>(std::floor(y)), -2, n);
            double wx[4], wy[4], dx[4], dy[4];
            curve(x - i, wx, dx);
            curve(y - j, wy, dy);
            double h = 0.0, hx = 0.0, hy = 0.0;
            for (int q = 0; q < 4; ++q) {
                const uint16_t* row = &level.height[static_cast<size_t>((face * w + j - 1 + q + kBorder) * w + i - 1 + kBorder)];
                const double line = row[0] * wx[0] + row[1] * wx[1] + row[2] * wx[2] + row[3] * wx[3];
                h += wy[q] * line;
                hy += dy[q] * line;
                hx += wy[q] * (row[0] * dx[0] + row[1] * dx[1] + row[2] * dx[2] + row[3] * dx[3]);
            }
            if (const double deep = LowM + h * span; evenSeabed && deep < -1.5) {
                // (What lies deeper than the rounder curve is mostly the swing of this one.)
                const double ux = x + 0.5, uy = y + 0.5;
                const int ci = std::clamp(static_cast<int>(ux), 0, n - 1), cj = std::clamp(static_cast<int>(uy), 0, n - 1);
                const double fx = ux - ci, fy = uy - cj;
                const double bx[3] = {0.5 * (1.0 - fx) * (1.0 - fx), 0.5 + fx * (1.0 - fx), 0.5 * fx * fx}, by[3] = {0.5 * (1.0 - fy) * (1.0 - fy), 0.5 + fy * (1.0 - fy), 0.5 * fy * fy};
                double rounder = 0.0;
                for (int q = 0; q < 3; ++q) {
                    const uint16_t* row = &level.height[static_cast<size_t>((face * w + cj - 1 + q + kBorder) * w + ci - 1 + kBorder)];
                    rounder += by[q] * (row[0] * bx[0] + row[1] * bx[1] + row[2] * bx[2]);
                }
                const double floorM = std::min(LowM + rounder * span, -1.5);
                if (deep < floorM) { h = (floorM + 0.1 * (deep - floorM) - LowM) / span; hx *= 0.1; hy *= 0.1; }
            }
            height += share * h;
            da += share * hx * 0.5 * n;
            db += share * hy * 0.5 * n;
        }
        // Marks by a rounder curve, which never leaves the range of what it blends.
        const double depthOfMarks = std::max(depth, static_cast<double>(FirstMarks));
        const int firstOfMarks = static_cast<int>(depthOfMarks);
        const double partOfMarks = depthOfMarks - firstOfMarks;
        for (int l = firstOfMarks; Marks && l <= firstOfMarks + (partOfMarks > 0.0 ? 1 : 0); ++l) {
            const double share = l == firstOfMarks ? 1.0 - partOfMarks : partOfMarks;
            const Level& level = Height[static_cast<size_t>(l)];
            const int n = level.n, w = n + 2 * kBorder;
            const double x = (a + 1.0) * 0.5 * n, y = (b + 1.0) * 0.5 * n;
            const int i = std::clamp(static_cast<int>(x), 0, n - 1), j = std::clamp(static_cast<int>(y), 0, n - 1);
            const double fx = x - i, fy = y - j;
            const double wx[3] = {0.5 * (1.0 - fx) * (1.0 - fx), 0.5 + fx * (1.0 - fx), 0.5 * fx * fx};
            const double wy[3] = {0.5 * (1.0 - fy) * (1.0 - fy), 0.5 + fy * (1.0 - fy), 0.5 * fy * fy};
            for (int q = 0; q < 3; ++q) {
                const uint8_t* row = &level.marks[static_cast<size_t>((face * w + j - 1 + q + kBorder) * w + i - 1 + kBorder) * kMarks];
                for (int c = 0; c < 3; ++c) {
                    const double k = share * wy[q] * wx[c];
                    for (int m = 0; m < kMarks; ++m) { marks[m] += much * k * row[c * kMarks + m]; }
                }
            }
        }

        out.heightM += much * (LowM + height * span);
        // The slope across the face's own two axes, turned into a direction along the ground.
        Vec3d fn, fu, fv;
        faceAxes(face, fn, fu, fv);
        const double tu = std::tan(a * kQuarter), tv = std::tan(b * kQuarter);
        const double inv = 1.0 / std::sqrt(1.0 + tu * tu + tv * tv);
        const Vec3d ea = (fu - unitDir * dot(unitDir, fu)) * (kQuarter * (1.0 + tu * tu) * inv);
        const Vec3d eb = (fv - unitDir * dot(unitDir, fv)) * (kQuarter * (1.0 + tv * tv) * inv);
        const double aa = dot(ea, ea), bb = dot(eb, eb), ab = dot(ea, eb);
        const double det = std::max(1.0e-9, aa * bb - ab * ab);
        const double ga = da * span / RadiusM, gb = db * span / RadiusM;
        out.uphill = out.uphill + (ea * ((ga * bb - gb * ab) / det) + eb * ((gb * aa - ga * ab) / det)) * much;
    }
    out.flow = marks[0] / 255.0;
    const double sand = marks[1] / 255.0;
    out.sandM = sand * sand * 200.0;
    out.alluvium = marks[2] / 255.0;
    out.rain = marks[3] / 255.0;
    out.rock = marks[4] / 255.0;
    out.hard = marks[5] / 255.0;
    out.rugged = marks[6] / 255.0;
    return out;
}
NatureSample NatureMap::at(const Vec3d& unitDir, double minWavelengthM, bool evenSeabed) const { return read<true>(unitDir, minWavelengthM, evenSeabed); }
NatureSample NatureMap::formAt(const Vec3d& unitDir, double minWavelengthM) const { return read<false>(unitDir, minWavelengthM, false); }

} // namespace planet
