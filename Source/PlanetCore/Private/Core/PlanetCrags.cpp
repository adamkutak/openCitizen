#include "PlanetCrags.h"

#include "PlanetCliff.h"

#include "PlanetCubeSphere.h"
#include "PlanetNature.h"
#include "PlanetNoise.h"
#include "PlanetPreview.h"
#include "PlanetSurface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <memory>

namespace planet {
namespace {

constexpr double kSmallSquareM = 9.0, kGreatSquareM = 18.0; // each wall is looked for in squares of this size
constexpr double kGreatWallM = 18.0;
constexpr double kSmallStepM = 1.5, kGreatStepM = 3.0; // along the line up the wall
constexpr int kReach = 22;          // steps to either side
constexpr double kLeastWallM = 4.0; // lower ones are banks
constexpr double kDeg = kPi / 180.0;

double lot(uint64_t& state) {
    state = mix64(state);
    return hashToUnit(state);
}

} // namespace

const std::vector<CragForm>& cragForms(bool desert) {
    static const std::vector<CragForm> kNordic = {
        {18.8, 5.47, 3.99, true, 3.45, 27.0}, {15.6, 5.33, 5.88, true, 5.20, 36.0}, {13.3, 5.44, 3.74, true, 3.45, 19.0},
        {2.98, 1.62, 1.0, false}, {5.00, 1.82, 1.2, false}, {2.92, 2.44, 1.0, false}};
    static const std::vector<CragForm> kDesert = {
        {27.9, 5.94, 3.55, true}, {22.1, 3.77, 5.46, true}, {14.8, 4.75, 3.90, true}, {23.7, 5.06, 4.62, true}, {24.2, 8.34, 8.89, true}, {20.5, 4.24, 4.97, true},
        {1.45, 0.64, 0.4, false}, {1.28, 0.54, 0.4, false}};
    return desert ? kDesert : kNordic;
}

namespace {

// The open border of each northern slab, 24 points along it: aside, up and out from the scan's origin. It is cut straight, so it has to lie in the rock.
struct RimPoint { double aside, up, out; };
constexpr RimPoint kNordicRim[3][24] = {
    {{-9.30, 2.17, -0.13}, {-8.24, 3.67, -0.14}, {-6.12, 4.21, -0.14}, {-4.06, 4.54, -0.14}, {-2.02, 4.92, -0.14}, {0.13, 5.25, -0.14}, {2.35, 5.21, -0.14}, {4.56, 5.04, -0.13}, {6.78, 5.10, -0.12}, {8.25, 3.84, -0.13}, {9.02, 1.86, -0.11}, {9.09, -0.05, 0.04}, {9.14, -0.05, 2.24}, {7.71, -0.05, 3.66}, {5.62, -0.05, 3.12}, {3.76, -0.05, 2.69}, {1.91, -0.05, 2.83}, {-0.14, -0.04, 3.16}, {-1.85, -0.05, 3.26}, {-3.74, -0.05, 2.81}, {-5.46, -0.05, 3.42}, {-7.56, -0.05, 3.92}, {-8.79, -0.05, 2.20}, {-8.95, -0.05, 0.04}},
    {{-6.96, 0.04, -2.19}, {-7.60, -0.02, -0.33}, {-8.51, -0.02, 1.47}, {-7.33, -0.02, 3.20}, {-5.66, -0.02, 4.29}, {-3.67, -0.02, 4.87}, {-1.74, -0.02, 5.30}, {0.23, -0.02, 5.82}, {2.00, -0.02, 4.77}, {3.84, -0.02, 3.90}, {5.47, -0.02, 2.77}, {6.96, -0.02, 1.43}, {6.60, -0.02, -0.56}, {5.55, 0.09, -2.20}, {5.79, 2.13, -2.22}, {5.50, 4.15, -2.21}, {4.34, 5.04, -1.57}, {2.49, 4.94, -0.59}, {0.48, 5.00, -0.08}, {-1.60, 5.08, -0.18}, {-3.59, 5.03, -0.88}, {-5.55, 5.04, -1.67}, {-6.78, 4.19, -2.20}, {-6.99, 2.17, -2.23}},
    {{6.56, -0.09, 2.61}, {5.36, -0.09, 3.48}, {4.00, -0.09, 2.71}, {2.75, -0.09, 3.14}, {1.12, -0.09, 2.87}, {-0.46, -0.09, 3.33}, {-2.12, -0.09, 3.32}, {-3.62, -0.09, 3.50}, {-5.19, -0.09, 3.39}, {-6.26, -0.09, 2.36}, {-6.21, -0.09, 0.75}, {-6.25, 0.71, -0.12}, {-6.48, 2.31, -0.12}, {-5.07, 3.14, -0.12}, {-3.43, 3.41, -0.12}, {-1.80, 3.66, -0.12}, {-0.16, 3.75, -0.12}, {1.43, 4.13, -0.12}, {3.05, 4.55, -0.12}, {4.69, 4.85, -0.12}, {5.55, 3.77, -0.12}, {5.97, 2.22, -0.12}, {6.50, 0.68, -0.12}, {6.58, -0.09, 0.77}}};

// Does this place lie inside one of the other slabs? (As a block with a round back, a little smaller than the scan.)
bool insideSlab(const Vec3d& at, const CragPiece* const* others, size_t count, const CragPiece* self) {
    for (size_t i = 0; i < count; ++i) {
        const CragPiece& q = *others[i]; if (&q == self) { continue; }
        const Vec3d to = at - q.position; const double size = 1.0 / q.scale, high = dot(to, q.up) * size, wide = dot(to, cross(q.up, q.out)) * size, out = dot(to, q.out) * size;
        const CragForm& f = cragForms(false)[static_cast<size_t>(q.form)];
        const double a = wide / (0.44 * f.widthM), b = high / (0.92 * f.heightM); if (b < 0.02 || b > 1.0 || a * a > 1.0) { continue; }
        if (out < 0.80 * f.frontM * std::sqrt((1.0 - a * a) * (1.0 - b * b * b))) { return true; }
    }
    return false;
}

// How far the slab has to go back into the wall until nothing of its border stands more than `slack` clear of the ground and of the slabs about it; more
// than `most`: further than that.
double borderFree(const TerrainModel& terrain, const CragPiece& p, double most, double slack, const CragPiece* const* others, size_t count, const CragPiece* self, size_t& hard, bool frontOnly = false) {
    const double r = terrain.radiusM(); const Vec3d side = cross(p.up, p.out); double back = 0.0; const double step = 0.2;
    // (hard: the point that asked for most the last time comes first, so that a turn that is no better is known at once.)
    const size_t from = hard;
    for (size_t k = 0; k < 24; ++k) {
        const size_t point = (from + k) % 24; const RimPoint& q = kNordicRim[p.form][point];
        if (frontOnly && q.out < 0.5) { continue; } // (what lies at the back was asked for when the slab was laid)
        const Vec3d at = p.position + (side * q.aside + p.up * q.up + p.out * q.out) * p.scale;
        while (back <= most) {
            const Vec3d here = at - p.out * (back + slack); const double high = length(here), over = high - r - terrain.heightAt(here * (1.0 / high), 1.0);
            if (over < 0.0 || insideSlab(at - p.out * back, others, count, self)) { break; }
            back += std::max(step, over * 0.12); hard = point; // (no wall here is steeper than eight to one over a stretch that long)
        }
        if (back > most) { break; }
    }
    return back;
}

// Where the wall bends, an end of a slab's cut border stands clear of the rock: a thin plate with a straight edge. Such a slab is turned to the wall and
// sunk until nothing of the border shows. Where the wall bends more than a slab that wide can follow, four smaller ones take its place, each set into its
// own piece of wall. All others stay as they were.
void seatSlabs(const TerrainModel& terrain, std::vector<CragPiece>& pieces, size_t first) {
    constexpr double kSlack = 0.30; const double r = terrain.radiusM();
    std::vector<CragPiece> was(pieces.begin() + static_cast<std::ptrdiff_t>(first), pieces.end()), now; now.reserve(was.size());
    struct Ask { CragPiece piece; int depth; };
    for (const CragPiece& whole : was) {
        if (whole.form >= 3) { now.push_back(whole); continue; }
        std::vector<const CragPiece*> near;
        for (const CragPiece& q : was) { if (q.form < 3 && length(q.position - whole.position) < 10.0 * (q.scale + whole.scale)) { near.push_back(&q); } }
        size_t hard = 0;
        if (borderFree(terrain, whole, 0.0, kSlack, near.data(), near.size(), &whole, hard, true) <= 0.0) { now.push_back(whole); continue; }
        std::vector<Ask> open{{whole, 0}}; std::deque<CragPiece> set; // (what is set already covers the border of what comes after it: from the foot up)
        while (!open.empty()) {
            const Ask ask = open.back(); open.pop_back();
            const CragPiece& p = ask.piece; const CragForm& f = cragForms(false)[static_cast<size_t>(p.form)];
            const double sink = (ask.depth ? 0.70 : 0.38) * f.frontM * p.scale; const Vec3d side = cross(p.up, p.out);
            CragPiece best = p; double need = borderFree(terrain, p, sink, kSlack, near.data(), near.size(), &whole, hard);
            // (Turned to the wall, and tipped with it: by itself a slab tucks its foot in as far as the wall leans on its middle line. With fewer trials the great
            // ones find no seat and the wall loses its rock.)
            for (const double tip : {0.0, 0.16, -0.14, 0.34}) {
                for (const double yaw : {0.0, 0.14, -0.14, 0.30, -0.30, 0.50, -0.50}) {
                    if (need <= 0.0) { break; }
                    CragPiece q = p; const Vec3d ahead = normalized(p.out * std::cos(yaw) + side * std::sin(yaw));
                    q.out = normalized(ahead * std::cos(tip) - p.up * std::sin(tip)); q.up = normalized(p.up * std::cos(tip) + ahead * std::sin(tip));
                    const double asks = borderFree(terrain, q, std::min(need, sink), kSlack, near.data(), near.size(), &whole, hard);
                    if (asks < need - 0.05) { need = asks; best = q; }
                }
            }
            if (need <= sink) { best.position = best.position - best.out * need; now.push_back(best); if (ask.depth) { set.push_back(best); near.push_back(&set.back()); } continue; }
            if (ask.depth >= 3 || p.scale < 0.22) { continue; }
            for (int k = 3; k >= 0; --k) {
                CragPiece q = p; q.form = (p.form + 1 + k % 2) % 3; const CragForm& g = cragForms(false)[static_cast<size_t>(q.form)];
                q.scale = 0.66 * p.scale * f.heightM / g.heightM;
                const double tip = (g.leanDeg - f.leanDeg) * kDeg; q.up = normalized(p.up * std::cos(tip) + p.out * std::sin(tip)); q.out = normalized(p.out * std::cos(tip) - p.up * std::sin(tip));
                // (Out to where the slab's front was, and from there back to the wall as it is at that place.)
                Vec3d at = p.position + (side * ((k % 2 ? 0.25 : -0.25) * f.widthM) + p.up * ((k < 2 ? 0.02 : 0.44) * f.heightM) + p.out * (0.5 * f.frontM)) * p.scale;
                const double most = 1.6 * f.frontM * p.scale; double back = 0.0;
                for (; back < most; back += 0.4) { const Vec3d here = at - p.out * back + q.up * (0.45 * g.heightM * q.scale); const double high = length(here); if (terrain.heightAt(here * (1.0 / high), 1.0) > high - r) { break; } }
                if (back >= most) { continue; }
                q.position = at - p.out * (back - 0.2 * g.frontM * q.scale); open.push_back({q, ask.depth + 1});
            }
        }
    }
    pieces.resize(first); pieces.insert(pieces.end(), now.begin(), now.end());
}

// How far the open upper rim of each desert slab lies behind its origin.
constexpr double kDesertRimM[6] = {2.0, 1.5, 1.5, 1.3, 0.15, 0.75};

// The layered rock of a desert: hard beds that stand out in long courses at one height, round every corner of the wall, and soft
// ones between them, worn back and bare. bottomM and topM: the hard part of bed j here; false where that bed is soft all through.
constexpr double kDesertBedM = 14.0;
bool hardBed(const Vec3d& p, int j, uint32_t seed, double& bottomM, double& topM) {
    uint64_t lots = mix64(static_cast<uint64_t>(static_cast<int64_t>(j)) * 0x9E3779B97F4A7C15ull ^ seed);
    const double first = lot(lots), share = lot(lots), often = lot(lots);
    if (gradientNoise3(p * (1.0 / 1500.0) + Vec3d(j * 3.7, j * 1.9, 0.0), seed + 11u) > 0.02 + 0.55 * often) { return false; }
    const double sway = 5.0 * gradientNoise3(p * (1.0 / 2600.0), seed + 12u) + 1.2 * gradientNoise3(p * (1.0 / 420.0), seed + 13u);
    // From four metres to seventeen, most of them thin; and each swells and thins along the wall, so that two run together here and
    // there and part again.
    const double swell = 1.0 + 0.9 * gradientNoise3(p * (1.0 / 260.0) + Vec3d(j * 5.3, 0.0, j * 2.3), seed + 14u);
    bottomM = kDesertBedM * (j + 1.1 * first) + sway;
    topM = bottomM + (4.2 + 13.0 * share * share) * clampd(swell, 0.55, 1.5);
    return true;
}
// Whole lengths of a bed have come down: nothing of it is left there but what lies below.
bool goneBed(const Vec3d& p, int j, uint32_t seed) {
    return gradientNoise3(p * (1.0 / 95.0) + Vec3d(j * 7.1, j * 2.9, 0.0), seed + 16u) + 0.4 * gradientNoise3(p * (1.0 / 27.0), seed + 17u) > 0.30;
}

// The carved wall over one node, worked out once: its height and how far its rock stands out, on a grid filled only where it is asked for.
// (Every slab looks at the rock for metres around itself and every stone at the foot below it; without this the same rock is reckoned many times.)
class WallGrid {
public:
    WallGrid(const TerrainModel& land, const NodeId& node, int squares, bool stones) : terrain(land), style(cliffStyleOf(land.params())), seed(cliffSeed(land.params())), r(land.radiusM()), face(node.face), n(squares) {
        const NodeBounds box = nodeBounds(node); u0 = box.u0; v0 = box.v0; cell = box.size / n;
        const Vec3d mid = dirAt(0.5 * n, 0.5 * n), a = (dirAt(0.5 * n + 0.5, 0.5 * n) - dirAt(0.5 * n - 0.5, 0.5 * n)) * r, b = (dirAt(0.5 * n, 0.5 * n + 0.5) - dirAt(0.5 * n, 0.5 * n - 0.5)) * r;
        acrossU = cross(b, mid); acrossU = acrossU * (1.0 / dot(acrossU, a)); acrossV = cross(mid, a); acrossV = acrossV * (1.0 / dot(acrossV, b)); // (the squares are not quite square: these turn metres into squares)
        fineWide = (n + 2 * kRim) * kPart + 1; broadWide = n + 2 * kRim + 1;
        const size_t fine = static_cast<size_t>(fineWide) * static_cast<size_t>(fineWide), broad = static_cast<size_t>(broadWide) * static_cast<size_t>(broadWide);
        high.assign(fine, kUnknown); if (!stones) { lie.assign(fine, kUnknown); out.assign(fine, 0.0f); } low.assign(broad, kUnknown); free.assign(broad, kUnknown);
    }
    Vec3d dirAt(double u, double v) const { return faceUvToDirection(face, u0 + cell * u, v0 + cell * v); }
    double squaresU(const Vec3d& metres) const { return dot(metres, acrossU); }
    double squaresV(const Vec3d& metres) const { return dot(metres, acrossV); }
    // What cliffSpotAt says, from the grid.
    bool spotAt(double u, double v, CliffSpot& spot) {
        spot = CliffSpot(); const double e = 1.0 / kPart, hu = (heightAt(u + e, v) - heightAt(u - e, v)) * 0.5 * kPart, hv = (heightAt(u, v + e) - heightAt(u, v - e)) * 0.5 * kPart, h = heightAt(u, v);
        const Vec3d rising = acrossU * hu + acrossV * hv; spot.slope = length(rising); spot.share = smoothstep(style.from, style.full, spot.slope); if (spot.share <= 0.0) { return false; }
        spot.share *= freeAt(u, v); if (spot.share <= 0.0) { return false; }
        spot.footM = footAt(u, v); spot.outward = rising * (-1.0 / spot.slope);
        CliffAsk ask; ask.place = dirAt(u, v) * (r + h); ask.outward = spot.outward; ask.heightM = h; ask.slope = spot.slope; ask.footM = spot.footM; ask.acrossM = 0.2; ask.alongM = 0.2; ask.lie = cliffLie(ask.place, h, style, seed);
        spot.touch = cliffTouch(ask, style, seed); spot.position = ask.place + spot.outward * (spot.share * spot.touch.outM); return true;
    }
    // The rock at a place: where it lies in the stack of beds, and how far it stands out from the plain land.
    void rockAt(double u, double v, double& level, double& stands) {
        const double x = (u + kRim) * kPart, y = (v + kRim) * kPart; const int i = clampInt(static_cast<int>(std::floor(x)), 1, fineWide - 3), j = clampInt(static_cast<int>(std::floor(y)), 1, fineWide - 3); const double fx = x - i, fy = y - j;
        const size_t a = rock(i, j), b = rock(i + 1, j), c = rock(i, j + 1), d = rock(i + 1, j + 1); const auto between = [&](const std::vector<float>& of) { return lerpd(lerpd(static_cast<double>(of[a]), static_cast<double>(of[b]), fx), lerpd(static_cast<double>(of[c]), static_cast<double>(of[d]), fx), fy); };
        level = between(lie); stands = between(out);
    }
    double heightAt(double u, double v) {
        const double x = (u + kRim) * kPart, y = (v + kRim) * kPart; const int i = clampInt(static_cast<int>(std::floor(x)), 0, fineWide - 2), j = clampInt(static_cast<int>(std::floor(y)), 0, fineWide - 2); const double fx = x - i, fy = y - j;
        return lerpd(lerpd(height(i, j), height(i + 1, j), fx), lerpd(height(i, j + 1), height(i + 1, j + 1), fx), fy);
    }

private:
    static constexpr int kPart = 4, kRim = 5; static constexpr float kUnknown = -1.0e9f; // (a point every two metres and a quarter, and five squares around the node)
    const TerrainModel& terrain; const CliffStyle style; const uint32_t seed; const double r; const int face, n;
    double u0 = 0.0, v0 = 0.0, cell = 0.0; Vec3d acrossU, acrossV; int fineWide = 0, broadWide = 0; std::vector<float> high, lie, out, low, free;
    static int clampInt(int x, int from, int to) { return std::max(from, std::min(x, to)); }
    Vec3d fineDir(int i, int j) const { return dirAt(static_cast<double>(i) / kPart - kRim, static_cast<double>(j) / kPart - kRim); }
    double height(int i, int j) { float& h = high[static_cast<size_t>(j) * static_cast<size_t>(fineWide) + static_cast<size_t>(i)]; if (h == kUnknown) { h = static_cast<float>(terrain.heightAt(fineDir(i, j), 1.2)); } return static_cast<double>(h); }
    double broadAt(double u, double v) {
        const double x = u + kRim, y = v + kRim; const int i = clampInt(static_cast<int>(std::floor(x)), 0, broadWide - 2), j = clampInt(static_cast<int>(std::floor(y)), 0, broadWide - 2); const double fx = clampd(x - i, 0.0, 1.0), fy = clampd(y - j, 0.0, 1.0);
        const auto h = [&](int a, int b) { float& known = low[static_cast<size_t>(b) * static_cast<size_t>(broadWide) + static_cast<size_t>(a)]; if (known == kUnknown) { known = static_cast<float>(terrain.heightAt(dirAt(a - kRim, b - kRim), 8.0)); } return static_cast<double>(known); };
        return lerpd(lerpd(h(i, j), h(i + 1, j), fx), lerpd(h(i, j + 1), h(i + 1, j + 1), fx), fy);
    }
    double footAt(double u, double v) {
        const double here = broadAt(u, v); double least = here; const double wide = 32.0 * length(acrossU), tall = 32.0 * length(acrossV);
        for (int k = 0; k < 6; ++k) { const double a = k * kPi / 3.0; least = std::min(least, broadAt(u + wide * std::cos(a), v + tall * std::sin(a))); }
        return here - least;
    }
    double freeAt(double u, double v) { // (open country, and not under deep sand: from square to square)
        const int i = clampInt(static_cast<int>(std::floor(u + kRim)), 0, broadWide - 1), j = clampInt(static_cast<int>(std::floor(v + kRim)), 0, broadWide - 1); float& known = free[static_cast<size_t>(j) * static_cast<size_t>(broadWide) + static_cast<size_t>(i)];
        if (known == kUnknown) { const Vec3d up = dirAt(i - kRim + 0.5, j - kRim + 0.5); const double wild = terrain.wildAt(up); known = static_cast<float>(wild <= 0.0 ? 0.0 : wild * (1.0 - smoothstep(4.0, 14.0, terrain.natureAt(up, 0.0).sandM))); }
        return static_cast<double>(known);
    }
    size_t rock(int i, int j) {
        const size_t at = static_cast<size_t>(j) * static_cast<size_t>(fineWide) + static_cast<size_t>(i); if (lie[at] != kUnknown) { return at; }
        const double h = height(i, j), hu = (height(i + 1, j) - height(i - 1, j)) * 0.5 * kPart, hv = (height(i, j + 1) - height(i, j - 1)) * 0.5 * kPart, u = static_cast<double>(i) / kPart - kRim, v = static_cast<double>(j) / kPart - kRim;
        const Vec3d rising = acrossU * hu + acrossV * hv; const double slope = length(rising); CliffAsk ask; ask.place = dirAt(u, v) * (r + h); ask.heightM = h; ask.slope = slope; ask.lie = cliffLie(ask.place, h, style, seed); lie[at] = static_cast<float>(ask.lie);
        const double share = smoothstep(style.from, style.full, slope) * freeAt(u, v);
        if (share > 0.0) { ask.outward = rising * (-1.0 / slope); ask.footM = footAt(u, v); ask.acrossM = 0.4; ask.alongM = 0.4; out[at] = static_cast<float>(share * cliffTouch(ask, style, seed).outM); }
        return at;
    }
};

// A wall that carries its own beds (PlanetCliff.h) is right from afar; from ten metres it is a mesh, and rock is finer than any mesh. So
// scanned slabs lie in it, each in one hard bed of that very wall and as thick as the bed, sunk into the rock as it stands there until
// their open backs are inside. Between them the wall itself shows: nowhere is there a row of slabs on a bare slope.
void setIntoWall(const TerrainModel& terrain, WallGrid& wall, double midU, double midV, const Vec3d& middle, const Vec3d& uphill, double squareM, uint64_t lots, int slabs, bool great, std::vector<CragPiece>& pieces) {
    constexpr int kUp = 9, kLines = 5; constexpr double kStep = 1.5; // (what is known of the rock: five lines up the wall, a point every step)
    CliffSpot spot; if (!wall.spotAt(midU, midV, spot) || spot.share < 0.12) { return; }
    // (A flank at the foot of the wall is a stair of thin beds: there a slab may be knee-high, and lies in most of them.)
    const double flank = 1.0 - smoothstep(1.15, 1.55, spot.slope); if (spot.share < 0.35 && flank < 0.5) { return; }
    const double r = terrain.radiusM(); const CliffStyle style = cliffStyleOf(terrain.params()); const uint32_t seed = cliffSeed(terrain.params());
    const Vec3d beside = cross(middle, uphill); const std::vector<CragForm>& forms = cragForms(true);
    const auto dirAt = [&](double t, double across) { return normalized(middle + (uphill * t + beside * across) * (1.0 / r)); };
    const double here = wall.heightAt(midU, midV), lie = cliffLie(middle * (r + here), here, style, seed), reach = 0.5 * squareM * spot.slope, upU = wall.squaresU(uphill), upV = wall.squaresV(uphill), asideU = wall.squaresU(beside), asideV = wall.squaresV(beside);
    // (The steps of the flank are a finer division of their own, through hard beds and soft: so are its slabs.)
    constexpr double kStairM = 1.45; const bool stair = flank > 0.5; const double first1 = stair ? std::floor((lie - reach) / kStairM) * kStairM : lie - reach;
    for (double z = first1; z < lie + reach; ) {
        CliffBed bed = cliffBedAt(z + 1e-6, style, seed);
        if (stair) { const double k = std::round(z / kStairM); bed.lo = k * kStairM; bed.id = mix64(static_cast<uint64_t>(static_cast<int64_t>(k)) + 977u); bed.hi = bed.lo + lerpd(0.75, 1.35, static_cast<double>(bed.id >> 40 & 1023u) / 1023.0); bed.hard = 1.0; bed.massive = 0.0; z = bed.lo + kStairM; }
        const double thick = bed.hi - bed.lo; if (!stair) { z = std::max(bed.hi, z + 0.05); }
        if (bed.hard < 0.5 || (!stair && thick < 1.3)) { continue; }
        // Thin beds are one slab high. Massive rock is smooth by its nature: only its lowest and its highest part have split into layers.
        const double each = bed.massive > 0.5 ? std::min(thick, 5.6) : thick / std::max(1.0, std::round(thick / 6.0)); const int rows = std::max(1, static_cast<int>(std::lround(thick / each)));
        for (int row = 0; row < rows; ++row) {
            if (bed.massive > 0.5 && row > 0 && row < rows - 1) { continue; }
            if ((each >= 4.4) != great) { continue; }
            const double base = bed.massive > 0.5 && row ? bed.hi - each : bed.lo + row * each, anchor = base + 0.5 * each;
            if (std::fabs(anchor - lie) > reach) { continue; } // (a neighbour's)
            uint64_t mine = mix64(lots ^ bed.id ^ static_cast<uint64_t>(row)); const double chance = lot(mine), slip = (lot(mine) - 0.5) * squareM, sort = lot(mine), more = lot(mine), turn = (lot(mine) - 0.5) * 0.16;
            const Vec3d p = middle * r; const uint32_t own = seed + 501u + static_cast<uint32_t>(bed.id & 63u);
            // Along its bed the split rock comes and goes in stretches.
            const double split = 0.5 + 1.1 * gradientNoise3(p * (1.0 / 70.0), own) + 0.7 * gradientNoise3(p * (1.0 / 23.0), own + 64u), covered = smoothstep(bed.massive > 0.5 ? 0.50 : 0.08, bed.massive > 0.5 ? 0.66 : 0.26, split + (stair ? 0.22 : 0.0));
            const int form = std::min(static_cast<int>(sort * slabs), slabs - 1); const CragForm& f = forms[static_cast<size_t>(form)];
            double scale = 1.16 * each / f.heightM * lerpd(0.96, 1.12, more);
            if (chance > covered * 2.1 * squareM / (0.8 * f.widthM * scale)) { continue; }
            // How far out the rock stands at every height, line by line.
            double level[kLines][2 * kUp + 1], out[kLines][2 * kUp + 1], half = 0.40 * f.widthM * scale; const double first = (anchor - lie) / std::max(spot.slope, 0.5);
            const int rise = std::clamp(static_cast<int>(std::ceil((0.75 * each / std::max(spot.slope, 0.6) + 8.0) / kStep)), 6, kUp);
            const auto known = [&](int s) {
                const double across = slip + (s - 2) * 0.5 * half;
                for (int k = 0; k <= 2 * rise; ++k) { const double t = first + (k - rise) * kStep; double stands = 0.0; wall.rockAt(midU + upU * t + asideU * across, midV + upV * t + asideV * across, level[s][k], stands); out[s][k] = stands - t; }
            };
            for (int s = 0; s < kLines; ++s) { known(s); }
            // (Where the rock is folded over itself the one farther in counts for what has to be buried, the one farther out for what has to show.)
            const auto outAt = [&](int s, double z1, bool inmost) {
                double best = inmost ? 1e9 : -1e9; bool any = false;
                for (int k = 0; k < 2 * rise; ++k) { const double a = level[s][k], b = level[s][k + 1]; if ((a < z1) == (b < z1)) { continue; } const double q = lerpd(out[s][k], out[s][k + 1], (z1 - a) / (b - a)); best = inmost ? std::min(best, q) : std::max(best, q); any = true; }
                return any ? best : inmost ? -1e9 : 1e9; };
            for (int fit = 0; fit < 3; ++fit, scale *= 0.8) {
                const double high = f.heightM * scale, rim = kDesertRimM[form] * scale, front = f.frontM * scale; const double low = base - 0.10 * high; double inmost = 1e9, shows = 0.0; int many = 0;
                for (int s = 0; s < kLines; ++s) { for (const double part : {0.06, 0.35, 0.65, 0.90}) { const double skew = std::tan(turn) * (s - 2) * 0.5 * half; inmost = std::min(inmost, outAt(s, low + part * high, true) - skew); } }
                if (inmost < -0.5e9) { break; } // (the wall ends before the slab does)
                // Its open rim a foot deep in the rock at the place where that stands farthest back; and it juts out over what is below it by no more than
                // a third of its own depth, or one looks up at the flat underside of a shelf.
                double under = 0.0; for (int s = 0; s < kLines; ++s) { const double o = outAt(s, low - 0.3, false); under += (std::fabs(o) < 0.5e9 ? o : inmost) / kLines; }
                const double at = std::min(inmost + rim - 0.35, under + 0.34 * (front + rim) - front);
                for (int s = 0; s < kLines; ++s) { for (const double part : {0.35, 0.65}) { shows += at + 0.75 * front > outAt(s, low + part * high, false) + 0.25; ++many; } }
                if (shows < lerpd(0.55, 0.20, flank) * many) { continue; } // (it would lie inside the rock)
                CragPiece q; q.form = form; q.scale = scale; q.up = dirAt(-at, slip); q.out = uphill * -std::cos(turn) + beside * std::sin(turn); q.out = normalized(q.out - q.up * dot(q.out, q.up));
                // (From a height in the stack of beds back to metres over the sea.)
                double metres = here + low - lie; for (int k = 0; k < 2; ++k) { metres += low - cliffLie(q.up * (r + metres), metres, style, seed); }
                q.position = q.up * (r + metres); pieces.push_back(q); break;
            }
        }
    }
}

} // namespace

void scatterCrags(const TerrainModel& terrain, const NodeId& node, std::vector<CragPiece>& pieces, bool great) {
    if (!terrain.nature()) { return; }
    const bool desert = terrain.params().terrainKind == EPlanetTerrainKind::Desert;
    const size_t first = pieces.size();
    const double kSquareM = great && !desert ? kGreatSquareM : kSmallSquareM, kStepM = great ? kGreatStepM : kSmallStepM;
    const double r = terrain.radiusM();
    const std::vector<CragForm>& forms = cragForms(desert);
    int slabs = 0;
    while (slabs < static_cast<int>(forms.size()) && forms[static_cast<size_t>(slabs)].slab) { ++slabs; }
    const int blocks = static_cast<int>(forms.size()) - slabs;

    const NodeBounds box = nodeBounds(node);
    const int n = std::max(1, static_cast<int>(std::lround(nodeEdgeLengthM(node, r) / kSquareM)));
    const double cell = box.size / n;
    const auto at = [&](double u, double v) { return faceUvToDirection(node.face, box.u0 + cell * u, box.v0 + cell * v); };
    std::vector<double> corner(static_cast<size_t>((n + 1) * (n + 1)));
    for (int j = 0; j <= n; ++j) { for (int i = 0; i <= n; ++i) { corner[static_cast<size_t>(j * (n + 1) + i)] = terrain.heightAt(at(i, j), 4.0); } }

    const bool carved = terrain.nature()->rockWalls > 0.0; std::unique_ptr<WallGrid> grid; // (made when the first square needs it: most nodes hold no wall)
    const auto carvedWall = [&]() -> WallGrid& { if (!grid) { grid = std::make_unique<WallGrid>(terrain, node, n, !desert); } return *grid; };
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const double* a = &corner[static_cast<size_t>(j * (n + 1) + i)];
            const double* b = a + n + 1;
            const double du = 0.5 * (a[1] + b[1] - a[0] - b[0]), dv = 0.5 * (b[0] + b[1] - a[0] - a[1]);
            const double lean2 = (du * du + dv * dv) / (kSquareM * kSquareM);
            // Scree: single stones on the gravel that lies against the wall and in its gullies, many small ones and few great, the greatest
            // at the foot, all of them sunk in a little.
            if (carved && !great && lean2 > 0.25 && blocks > 0) {
                uint64_t lots = mix64(packNodeId(node) ^ (static_cast<uint64_t>(j * 4096 + i) * 0x9E3779B97F4A7C15ull) ^ (terrain.params().seed + 0x5C4EEull));
                CliffSpot about; const bool bareWall = carvedWall().spotAt(i + 0.5, j + 0.5, about) && about.footM > 36.0 && about.slope > 1.2; // (nothing comes to rest up there)
                for (int k = 0; k < (bareWall ? 0 : 14); ++k) {
                    const double u = i + lot(lots), v = j + lot(lots), size = lot(lots), yaw = lot(lots) * 2.0 * kPi, kind = lot(lots), keep = lot(lots), tip = (lot(lots) - 0.5) * 0.5;
                    CliffSpot spot; if (!carvedWall().spotAt(u, v, spot)) { continue; }
                    // (On the treads of a gentle flank broken rock lies about in patches; on a wall it falls on.)
                    const Vec3d q = spot.position; const double tread = (1.0 - smoothstep(0.95, 1.35, spot.slope)) * smoothstep(-0.14, 0.18, gradientNoise3(q * (1.0 / 11.0), 0x57A1Bu) + 0.6 * gradientNoise3(q * (1.0 / 3.6), 0x57A1Cu));
                    if (std::max(spot.touch.rubble, 0.95 * tread) < 0.30 + 0.65 * keep) { continue; }
                    CragPiece p; p.form = slabs + std::min(static_cast<int>(kind * blocks), blocks - 1); const CragForm& f = forms[static_cast<size_t>(p.form)];
                    const double wide = std::min(0.34 / std::pow(std::max(size, 0.004), 0.52), 3.4) * lerpd(1.35, 0.75, smoothstep(2.0, 22.0, spot.footM));
                    p.scale = wide / f.widthM; const Vec3d up = normalized(spot.position), side = cross(up, spot.outward); const double rest = std::atan(std::min(spot.slope, 0.9)) * 0.7 + tip; // (it lies along the slope)
                    p.up = normalized(up * std::cos(rest) + spot.outward * std::sin(rest)); p.out = spot.outward * std::cos(yaw) + side * std::sin(yaw); p.out = normalized(p.out - p.up * dot(p.out, p.up));
                    p.position = spot.position - p.up * (std::min(lerpd(0.18, 0.42, lot(lots)) * f.heightM + 0.12 * f.widthM * spot.slope, 0.55 * f.heightM) * p.scale); pieces.push_back(p);
                }
            }
            if (lean2 < 1.0 / 9.0) { continue; }
            const Vec3d middle = at(i + 0.5, j + 0.5);
            // (A slip face is steep enough for a wall and has no rock in it; nor has a heap of cinders.)
            if (desert) { const Landform form = terrain.landformAt(middle, 4.0); if (form.cone > 0.25 || terrain.natureAt(middle, 0.0).sandM * (1.0 - form.aside) > 4.0) { continue; } }
            Vec3d uphill = (at(i + 1.0, j + 0.5) - at(i, j + 0.5)) * du + (at(i + 0.5, j + 1.0) - at(i + 0.5, j)) * dv;
            uphill = normalized(uphill - middle * dot(uphill, middle));
            if (desert && carved) {
                setIntoWall(terrain, carvedWall(), i + 0.5, j + 0.5, middle, uphill, kSquareM, mix64(packNodeId(node) ^ (static_cast<uint64_t>(j * 4096 + i) * 0x9E3779B97F4A7C15ull) ^ (terrain.params().seed + 0x5E7ull)), slabs, great, pieces);
            }
            const auto along = [&](double t) { return normalized(middle + uphill * (t / r)); };
            // (Asked for only as far as the wall goes: most steep squares hold none.)
            double heights[2 * kReach + 1];
            bool known[2 * kReach + 1] = {};
            const auto h = [&](int k) {
                const int s = k + kReach;
                if (!known[s]) { heights[s] = terrain.heightAt(along(k * kStepM), 2.0 * kStepM); known[s] = true; }
                return heights[s];
            };
            // The steepest place in this square, and from there down to the foot and up to the lip.
            int steepest = 0;
            double most = 0.0;
            for (int k = -4; k < 4; ++k) {
                const double rise = h(k + 1) - h(k);
                if (rise > most) { most = rise; steepest = k; }
            }
            if (most < 1.15 * kStepM) { continue; }
            int foot = steepest, lip = steepest + 1;
            const auto wall = [&](int k) { return h(k + 1) - h(k) > 0.90 * kStepM; };
            while (foot > -kReach && (wall(foot - 1) || (foot > 1 - kReach && wall(foot - 2)))) { --foot; }
            while (lip < kReach && (wall(lip) || (lip < kReach - 1 && wall(lip + 1)))) { ++lip; }
            const double low = h(foot), tall = h(lip) - low;
            if (tall < (great ? kGreatWallM : kLeastWallM) || tall < 1.28 * (lip - foot) * kStepM) { continue; } // (52 degrees from foot to lip: a mountainside is no wall)
            // It belongs to the square that holds its middle; the others that saw it leave it alone.
            const double half = 0.5 * (foot + lip) * kStepM;
            const Vec3d here = along(half);
            const FaceUv place = directionToFaceUv(here);
            if (place.face != node.face || std::floor((place.u - box.u0) / cell) != i || std::floor((place.v - box.v0) / cell) != j) { continue; }
            if (terrain.wildAt(here) < 1.0) { continue; }

            uint64_t lots = mix64(packNodeId(node) ^ (static_cast<uint64_t>(j * 4096 + i) * 0x9E3779B97F4A7C15ull) ^ terrain.params().seed);
            int fell = 0; // beds that have broken away here: their rubble lies below
            const bool bare = terrain.nature()->rockWalls > 0.0; // (the wall has a form of its own: only what fell from it is placed)
            if (desert && !bare && (tall >= kGreatWallM) == great) {
                // Five lines up the wall, side by side: a slab lies in the wall over its whole width, or it does not lie there.
                const Vec3d beside = cross(here, uphill);
                constexpr double kAside[5] = {-12.0, -6.0, 0.0, 6.0, 12.0};
                double heights5[5][2 * kReach + 1];
                bool known5[5][2 * kReach + 1] = {};
                const auto up = [&](int s, int k) {
                    if (s == 2) { return h(k); }
                    if (!known5[s][k + kReach]) { heights5[s][k + kReach] = terrain.heightAt(normalized(along(k * kStepM) + beside * (kAside[s] / r)), 2.0 * kStepM); known5[s][k + kReach] = true; }
                    return heights5[s][k + kReach];
                };
                const auto reaches = [&](int s, double level) { // how far up the slope line s comes to this height
                    for (int k = std::max(-kReach, foot - 6); k < std::min(kReach, lip + 6); ++k) {
                        if (up(s, k + 1) >= level) { return (k + clampd((level - up(s, k)) / std::max(0.01, up(s, k + 1) - up(s, k)), 0.0, 1.0)) * kStepM; }
                    }
                    return 1.0e6;
                };
                const Vec3d p = here * r;
                const uint32_t bedSeed = static_cast<uint32_t>(terrain.params().seed) ^ 0xBED5u;
                // The cap: the hardest bed of all, that the whole table stands under. It follows the rim.
                const double capM = tall > 14.0 ? lerpd(5.5, 9.0, 0.5 + gradientNoise3(p * (1.0 / 900.0), bedSeed + 15u)) : 0.0;
                const double capped = low + tall - 0.35 - capM;
                constexpr int kCap = 100000;
                for (int bed = static_cast<int>(std::floor((low - 16.0) / kDesertBedM)); bed <= kCap; bed = bed < static_cast<int>(std::ceil((low + tall + 6.0) / kDesertBedM)) ? bed + 1 : bed < kCap ? kCap : bed + 1) {
                    double bottom = 0.0, top = 0.0;
                    if (bed == kCap) { if (capM <= 0.0) { continue; } bottom = capped; top = capped + capM; }
                    else if (!hardBed(p, bed, bedSeed, bottom, top) || top > capped - 1.5) { continue; }
                    if (top - std::max(bottom, low) < 2.2) { continue; }
                    if (goneBed(p, bed, bedSeed)) { ++fell; continue; }
                    // One bed is of one kind of slab and one thickness, everywhere; its rows are laid like bricks.
                    uint64_t kinds = mix64(static_cast<uint64_t>(static_cast<int64_t>(bed)) ^ bedSeed);
                    const int rows = std::max(1, static_cast<int>(std::lround((top - bottom) / lerpd(4.8, 7.6, lot(kinds)))));
                    const double each = (top - bottom) / rows;
                    for (int row = 0; row < rows; ++row) {
                        const double high = top - row * each, base = high - 1.14 * each;
                        if (high < low + 1.0) { break; }
                        // The widest that fits this thickness without being drawn out of shape.
                        const int form = (static_cast<int>(lot(kinds) * 6.0) + static_cast<int>(lot(lots) * 2.0)) % slabs;
                        const CragForm& f = forms[static_cast<size_t>(form)];
                        const double scale = 1.14 * each / f.heightM * lerpd(0.98, 1.10, lot(lots)), W = f.widthM * scale;
                        const double slip = (row % 2 ? 0.25 : -0.25) * kSquareM + (lot(lots) - 0.5) * 2.0, turn = (lot(lots) - 0.5) * 0.10, forward = lot(lots);
                        const double depth = (f.frontM + kDesertRimM[form]) * scale;
                        double t = -1.0e6;
                        for (int s = 0; s < 5; ++s) {
                            if (std::fabs(kAside[s] - slip) > 0.52 * W && s != 2) { continue; }
                            const double lean = std::tan(turn) * (kAside[s] - slip);
                            const double atTop = reaches(s, high - 0.04 * f.heightM * scale), atBase = reaches(s, std::max(base, up(s, std::max(-kReach, foot - 6)) + 0.05));
                            t = std::max(t, std::max(atTop - kDesertRimM[form] * scale + 0.3, atBase + (f.frontM * scale - lerpd(0.38, 0.52, forward) * depth)) + std::fabs(lean));
                        }
                        if (t > 0.5e6 || terrain.heightAt(along(t + kDesertRimM[form] * scale + 3.0), 2.0) < high - 0.1) { continue; } // (no wall behind it, or a crest one can look over)
                        CragPiece q;
                        q.up = normalized(along(t) + beside * (slip / r));
                        q.out = uphill * -std::cos(turn) + beside * std::sin(turn);
                        q.out = normalized(q.out - q.up * dot(q.out, q.up));
                        q.position = q.up * (r + high - f.heightM * scale);
                        q.scale = scale;
                        q.form = form;
                        pieces.push_back(q);
                    }
                }
            }
            const Vec3d side = cross(here, uphill);
            // Great walls part into great beds; a low one is a few thin ones. Where the wall bends the slabs are short.
            double size = great ? clampd(tall / 20.0, 1.0, 3.2) : clampd(tall / 17.0, 0.55, 2.1);
            const double w = 7.0 * size;
            const double left = terrain.heightAt(normalized(here + side * (w / r)), 3.0), right = terrain.heightAt(normalized(here - side * (w / r)), 3.0);
            const double mid = h(static_cast<int>(std::lround(half / kStepM)));
            size *= lerpd(1.0, 0.55, smoothstep(0.25, 0.8, std::max(std::fabs(left - mid), std::fabs(right - mid)) / tall));
            if (lot(lots) > 1.25 * kSquareM / (0.52 * 16.0 * size)) { continue; }
            const double water = terrain.sampleAt(along(foot * kStepM - 2.0), 4.0).waterHeightM;
            const double folds = great ? std::max(std::fabs(left - mid), std::fabs(right - mid)) / tall : 0.0; // (in a folded wall one line of slabs leaves gaps)
            const int lines = folds > 0.22 ? 2 : 1;
            for (int line = desert || bare ? lines : 0; line < lines; ++line) {

                const auto placeAt = [&](double level) { // along the line, where the wall reaches this height
                    for (int k = foot; k < lip; ++k) {
                        const double x = h(k), y = h(k + 1);
                        if (level <= y || k == lip - 1) { return (k + clampd((level - x) / std::max(0.01, y - x), 0.0, 1.0)) * kStepM; }
                    }
                    return half;
                };
                const double shift = (lot(lots) - 0.5) * 0.5 * kSquareM + (line == 0 ? 0.0 : 0.5 * kSquareM);
                double top = low + tall - (0.15 + 0.55 * lot(lots)) * size; // (under the lip: from above one would look into their open backs)
                int before = -1;
                for (int course = tall >= kGreatWallM && !great ? 14 : 0; course < 14 && top > std::max(low, water) + 0.8; ++course) {
                    int form = std::min(static_cast<int>(lot(lots) * slabs), slabs - 1);
                    if (form == before) { form = (form + 1) % slabs; } // (the same rock twice, one above the other, is seen at once)
                    before = form;
                    const CragForm& f = forms[static_cast<size_t>(form)];
                    double scale = size * (0.88 + 0.24 * lot(lots));
                    const double turn = (lot(lots) - 0.5) * 0.24, aside = (lot(lots) - 0.5) * 0.34 * f.widthM, forward = 0.6 + 0.8 * lot(lots);
                    const bool gone = lot(lots) < 0.13 && course > 0; // (here the smooth face behind shows, as after a fall)
                    const double lap = 0.16 + 0.16 * lot(lots), rock = lot(lots), pitch = (lot(lots) - 0.5) * 0.12;
                    // Its back is open: there has to be rock behind both its ends and its top, or one looks into it at a corner. Where
                    // the wall bends too sharply for this one, a smaller one goes in.
                    double base = top - f.heightM * scale;
                    for (int fit = 0; fit < (great ? 6 : 4) && !gone; ++fit, scale *= 0.68) {
                        const double high = f.heightM * scale, slip = shift + aside * scale;
                        base = top - high;
                        double t = placeAt(base + 0.55 * high) + f.frontM * scale - clampd(0.36 * f.frontM * scale, 0.8, 3.2) * forward, tip = 0.0;
                        if (f.rimM > 0.0) {
                            const double foothold = placeAt(base + 0.05 * high);
                            tip = f.leanDeg * kDeg + pitch - std::atan2(placeAt(base + 0.9 * high) - foothold, 0.85 * high);
                            t = std::max(foothold, placeAt(base - f.rimM * scale * std::sin(std::max(0.0, tip)))) + f.rimM * scale * std::cos(tip) + 0.1 + 0.3 * rock;
                        }
                        const auto backed = [&](double across, double share) {
                            return terrain.heightAt(normalized(along(t + 0.3) + side * ((slip + across * f.widthM * scale) / r)), 2.0) > base + share * high;
                        };
                        const double sure = course == 0 ? 0.16 : 0.0; // (over the lip one sees in from above)
                        if (!backed(-0.42, 0.72 + sure) || !backed(0.42, 0.72 + sure) || !backed(0.0, 0.85 + 0.7 * sure)) { continue; }
                        if (terrain.heightAt(normalized(along(t + 2.5 + 0.4 * high) + side * (slip / r)), 2.0) < base + 0.92 * high) { continue; } // (a crest: from beyond one would see it from behind)
                        CragPiece p;
                        p.up = normalized(along(t) + side * (slip / r));
                        p.out = uphill * -std::cos(turn) + side * std::sin(turn);
                        p.out = normalized(p.out - p.up * dot(p.out, p.up));
                        p.position = p.up * (r + base);
                        const Vec3d upright = p.up, facing = p.out;
                        p.up = normalized(upright * std::cos(tip) + facing * std::sin(tip));
                        p.out = normalized(facing * std::cos(tip) - upright * std::sin(tip));
                        p.scale = scale;
                        p.form = form;
                        pieces.push_back(p);
                        break;
                    }
                    top = base + lap * (top - base); // (one overlaps the next, or the bare face shows between them like shelves)
                }
            }
            if (great) { continue; }
            // Beside a river the foot of the wall is strewn with it, from the last ledge down into the shallows.
            const double shore = foot * kStepM - 14.0;
            if (blocks > 0 && water > kNoWaterM * 0.5 && low - water < 9.0) {
                for (int k = 0; k < 9; ++k) {
                    const double t = lerpd(foot * kStepM + 1.0, shore, lot(lots)), across = (lot(lots) - 0.5) * 1.1 * kSquareM, yaw = lot(lots) * 2.0 * kPi, form = lot(lots), big = lot(lots);
                    const Vec3d up = normalized(along(t) + side * (across / r));
                    const TerrainSample ground = terrain.sampleAt(up, 2.0);
                    const double depth = ground.waterHeightM - ground.heightM;
                    CragPiece p;
                    p.form = slabs + std::min(static_cast<int>(form * blocks), blocks - 1);
                    const CragForm& f = forms[static_cast<size_t>(p.form)];
                    p.scale = (0.45 + 1.5 * big * big) * 2.8 / std::max(1.4, f.widthM);
                    if (depth > 0.45 * f.heightM * p.scale || depth < -5.0 || terrain.wildAt(up) < 1.0) { continue; } // (under water, or up on the shelf)
                    p.up = up;
                    p.out = uphill * std::cos(yaw) + side * std::sin(yaw);
                    p.out = normalized(p.out - up * dot(p.out, up));
                    p.position = up * (r + ground.heightM - 0.24 * f.heightM * p.scale);
                    pieces.push_back(p);
                }
            }
            // What fell: most of it close below, the great blocks farthest out.
            const int fallen = blocks > 0 ? static_cast<int>(1.5 + (desert ? 0.8 : 0.10) * std::min(tall, 45.0) + 9.0 * std::min(fell, 3) + 3.0 * lot(lots)) : 0;
            for (int k = 0; k < fallen; ++k) {
                const double far = lot(lots), form = lot(lots), across = (lot(lots) - 0.5) * 16.0 * size, yaw = lot(lots) * 2.0 * kPi, big = lot(lots);
                const double t = foot * kStepM - 1.0 - (0.5 + 0.55 * std::min(tall, 40.0)) * far * far;
                const Vec3d up = normalized(along(t) + side * (across / r));
                const TerrainSample ground = terrain.sampleAt(up, 2.0);
                if (ground.waterHeightM > ground.heightM + 1.2 || terrain.wildAt(up) < 1.0) { continue; }
                const double tilt = std::fabs(terrain.heightAt(normalized(up + uphill * (2.0 / r)), 2.0) - ground.heightM);
                if (tilt > 1.7) { continue; } // (nothing comes to rest on a face)
                CragPiece p;
                p.form = slabs + std::min(static_cast<int>(form * blocks), blocks - 1);
                const CragForm& f = forms[static_cast<size_t>(p.form)];
                // (the desert's block scans are small ones: drawn larger than two metres or three they turn into lumps)
                p.scale = desert ? (0.35 + 0.45 * far + 1.3 * big * big * big * big) * clampd(tall / 14.0, 0.7, 1.2) * 1.45 / f.widthM
                                 : (0.5 + 0.9 * far + 1.6 * big * big * big) * clampd(tall / 14.0, 0.6, 1.5) * 2.6 / std::max(1.4, f.widthM);
                p.up = up;
                p.out = uphill * std::cos(yaw) + side * std::sin(yaw);
                p.out = normalized(p.out - up * dot(p.out, up));
                CliffSpot spot; const bool onRock = bare && cliffSpotAt(terrain, up, spot); // (the wall's own rock stands before the height function here)
                p.position = (onRock ? spot.position : up * (r + ground.heightM)) - up * ((0.22 * f.heightM + (bare ? std::min(0.2 * f.widthM * tilt, 0.4 * f.heightM) : 0.0)) * p.scale); // (sunk until its lower edge does not hang)
                pieces.push_back(p);
            }
        }
    }
    if (!desert && terrain.nature()->seatSlabs > 0.0) { seatSlabs(terrain, pieces, first); }
}

namespace {

constexpr double kPlotM = 12.0; // open ground is looked over in squares of this size

// The land at one place, as the rocks see it.
struct Plot {
    double h = 0.0, tilt = 0.0;  // metres; rise over run
    double hollow = 0.0;         // above 0 in a gully, below 0 on a rib: metres over 18 m to either side
    Vec3d up, uphill, side;
};

// Beds of unequal height, warped a little, some of them too soft to stand out. How much of a ledge is here, 0..1, and its bed.
struct Bed { double strength = 0.0, levelM = 0.0; int64_t number = 0; };

Bed bedAt(const TerrainModel& terrain, const Vec3d& up, double h, double reachM) {
    const Vec3d p = up * terrain.radiusM();
    const uint32_t seed = static_cast<uint32_t>(terrain.params().seed) ^ 0x5EDB3Du;
    const double thick = lerpd(14.0, 34.0, 0.5 + 0.5 * clampd(1.6 * gradientNoise3(p * (1.0 / 2600.0), seed), -1.0, 1.0)); // from place to place
    const double sway = 7.0 * gradientNoise3(p * (1.0 / 420.0), seed + 1u) + 2.0 * gradientNoise3(p * (1.0 / 90.0), seed + 2u);
    Bed bed;
    const double q = (h + sway) / thick;
    bed.number = static_cast<int64_t>(std::floor(q + 0.5));
    bed.levelM = static_cast<double>(bed.number) * thick - sway;
    if (std::fabs(h - bed.levelM) > reachM) { return bed; }
    const double hard = hashToUnit(mix64(static_cast<uint64_t>(bed.number) * 0x9E3779B97F4A7C15ull ^ terrain.params().seed));
    const double broken = 0.5 + 0.7 * gradientNoise3(p * (1.0 / 130.0), seed + 3u) + 0.9 * gradientNoise3(p * (1.0 / 480.0), seed + 4u);
    bed.strength = smoothstep(0.22, 0.52, broken + 0.70 * (hard - 0.42));
    return bed;
}

} // namespace

const std::vector<FieldForm>& fieldForms(bool desert) {
    static const std::vector<FieldForm> kNordic = {
        {18.8, 5.47, 3.99, -0.15, FieldRock::Ledge, 15.0, {3.95, 4.55, 5.25, 5.25, 5.10}, {0.10, 0.10, 0.10, 0.15, 0.10}}, {15.6, 5.33, 5.88, -2.20, FieldRock::Ledge, 18.0, {5.15, 5.10, 5.10, 5.05, 5.10}, {-1.90, -0.90, -0.30, -0.45, -1.95}}, {13.3, 5.44, 3.74, -0.12, FieldRock::Ledge, 11.0, {3.10, 3.60, 3.95, 4.65, 4.90}, {0.10, 0.10, 0.10, 0.10, 0.10}},
        {2.47, 1.23, 1.23, -1.23, FieldRock::Outcrop},
        {2.98, 1.62, 1.0, -1.0, FieldRock::Block}, {5.00, 1.82, 1.2, -1.2, FieldRock::Block}, {2.92, 2.44, 1.0, -1.0, FieldRock::Block},
        {1.63, 0.93, 0.8, -0.8, FieldRock::Block}, {1.25, 0.69, 0.6, -0.6, FieldRock::Block}, {1.52, 1.17, 0.5, -0.5, FieldRock::Block},
        // (Tools/assets/build_outcrops.py: four broken blocks, then whole outcrops from the largest down: length, height over the turf, half the depth.)
        {3.3, 1.9, 1.2, -1.2, FieldRock::Pillar}, {2.9, 1.3, 0.85, -0.85, FieldRock::Pillar}, {3.3, 2.4, 1.35, -1.35, FieldRock::Pillar}, {2.9, 0.8, 0.9, -0.9, FieldRock::Pillar},
        {102.4, 20.8, 17.4, -17.4, FieldRock::Body}, {71.0, 13.7, 14.0, -14.0, FieldRock::Body}, {53.1, 11.0, 9.8, -9.8, FieldRock::Body}, {36.0, 5.7, 8.1, -8.1, FieldRock::Body}, {19.6, 3.2, 5.0, -5.0, FieldRock::Body},
        // (The same five sizes again as another region has them: other slabs, another lean.)
        {97.8, 15.4, 14.8, -14.8, FieldRock::Body}, {69.0, 14.4, 11.7, -11.7, FieldRock::Body}, {59.1, 6.8, 9.2, -9.2, FieldRock::Body}, {35.6, 6.3, 6.8, -6.8, FieldRock::Body}, {21.7, 2.9, 5.3, -5.3, FieldRock::Body},
        // (The banks of earth and chips that lean on them: height at the wall, how far they run out.)
        {7.0, 0.75, 3.5, -1.7, FieldRock::Bank}, {5.2, 0.50, 2.7, -1.7, FieldRock::Bank}, {9.0, 0.95, 4.7, -1.7, FieldRock::Bank}};
    static const std::vector<FieldForm> kDesert = {
        {20.5, 4.24, 4.97, -0.72, FieldRock::Ledge, 0.0, {3.15, 3.35, 3.60, 3.65, 3.55}, {-0.55, -0.50, -0.70, -0.50, -0.50}}, {22.6, 5.42, 2.85, -2.85, FieldRock::Ledge, 0.0, {4.55, 4.70, 4.55, 4.50, 4.50}, {-2.70, -2.30, -2.70, -2.60, -2.60}}, {22.1, 3.77, 5.46, -1.46, FieldRock::Ledge, 0.0, {3.20, 3.30, 3.40, 3.30, 3.20}, {-1.20, -1.20, -1.30, -1.40, -1.40}}, {14.8, 4.75, 3.90, -1.54, FieldRock::Ledge, 0.0, {3.75, 3.80, 4.05, 4.10, 4.00}, {-1.10, -1.10, -1.20, -1.30, -1.10}},
        {3.88, 1.71, 1.56, -1.56, FieldRock::Outcrop}, {3.11, 0.62, 1.07, -1.07, FieldRock::Outcrop},
        {1.45, 0.64, 0.4, -0.4, FieldRock::Block}, {1.28, 0.54, 0.4, -0.4, FieldRock::Block}};
    return desert ? kDesert : kNordic;
}

namespace {

// Of every whole outcrop, how far its rock stands out at the turf before and behind its middle line, at nine places along it (m; build_outcrops.py says it).
constexpr std::array<std::array<std::array<double, 9>, 2>, 10> kBodyOutline = {{
#include "PlanetOutcropOutlines.inl"
}};

constexpr double kFieldSizes[4][2] = {{4.0, 15.0}, {1.5, 4.0}, {0.55, 1.5}, {15.0, 1e9}}; // how wide the rocks of each set are

// Where a band of hard rock breaks through the ground stands an outcrop: one body of rock along the band, its steep side downhill and the soil
// banked behind it, few large, more middling, many small; and what fell off it strewn before its foot, fewer and smaller the further it lies.
// Each is worked out whole from its own numbers, and every node keeps those that stand in it.
void scatterOutcrops(const TerrainModel& terrain, const NodeId& node, FieldSize size, int firstForm, std::vector<CragPiece>& pieces) {
    constexpr double kReachM = 190.0;
    const double r = terrain.radiusM(), edge = nodeEdgeLengthM(node, r);
    const NatureParams& nature = *terrain.nature();
    const std::vector<FieldForm>& forms = fieldForms(false);
    constexpr int kFallen = 4, kBanks = 3; // (forms that have fallen, after them the bodies, last the banks)
    const int bodies = static_cast<int>(forms.size()) - firstForm - kFallen - kBanks, kind = static_cast<int>(size);
    const double least = kFieldSizes[kind][0], most = kind == 0 ? 1e9 : kFieldSizes[kind][1];
    std::vector<NodeId> sites;
    const OutcropSites drawn = outcropSites(r, nature.evenSites);
    nodesWithinRange(nodeCenterDirection(node), r, drawn.level, 0.75 * edge + kReachM, sites);
    for (const NodeId& site : sites) {
        uint64_t lots = mix64(packNodeId(site) ^ (terrain.params().seed + 0x0C7C40Dull));
        const NodeBounds box = nodeBounds(site);
        const double lotU = lot(lots), lotV = lot(lots);
        const Vec3d from = faceUvToDirection(site.face, box.u0 + box.size * lotU, box.v0 + box.size * lotV);
        const Vec3d e = normalized(cross(std::fabs(from.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), from)), nn = cross(from, e);
        // To the middle of the band, down its own slope.
        Vec3d at = from, across = e;
        double line = 1.0, whole = 0.0;
        for (int step = 0; step < 5; ++step) {
            whole = outcropBandAt(nature, at, line);
            if (whole <= 0.0) { break; }
            constexpr double h = 6.0;
            double le = 1.0, ln = 1.0;
            if (outcropBandAt(nature, normalized(at + e * (h / r)), le) <= 0.0 || outcropBandAt(nature, normalized(at + nn * (h / r)), ln) <= 0.0) { whole = 0.0; break; }
            const double ge = (le - line) / h, gn = (ln - line) / h, g2 = ge * ge + gn * gn;
            if (g2 < 1e-9) { whole = 0.0; break; }
            across = normalized(e * ge + nn * gn);
            const double way = clampd(-line / std::sqrt(g2), -60.0, 60.0);
            at = normalized(at + across * (way / r));
        }
        const double chance = lot(lots), bigger = lot(lots), leans = lot(lots), second = lot(lots);
        if (std::fabs(line) > 0.03 || nodeContaining(at, site.level) != site || chance > 0.62 * drawn.often * smoothstep(0.30, 0.90, whole)) { continue; }
        if (terrain.wildAt(at) < 1.0) { continue; }
        across = normalized(across - at * dot(across, at));
        const Vec3d along = cross(at, across);
        const NatureSample country = terrain.natureAt(at, 0.0);
        if (country.alluvium > 0.55 || country.sandM > 4.0 || (nature.sea && country.heightM < 9.0)) { continue; }
        // Most are small; the great ones lie well apart. All of a region are broken the same way, but now and then one is not.
        const double kin = gradientNoise3(at * (r / 31000.0), nature.seed + 29311u) + 0.5 * (lot(lots) - 0.5);
        const auto formOf = [&](int rank, bool other) { return firstForm + kFallen + std::min(rank, bodies / 2 - 1) + ((kin > 0.0) != other ? bodies / 2 : 0); };
        int rank = 0;
        for (const double upTo : {0.05, 0.15, 0.33, 0.62}) { rank += bigger > upTo; }
        const int body = formOf(rank, false);
        const FieldForm& shape = forms[static_cast<size_t>(body)];
        const double scale = lerpd(0.85, 1.20, second), longM = shape.widthM * scale, highM = shape.heightM * scale, halfM = shape.frontM * scale;
        const auto place = [&](double x, double y) { return normalized(at + (along * x + across * y) * (1.0 / r)); };
        const double before = terrain.heightAt(place(0.0, 1.2 * halfM), 8.0), behind = terrain.heightAt(place(0.0, -1.2 * halfM), 8.0), tilt = (behind - before) / (2.4 * halfM); // (above 0: across looks downhill)
        const double left = terrain.heightAt(place(-0.4 * longM, 0.0), 8.0), right = terrain.heightAt(place(0.4 * longM, 0.0), 8.0), climb = (right - left) / (0.8 * longM);
        if (std::fabs(tilt) > 0.50 || std::fabs(climb) > 0.22) { continue; }
        const double open = tilt >= 0.0 ? 1.0 : -1.0;
        // (It lies along the ground, but its slabs lean one way in the whole region: turned by a few degrees at most.)
        const Vec3d out = across * open;
        if (size == FieldSize::Body) {
            const auto raise = [&](int form, double size1, double x0, double y0) {
                const FieldForm& f = forms[static_cast<size_t>(form)];
                const double l = f.widthM * size1, half = f.frontM * size1;
                const double c = (terrain.heightAt(place(x0 + 0.4 * l, y0), 8.0) - terrain.heightAt(place(x0 - 0.4 * l, y0), 8.0)) / (0.8 * l);
                if (std::fabs(c) > 0.22) { return; }
                CragPiece q;
                q.form = form;
                q.scale = size1;
                q.asks = at; // (one rock, one colour)
                const Vec3d mid = place(x0, y0), a = normalized(along - mid * dot(along, mid));
                q.up = normalized(mid - a * c);
                q.out = normalized(out - q.up * dot(out, q.up));
                double level = 0.0, foot = 1e18;
                for (const double x : {-0.3, 0.0, 0.3}) {
                    level += terrain.heightAt(place(x0 + x * l, y0), 4.0) / 3.0;
                    foot = std::min(foot, terrain.heightAt(place(x0 + x * l, y0 + open * 1.1 * half), 4.0) - c * x * l);
                }
                q.position = mid * (r + std::min(level - 0.02 * f.heightM * size1, foot + 5.0 * size1)); // (seven metres of it go on below: never free of the ground at its foot)
                if (nodeContaining(mid, node.level) == node) { pieces.push_back(q); }
            };
            raise(body, scale, 0.0, 0.0);
            // The long ones run on into a lesser one, set back or forward by half its depth, or have it standing apart: no two outlines alike.
            const double more = lot(lots), where = lot(lots), aside = lot(lots), size2 = lerpd(0.85, 1.2, lot(lots));
            if (rank < 4 && more < 0.62) { raise(formOf(rank + (more < 0.25 ? 1 : 2), aside > 0.7), size2, (where < 0.5 ? -1.0 : 1.0) * longM * lerpd(0.40, 0.62, std::fabs(2.0 * where - 1.0)), (aside - 0.5) * 1.4 * halfM); }
            continue;
        }
        const double lean = open * lerpd(0.25, 0.60, leans);
        // One block: tall over the ground, wide at most, tipped on edge along the band.
        const auto stand = [&](double x, double y, double tall, double tip, double yaw, double buried, uint64_t& mine) {
            const int form = firstForm + std::min(static_cast<int>(lot(mine) * kFallen), kFallen - 1);
            const FieldForm& f = forms[static_cast<size_t>(form)];
            const Vec3d up = place(x, y);
            const Vec3d side = normalized(along * std::cos(yaw) + across * std::sin(yaw)), level = normalized(side - up * dot(side, up)), face = cross(level, up);
            CragPiece q;
            q.form = form;
            q.asks = at;
            q.up = normalized(up * std::cos(tip) + face * std::sin(tip));
            q.out = normalized(face * std::cos(tip) - up * std::sin(tip));
            const Vec3d wide = cross(q.up, q.out);
            const double half = 0.5 * (std::fabs(dot(wide, up)) * f.widthM + std::fabs(dot(q.up, up)) * f.heightM + std::fabs(dot(q.out, up)) * (f.frontM - f.backM)) * 0.90; // (its corners are worn)
            q.scale = std::min(0.5 * tall * (1.0 + buried) / half, std::min(lerpd(5.0, 9.0, lot(mine)), 0.4 + lerpd(1.6, 2.4, lot(mine)) * tall) / f.widthM);
            const double widthM = f.widthM * q.scale;
            if (widthM < least || widthM >= most) { return; }
            double low = 1e18;
            const double foot = 0.32 * widthM;
            for (int s = 0; s < 4; ++s) { low = std::min(low, terrain.heightAt(place(x + (s == 0 ? foot : s == 1 ? -foot : 0.0), y + (s == 2 ? foot : s == 3 ? -foot : 0.0)), 2.0)); }
            const TerrainSample ground = terrain.sampleAt(up, 3.0);
            if (ground.waterHeightM > ground.heightM + 0.3) { return; }
            const double middle = std::min(ground.heightM + tall - half * q.scale, low + 0.55 * half * q.scale); // (else never free of the ground on its low side)
            q.position = up * (r + middle) - q.up * (0.5 * f.heightM * q.scale);
            if (nodeContaining(normalized(q.position), node.level) == node) { pieces.push_back(q); }
        };
        uint64_t mine = mix64(lots);
        // How far out its rock stands at the turf (above 0: on the steep side), x along it.
        const auto reaches = [&](double x, bool fore) {
            const double run = saturate(x / longM + 0.5), place9 = run * 8.0;
            const int k = std::min(static_cast<int>(place9), 7);
            const auto& line9 = kBodyOutline[static_cast<size_t>(body - firstForm - kFallen)][fore ? 0 : 1];
            return scale * lerpd(line9[static_cast<size_t>(k)], line9[static_cast<size_t>(k + 1)], place9 - k);
        };
        // Banks of earth and chips against it, mostly under the steep side, with gaps where the bare rock goes into the turf.
        uint64_t heaps = mix64(lots + 0xBA2Cull);
        const int stops = std::max(3, static_cast<int>(longM / 3.6));
        for (int k = 0; k < 2 * stops; ++k) {
            const bool fore = k < stops;
            const double x = ((k % stops + 0.2 + 0.6 * lot(heaps)) / stops - 0.5) * 0.96 * longM, luck = lot(heaps), which = lot(heaps), much = lot(heaps), turn = (lot(heaps) - 0.5) * 0.4, sink = lot(heaps);
            if (luck > (fore ? 0.86 : 0.55)) { continue; }
            const int form = firstForm + kFallen + bodies + (highM < 5.0 || which < 0.40 ? 1 : which < 0.75 ? 0 : 2);
            const FieldForm& f = forms[static_cast<size_t>(form)];
            CragPiece q;
            q.form = form;
            q.asks = at;
            q.scale = (fore ? lerpd(0.75, 1.30, much) : lerpd(0.60, 0.95, much)) * std::min(1.0, 0.55 + 0.06 * highM);
            if (f.widthM * q.scale < least || f.widthM * q.scale >= most) { continue; }
            const double way = open * (fore ? 1.0 : -1.0), y = way * (reaches(x, fore) - 0.35 * q.scale), w = 0.30 * f.widthM * q.scale, far = 0.75 * f.frontM * q.scale;
            const Vec3d mid = place(x, y);
            if (nodeContaining(mid, node.level) != node) { continue; }
            // It lies on the ground as the ground lies under it.
            const double here = terrain.heightAt(mid, 2.0), front = terrain.heightAt(place(x, y + way * far), 2.0);
            const double rise = (terrain.heightAt(place(x + w, y + 0.5 * way * far), 2.0) - terrain.heightAt(place(x - w, y + 0.5 * way * far), 2.0)) / (2.0 * w), fall = (here - front) / far;
            if (std::fabs(rise) > 0.5 || std::fabs(fall) > 0.8) { continue; }
            const Vec3d side = normalized(along * std::cos(turn) + across * std::sin(turn)), outward = normalized(across * (way * std::cos(turn)) - along * (way * std::sin(turn)));
            q.up = normalized(mid - side * rise + outward * fall);
            q.out = normalized(outward - q.up * dot(outward, q.up));
            q.position = mid * (r + here - lerpd(0.02, 0.16, sink) * q.scale);
            pieces.push_back(q);
        }
        // Fallen from the steep side, biggest against the foot; a few behind.
        const int fallen = static_cast<int>(8.0 + 0.8 * longM);
        for (int k = 0; k < fallen; ++k) {
            const double run = lot(mine), far = -std::log(1.0 - 0.97 * lot(mine)), much = lot(mine), tip = lot(mine), spin = lot(mine), x = (run - 0.5) * 1.05 * longM;
            const bool fore = lot(mine) < 0.86;
            const double form = std::max(0.0, 1.0 - 4.0 * (run - 0.5) * (run - 0.5)), y = fore ? open * (reaches(x, true) + 0.3 + 0.55 * highM * far) : -open * (reaches(x, false) + 0.3 + 0.3 * highM * far);
            stand(x, y, std::max(0.22, 0.24 * highM * (0.25 + form) * much * much * (fore ? 1.0 : 0.5) / (0.6 + 0.6 * far)), lean + (tip - 0.5) * 0.9, 0.9 * (spin - 0.5) + (spin < 0.5 ? 0.0 : kPi), 0.75, mine);
        }
    }
}

} // namespace

OutcropSites outcropSites(double radiusM, bool even) {
    if (!even) { return {levelForEdgeLength(radiusM, 170.0), 1.0}; }
    constexpr double kJudgedM = 640000.0 * (kPi / 2.0) / 8192.0; // (the site they were judged with: 123 m)
    const int level = levelForEdgeLength(radiusM, 120.0);
    return {level, nodeEdgeLengthM(NodeId{0, static_cast<uint8_t>(level), 0, 0}, radiusM) / kJudgedM};
}

double fieldNodeEdgeM(FieldSize size) { return size == FieldSize::Body ? 1024.0 : size == FieldSize::Great ? 512.0 : size == FieldSize::Middle ? 256.0 : 128.0; }

void scatterFieldRocks(const TerrainModel& terrain, const NodeId& node, FieldSize size, std::vector<CragPiece>& pieces) {
    if (!terrain.nature()) { return; }
    const double r = terrain.radiusM();
    const bool desert = terrain.params().terrainKind == EPlanetTerrainKind::Desert;
    const bool herds = desert && terrain.nature()->stoneHerds > 0.0;
    const std::vector<FieldForm>& forms = fieldForms(desert);
    int first[4] = {0, 0, 0, static_cast<int>(forms.size())}; // where each kind begins
    for (const FieldForm& f : forms) { first[1] += f.kind == FieldRock::Ledge; first[2] += f.kind < FieldRock::Block; first[3] -= f.kind >= FieldRock::Pillar; }
    if (terrain.nature()->outcrops > 0.0 && first[3] < static_cast<int>(forms.size())) { scatterOutcrops(terrain, node, size, first[3], pieces); }
    if (size == FieldSize::Body) { return; }

    const NodeBounds box = nodeBounds(node);
    const int n = std::max(1, static_cast<int>(std::lround(nodeEdgeLengthM(node, r) / kPlotM)));
    const double cell = box.size / n, cellM = nodeEdgeLengthM(node, r) / n;
    const auto at = [&](double u, double v) { return faceUvToDirection(node.face, box.u0 + cell * u, box.v0 + cell * v); };
    // One ring more than the node, for the hollows.
    const int wide = n + 3;
    std::vector<double> corner(static_cast<size_t>(wide * wide));
    for (int j = 0; j < wide; ++j) { for (int i = 0; i < wide; ++i) { corner[static_cast<size_t>(j * wide + i)] = terrain.heightAt(at(i - 1, j - 1), 6.0); } }
    const auto high = [&](int i, int j) { return corner[static_cast<size_t>((j + 1) * wide + i + 1)]; };
    const int kind = static_cast<int>(size);
    const double least = kFieldSizes[kind][0], greatest = kFieldSizes[kind][1];

    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const double a = high(i, j), b = high(i + 1, j), c = high(i, j + 1), d = high(i + 1, j + 1);
            const double du = 0.5 * (b + d - a - c), dv = 0.5 * (c + d - a - b);
            Plot plot;
            plot.h = 0.25 * (a + b + c + d);
            plot.tilt = std::sqrt(du * du + dv * dv) / cellM;
            if (plot.tilt > 1.35) { continue; } // (walls have rock of their own)
            const double around = 0.125 * (high(i - 1, j) + high(i - 1, j + 1) + high(i + 2, j) + high(i + 2, j + 1) + high(i, j - 1) + high(i + 1, j - 1) + high(i, j + 2) + high(i + 1, j + 2));
            plot.hollow = around - plot.h;
            uint64_t lots = mix64(packNodeId(node) ^ (static_cast<uint64_t>(j * 4096 + i) * 0x9E3779B97F4A7C15ull) ^ (terrain.params().seed + 0xF1E1Dull + static_cast<uint64_t>(kind)));
            const double luck = lot(lots);
            plot.up = at(i + lot(lots), j + lot(lots));
            const Vec3d p = plot.up * r;
            const uint32_t seed = static_cast<uint32_t>(terrain.params().seed) ^ 0xB0D1E5u;

            // What the ground asks for here, as rocks of this size a square.
            const double steep = smoothstep(0.30, 0.50, plot.tilt);
            const Bed bed = plot.tilt > 0.26 ? bedAt(terrain, plot.up, plot.h, 0.5 * cellM * plot.tilt + 1.0) : Bed{};
            const Bed above = plot.tilt > 0.20 ? bedAt(terrain, plot.up, plot.h + 11.0 * plot.tilt, 0.7 * cellM * plot.tilt + 3.0) : Bed{};
            const double herd = 0.5 + 0.9 * gradientNoise3(p * (1.0 / 95.0), seed) + 0.8 * gradientNoise3(p * (1.0 / 520.0), seed + 1u);
            const double gully = steep * smoothstep(0.35, 1.6, plot.hollow) * (1.0 - smoothstep(0.85, 1.1, plot.tilt));
            const double field = (1.0 - steep) * smoothstep(0.74, 1.02, herd);
            // Below a ledge they lie where it broke, a group here and there, and on no spur: what falls there rolls on.
            const double broke = smoothstep(0.52, 0.80, 0.5 + 1.1 * gradientNoise3(p * (1.0 / 34.0), seed + 21u) + 0.5 * gradientNoise3(p * (1.0 / 130.0), seed + 22u)) * smoothstep(-0.55, 0.05, plot.hollow) * above.strength;
            // A stony desert plain: what is left of a hard bed looks out of it in low broken rows, and stones lie about in groups,
            // each group from another outcrop, with clean pavement between them.
            double reef = 0.0, group = 0.0;
            if (desert && plot.tilt < 0.24) {
                const double open = 1.0 - smoothstep(0.14, 0.24, plot.tilt);
                const double line = std::fabs(gradientNoise3(p * (1.0 / 230.0), seed + 31u) + 0.22 * gradientNoise3(p * (1.0 / 52.0), seed + 32u));
                reef = open * (1.0 - smoothstep(0.022, 0.060, line)) * smoothstep(-0.06, 0.16, gradientNoise3(p * (1.0 / 760.0), seed + 33u) + 0.30 * gradientNoise3(p * (1.0 / 105.0), seed + 34u));
                group = open * smoothstep(0.62, 0.95, 0.5 + 0.95 * gradientNoise3(p * (1.0 / 33.0), seed + 35u) + 0.60 * gradientNoise3(p * (1.0 / 190.0), seed + 36u));
            }
            double heart = 0.0, plain = field;
            if (herds && plot.tilt < 0.24) {
                const double near = stoneHerdAt(p, static_cast<uint32_t>(terrain.params().seed)), open = 1.0 - smoothstep(0.14, 0.24, plot.tilt);
                group = open * smoothstep(0.62, 0.90, near);
                heart = open * smoothstep(0.80, 1.05, near);
                plain = 0.0;
            }
            // What a small stream has washed out of its banks (drawsAt): asked only where the ground dips.
            double washed = 0.0;
            if (size != FieldSize::Great && terrain.nature()->draws > 0.0 && plot.tilt < 0.30 && plot.hollow > 0.04) {
                const Landform form = terrain.landformAt(plot.up, 2.0);
                washed = std::max(form.cut, 0.30 * form.brook) * smoothstep(0.30, 0.62, 0.5 + 0.9 * gradientNoise3(p * (1.0 / 41.0), seed + 23u));
            }
            // A headland's shore is boulders, half of them in the water; the bays between keep their sand.
            double shore = 0.0;
            if (!desert && terrain.nature()->sea && terrain.nature()->shoreRocks > 0.0 && plot.h > -2.6 && plot.h < 6.5) {
                const double stretch = smoothstep(0.02, 0.36, gradientNoise3(p * (1.0 / 780.0), seed + 41u) + 0.4 * gradientNoise3(p * (1.0 / 210.0), seed + 42u) + 0.9 * smoothstep(0.08, 0.34, plot.tilt) - 0.12);
                const double company = smoothstep(0.46, 0.80, 0.5 + 1.0 * gradientNoise3(p * (1.0 / 27.0), seed + 43u) + 0.6 * gradientNoise3(p * (1.0 / 92.0), seed + 44u));
                shore = terrain.nature()->shoreRocks * stretch * (0.12 + 0.88 * company) * smoothstep(-2.6, -0.9, plot.h) * (1.0 - smoothstep(2.0, 6.5, plot.h));
            }
            const double many[3] = {0.14 * shore + 0.12 * heart + 0.30 * broke + 0.05 * gully + 0.10 * plain + 0.10 * reef, 1.7 * shore + 1.6 * heart + 2.0 * broke + 1.1 * gully + 0.6 * plain + 0.7 * group + 3.2 * reef + 0.7 * washed,
                                    7.5 * shore + 6.0 * broke + 4.5 * gully + 1.8 * plain + 6.5 * group + 4.5 * reef + 6.0 * washed};
            const bool ledge = size == FieldSize::Great && bed.strength > 0.0 && !(desert && terrain.nature()->rockWalls > 0.0 && plot.tilt > 0.6); // (there the wall has slabs in its own beds: setIntoWall)
            if (!ledge && luck >= many[kind] && many[kind] < 1.0) { continue; }

            // Only now the dear questions: the ground's own share of rock, water, and the older places.
            if (terrain.wildAt(plot.up) < 1.0) { continue; }
            const TerrainSample here = terrain.sampleAt(plot.up, 3.0);
            if (here.waterHeightM > here.heightM + (shore > 0.0 ? (size == FieldSize::Small ? 0.8 : 2.4) : 0.6)) { continue; }
            const SurfaceColour ground = surfaceColourAt(terrain, plot.up, here, std::atan(plot.tilt) / kDeg, 6.0);
            const double stony = saturate(ground.rock + 0.8 * ground.stones), dune = ground.sand;
            Vec3d uphill = (at(i + 1.0, j + 0.5) - at(i, j + 0.5)) * du + (at(i + 0.5, j + 1.0) - at(i + 0.5, j)) * dv;
            uphill = uphill - plot.up * dot(uphill, plot.up);
            plot.uphill = length(uphill) > 1e-12 ? normalized(uphill) : normalized(cross(plot.up, std::fabs(plot.up.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0)));
            plot.side = cross(plot.up, plot.uphill);
            const auto off = [&](double up, double across) { return normalized(plot.up + (plot.uphill * up + plot.side * across) * (1.0 / r)); };

            // (A bed looks out where the slope itself shows rock. On gravel and sand its slabs stood in rows with nothing to belong to.)
            const double shows = herds ? smoothstep(0.15, 0.45, ground.rock) : 1.0;
            if (ledge && shows * (0.40 + 1.2 * stony) * (1.0 - dune) * smoothstep(0.0, 0.45, bed.strength) * smoothstep(0.24, 0.38, plot.tilt) > lot(lots)) {
                const FieldForm& f = forms[static_cast<size_t>(std::min(static_cast<int>(lot(lots) * first[1]), first[1] - 1))];
                // Neighbours in one bed are of one size, and high slopes carry the mightiest beds: that is what makes a band of them.
                const double mighty = saturate(0.5 + 1.3 * gradientNoise3(p * (1.0 / 330.0) + plot.up * (bed.levelM / 9.0), seed + 7u)) * smoothstep(0.34, 0.75, plot.tilt);
                double scale = (desert ? 0.42 + 0.25 * bed.strength + 0.45 * mighty : 0.85 + 0.45 * bed.strength + 1.25 * mighty) * lerpd(0.85, 1.2, lot(lots));
                const double turn = (lot(lots) - 0.5) * 0.30, tip = f.tipDeg * kDeg, share = lot(lots);
                // (Slabs side by side overlap by a third and no more.)
                if (share < cellM / (0.44 * f.widthM * scale)) {
                    const double back = (bed.levelM - here.heightM) / std::max(0.2, plot.tilt);
                    for (int fit = 0; fit < 4; ++fit, scale *= 0.72) {
                        const double cs = std::cos(tip), sn = std::sin(tip), W = f.widthM * scale;
                        // Its upper back edge lies in the slope, a hand under the ground; its foot has to end below it.
                        const double topBack = (f.backM * cs + f.heightM * sn) * scale, topM = (f.heightM * cs - f.backM * sn) * scale, foot = (f.frontM * cs) * scale, footM = -(f.frontM * sn) * scale;
                        const double t0 = clampd(back, -cellM, cellM);
                        double rooted = 1e9, before = 1e9, frontMost = 0.0;
                        for (int s = 0; s < 5; ++s) { // the whole rim under the ground behind it (out looks downhill: behind is up)
                            const double rimAt = (f.rimAtM[s] * cs + f.rimM[s] * sn) * scale, rim = (f.rimM[s] * cs - f.rimAtM[s] * sn) * scale;
                            rooted = std::min(rooted, terrain.heightAt(off(t0 - rimAt + 0.3, (0.21 * s - 0.42) * W), 2.0) - rim);
                        }
                        for (const double across : {-0.44, 0.0, 0.44}) {
                            const double low = terrain.heightAt(off(t0 - foot, across * W), 2.0);
                            before = std::min(before, low); frontMost += low / 3.0;
                        }
                        double base = rooted - 0.12 - 0.02 * topM;
                        const double stands = base + topM - frontMost;
                        base = std::min(base, before - 0.15 - std::max(0.0, footM));
                        if (stands < 1.0 || stands < 0.18 * topM || base + topM < frontMost + 0.8) { continue; }
                        if (terrain.heightAt(off(t0 - topBack + 3.0 + 0.5 * topM, 0.0), 2.0) < base + topM + 0.2) { break; } // (a crest: from beyond one would see it from behind)
                        CragPiece q;
                        const Vec3d upright = off(t0, 0.0);
                        Vec3d facing = plot.uphill * -std::cos(turn) + plot.side * std::sin(turn);
                        facing = normalized(facing - upright * dot(facing, upright));
                        q.position = upright * (r + base);
                        q.up = normalized(upright * cs + facing * sn);
                        q.out = normalized(facing * cs - upright * sn);
                        q.scale = scale;
                        q.form = static_cast<int>(&f - forms.data());
                        // (Asked at the rim as it now lies, turned a little: between two of the points above a stream bed may cut in, and its open back would show.)
                        bool open = false;
                        for (int s = 0; s < 5 && !open; ++s) {
                            const Vec3d rim = q.position + (cross(q.up, q.out) * ((0.21 * s - 0.42) * f.widthM) + q.up * f.rimM[s] + q.out * f.rimAtM[s]) * scale;
                            open = length(rim) - r > terrain.heightAt(normalized(rim), 2.0) + 0.25 * scale;
                        }
                        if (open) { continue; }
                        pieces.push_back(q);
                        break;
                    }
                }
            }

            // On a living plain a stone is a rare thing, brought by ice or a flood; where the ground is all soil and leaves hardly one lies.
            const bool soil = !desert && terrain.nature()->soilHidesStones > 0.0;
            const double here0 = std::max(washed > 0.0 || shore > 0.15 ? 0.9 : 0.0, soil ? lerpd(0.035, 1.25, smoothstep(0.02, 0.45, stony + 0.35 * steep)) : lerpd(0.25, 1.25, stony));
            const double wanted = many[kind] * here0 * (1.0 - 0.95 * dune * (1.0 - saturate(1.5 * shore))) * (1.0 - (soil ? 0.7 : 0.5) * ground.canopy);
            const int count = static_cast<int>(wanted) + (luck < wanted - std::floor(wanted) ? 1 : 0);
            for (int k = 0; k < count; ++k) {
                const bool row = reef > 0.35;
                const double strewn = row ? 0.45 * cellM : 1.15 * cellM;
                const double x = (lot(lots) - 0.5) * strewn, y = (lot(lots) - 0.5) * strewn, turned = lot(lots), yaw = row ? kPi + 0.8 * (turned - 0.5) : 2.0 * kPi * turned, pick = lot(lots), much = lot(lots), sink = lot(lots), lie = lot(lots);
                const Vec3d up = off(x, y);
                const double h = terrain.heightAt(up, 2.0);
                // Far more little ones than great ones, as a hillside breaks.
                const double wideM = least * std::pow((desert ? std::min(greatest, 7.0) : greatest) / least, much * much); // (the desert's scans are flat: larger ones look like discs)
                const bool knoll = row ? pick < 0.75 : plot.hollow < -0.15 && pick < 0.45;
                const int from = knoll ? first[1] : first[2], to = knoll ? first[2] : first[3];
                CragPiece q;
                q.form = std::min(from + static_cast<int>(lot(lots) * (to - from)), to - 1);
                const FieldForm& f = forms[static_cast<size_t>(q.form)];
                q.scale = wideM / f.widthM;
                const double half = 0.42 * wideM;
                double low = h, top = h;
                for (int s = 0; s < 4; ++s) {
                    const double g = terrain.heightAt(normalized(up + (plot.uphill * std::cos(0.5 * kPi * s) + plot.side * std::sin(0.5 * kPi * s)) * (half / r)), 1.5);
                    low = std::min(low, g); top = std::max(top, g);
                }
                const double tall = f.heightM * q.scale;
                if (top - low > 1.1 * tall) { continue; } // (nothing comes to rest here)
                // It lies on the slope as it fell, leaning with it; what is open below goes in up to its rim.
                const Vec3d slope = normalized(up + plot.uphill * -plot.tilt);
                q.up = normalized(up * (1.0 - 0.7 * (knoll ? 1.0 : lie)) + slope * (0.7 * (knoll ? 1.0 : lie)));
                q.out = plot.uphill * std::cos(yaw) + plot.side * std::sin(yaw);
                q.out = normalized(q.out - q.up * dot(q.out, q.up));
                q.position = up * (r + (knoll ? lerpd(h, low, 0.8) - 0.10 * tall : lerpd(h, low, 0.45) - (herds ? 0.20 + 0.34 * sink : soil ? 0.12 + 0.30 * sink + 0.22 * ground.canopy : 0.10 + 0.28 * sink) * tall)); // (the desert has had time to bury them)
                if (terrain.nature()->rockWalls > 0.0 && plot.tilt > 0.3) {
                    // (Where the ground is drawn as rock with a form of its own a stone lies on that, not inside it.)
                    CliffSpot spot; if (cliffSpotAt(terrain, up, spot)) { q.position = q.position + spot.outward * (spot.share * spot.touch.outM); }
                }
                pieces.push_back(q);
            }
        }
    }
}

RockCover rockCoverAt(const TerrainModel& terrain, const Vec3d& unitDir, const CragPiece* ofWall) {
    constexpr double fine = 5.0; // (the ground around its foot, not the crumb under it)
    const TerrainSample s = terrain.sampleAt(unitDir, fine); const double slope = terrain.slopeDegAt(unitDir, 8.0);
    const SurfaceColour k = surfaceColourAt(terrain, unitDir, s, slope, fine); RockCover c;
    c.sand = saturate(k.sand); c.stone = k.ground; c.bare = k.rock > 0.35;
    // On a carved wall the ground is painted by its beds (country_ground.hlsl, the skin): the same red, ochre and pale here, or the pieces
    // set into it look brought from elsewhere.
    CliffSpot spot;
    const bool desert = terrain.params().terrainKind == EPlanetTerrainKind::Desert, set = desert && ofWall && terrain.nature() && terrain.nature()->rockWalls > 0.0;
    if (set || (desert && slope > 20.0 && cliffSpotAt(terrain, unitDir, spot))) {
        // (Straight below a piece in an upright gorge is the gorge's floor, or over it the plain: its bed goes by its own height.)
        const double r = terrain.radiusM();
        const double bed = set ? cliffBedToneAt(ofWall->position, length(ofWall->position) - r, cliffStyleOf(terrain.params()), cliffSeed(terrain.params())) : spot.touch.bed;
        const Vec3d ground = set ? surfaceColourAt(terrain, unitDir, s, 58.0, 40.0).ground : k.ground;
        const Vec3d low{0.36, 0.145, 0.072}, middle{0.46, 0.215, 0.108}, high{0.58, 0.35, 0.205}; const double t = 2.0 * saturate(bed);
        const Vec3d band = t < 1.0 ? low + (middle - low) * t : middle + (high - middle) * (t - 1.0), wall = (band * 0.70 + ground * 0.30) * 0.85; // (0.85: its streaks, on average)
        c.stone = set ? wall : k.ground + (wall - k.ground) * smoothstep(0.02, 0.25, spot.share); c.bare = c.bare || set || spot.share > 0.15;
    }
    if (!terrain.params().living) { return c; }
    const Climate air = terrain.climateAt(unitDir, s.heightM);
    // Moss asks for damp, shade and a mild air, and it is not found where the ground beside it is bare: there it is too dry, too high or too steep.
    // Under a roof of leaves the air stays damp and cool: a stone in a wood wears more of it, and its bare sides are dark with age.
    const double roof = terrain.nature() && terrain.nature()->soilHidesStones > 0.0 ? smoothstep(0.08, 0.55, k.canopy) : 0.0;
    const double damp = smoothstep(0.46, 0.76, air.moisture + 0.16 * roof) * smoothstep(-3.0, 4.0, air.temperatureC) * (1.0 - smoothstep(20.0 + 4.0 * roof, 27.0 + 4.0 * roof, air.temperatureC));
    if (roof > 0.0) {
        const Vec3d stone = surfaceColourAt(terrain, unitDir, s, 58.0, 40.0).ground; const double light = (stone.x + stone.y + stone.z) / 3.0;
        const Vec3d aged = Vec3d{1.10, 1.0, 0.80} * (0.46 * light);
        c.stone = stone + (aged - stone) * (0.85 * roof); c.bare = true;
    }
    const double green = std::max(smoothstep(0.25, 0.80, k.plants), 0.9 * k.canopy), bare = saturate(k.rock + k.stones + k.sand);
    c.moss = saturate(damp * green * (1.0 - 0.9 * smoothstep(0.35, 0.80, bare)) * lerpd(0.8, 1.25, k.canopy));
    c.snow = saturate(groundDetailAt(terrain, unitDir, s, std::min(slope, 14.0), 0.0, fine).snow); // (its own upper sides decide what stays on them)
    return c;
}

bool driftBehind(const TerrainModel& terrain, const CragPiece& rock, DriftPiece& out) {
    const double r = terrain.radiusM();
    const bool desert = terrain.params().terrainKind == EPlanetTerrainKind::Desert;
    const FieldForm& f = fieldForms(desert)[static_cast<size_t>(rock.form)];
    if (f.kind == FieldRock::Ledge) { return false; }
    const Vec3d up = normalized(rock.position);
    const double ground = terrain.heightAt(up, 1.5), stands = length(rock.position) - r - ground + 0.92 * f.heightM * rock.scale;
    if (stands < 0.35) { return false; }
    const Vec3d wind = prevailingWind(up, r, static_cast<uint32_t>(terrain.params().seed));
    const double across = std::fabs(dot(cross(up, wind), rock.out)), wide = rock.scale * lerpd(f.widthM, f.frontM - f.backM, across); // (as the wind sees it)
    uint64_t lots = mix64(static_cast<uint64_t>(std::llround(rock.position.x * 8.0)) * 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(std::llround(rock.position.y * 8.0)));
    const double tail = std::min((2.6 + 1.8 * lot(lots)) * stands + 0.7 * wide, 16.0);
    // It bends over the ground it lies on as one straight piece: where that would leave it hanging, none is drawn.
    const Vec3d end = normalized(up + wind * (tail / r)), half = normalized(up + wind * (0.45 * tail / r));
    const double last = terrain.heightAt(end, 1.5), middle = terrain.heightAt(half, 1.5), fall = (last - ground) / tail;
    double tall = (desert ? 0.42 : 0.58) * stands * (0.85 + 0.3 * lot(lots));
    const double proud = middle - (ground + 0.45 * (last - ground));
    if (std::fabs(fall) > 0.45 || std::fabs(proud) > 0.55 * tall) { return false; }
    const TerrainSample lee = terrain.sampleAt(half, 3.0);
    if (lee.waterHeightM > lee.heightM - 0.2) { return false; }
    if (desert) {
        const double sand = surfaceColourAt(terrain, half, lee, std::atan(std::fabs(fall)) / kDeg, 2.0).sand;
        tall *= 0.22 + 0.78 * smoothstep(0.02, 0.35, sand); // (where the ground bears no sand there is little to lay down, and behind small rocks none)
        if (tall < 0.14) { return false; }
    } else if (terrain.climateAt(half, lee.heightM).temperatureC > 9.0) { return false; } // (no snow stays here, whatever falls)
    const Vec3d left = cross(up, wind) * (0.4 * wide / r);
    const double lean = (terrain.heightAt(normalized(half + left), 1.5) - terrain.heightAt(normalized(half - left), 1.5)) / (0.8 * wide);
    if (std::fabs(lean) > 0.55) { return false; }
    out.up = normalized(up - wind * fall - cross(up, wind) * lean);
    out.along = normalized(wind - out.up * dot(wind, out.up));
    out.position = up * (r + ground + std::max(0.0, 0.8 * proud));
    out.lengthM = tail;
    out.widthM = 1.15 * wide;
    out.heightM = tall;
    return true;
}

} // namespace planet
