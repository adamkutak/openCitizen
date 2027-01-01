#include "PlanetChunkMesh.h"

#include "PlanetCubeSphere.h"
#include "PlanetNoise.h"
#include "PlanetPreview.h"
#include "PlanetScatter.h"
#include "PlanetSurface.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <mutex>

namespace planet {

namespace {

constexpr double kSkirtCells = 3.0; // how far skirts hang, in cells of their own chunk
// A skirt is in two parts. First an apron: out from the border and sloping safely beneath the
// neighbouring terrain (sampled at both midpoint and outer edge), so that where a neighbour's
// ground stands a step lower the step shows as a smooth slope and the apron never pokes above
// the surface on downhill slopes, craters, or cliffs. Then the curtain, straight down from the
// apron's edge, which closes any remaining gap.
constexpr double kApronOutCells = 1.6;
constexpr double kApronDownCells = 0.9;

// Face-independent tangent-frame surface normal at unitDir, evaluated at a consistent physical
// ground step and wavelength. Adjacent chunks across cube-face edges and LOD borders evaluate
// the exact same tangent basis, eliminating lighting crease seams.
Vec3d surfaceNormalAt(const TerrainModel& terrain, const Vec3d& unitDir, double stepM, double minWavelength, double* around = nullptr) {
    const double radius = terrain.radiusM();
    const Vec3d helper = std::fabs(unitDir.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d t1 = normalized(cross(helper, unitDir));
    const Vec3d t2 = cross(unitDir, t1);
    const double angle = stepM / radius;
    const Vec3d d1p = normalized(unitDir + t1 * angle);
    const Vec3d d1m = normalized(unitDir - t1 * angle);
    const Vec3d d2p = normalized(unitDir + t2 * angle);
    const Vec3d d2m = normalized(unitDir - t2 * angle);
    const double h[4] = {terrain.heightDrawn(d1p, minWavelength), terrain.heightDrawn(d1m, minWavelength), terrain.heightDrawn(d2p, minWavelength), terrain.heightDrawn(d2m, minWavelength)};
    if (around) { std::copy(h, h + 4, around); }
    const Vec3d p1p = d1p * (radius + h[0]), p1m = d1m * (radius + h[1]), p2p = d2p * (radius + h[2]), p2m = d2m * (radius + h[3]);
    return normalized(cross(p1p - p1m, p2p - p2m));
}

// Appends the slope-blended outer apron strip from a chunk border. Each apron vertex steps outM
// outward along the sphere and sits safely below the lowest of the border, midpoint, and outer
// terrain heights so it never pokes above downhill slopes, crater rims, or canyons.
void appendApronStrip(const TerrainModel& terrain, const std::vector<uint32_t>& edge, std::vector<Vec3d>& radialDirs,
                      int stride, double outM, double cellSizeM, double minWavelength, double recessM,
                      ChunkMesh& mesh,
                      std::vector<uint32_t>& outLower, const std::vector<uint8_t>* corners = nullptr, bool atWalls = false) { // (corners: with pieces of unlike length, which points the ground is asked at)
    const double radius = terrain.radiusM();
    const double apronDown = cellSizeM * kApronDownCells + recessM;
    const double coarseWave = minWavelength * 2.0;
    const uint32_t firstSkirt = static_cast<uint32_t>(mesh.positions.size());
    outLower.clear();
    // Between two points on either side of a cliff the apron ran straight from the one's foot to the other's, ten metres in front of the wall, and stood there as a black spike as high as the
    // cliff (seen at 1.4 km, 29 December). Along a border that lies in the land whole, each point therefore hangs as low as the lower of its two neighbours, and reaches out the less the higher the wall is:
    // both tiles have the wall's own points there, and nothing has to be covered.
    std::vector<double> floors, reach;
    const auto next = [&](size_t i) { i += corners ? 1 : static_cast<size_t>(stride); while (corners && i < edge.size() && !(*corners)[i]) { ++i; } return i; };
    const auto outward = [&](uint32_t top, double share) {
        const Vec3d at = toDouble(mesh.positions[top]), up = radialDirs[top];
        const Vec3d out = at - up * dot(at, up);
        const double far = length(out);
        return normalized(mesh.origin + at + (far > 1.0e-6 ? out * (1.0 / far) : Vec3d{0.0, 0.0, 0.0}) * (outM * share));
    };
    for (size_t i = 0, last = 0; i < edge.size(); last = i, i = next(i)) {
        const auto wall = [&](size_t a, size_t b) { return std::fabs(static_cast<double>(mesh.heights[edge[a]]) - static_cast<double>(mesh.heights[edge[b]])); };
        const size_t after = next(i);
        const double high = atWalls ? std::max(wall(i, last), after < edge.size() ? wall(i, after) : 0.0) : 0.0;
        reach.push_back(std::clamp(cellSizeM / std::max(high, 0.001), 0.04, 1.0));
        floors.push_back(std::min(static_cast<double>(mesh.heights[edge[i]]), std::min(terrain.heightDrawn(outward(edge[i], 0.5 * reach.back()), coarseWave), terrain.heightDrawn(outward(edge[i], reach.back()), coarseWave))));
    }
    if (atWalls) {
        const std::vector<double> own(floors);
        for (size_t k = 0; k < own.size(); ++k) { floors[k] = std::min(own[k], std::min(own[k > 0 ? k - 1 : 0], own[std::min(k + 1, own.size() - 1)])); }
    }
    size_t corner = 0;
    for (size_t i = 0, last = 0; i < edge.size(); last = i, i = next(i)) {
        if (corners) { stride = std::max(1, static_cast<int>(i - last)); }
        const uint32_t top = edge[i];
        const Vec3d outDir = outward(top, reach[corner]);
        const double apronH = floors[corner++] - apronDown;
        const Vec3d lowered = outDir * (radius + apronH) - mesh.origin;
        // (It lies below the neighbour's ground. In the open country the edge's own light is near enough.)
        const Vec3d outNormal = terrain.nature() ? toDouble(mesh.normals[top]) : surfaceNormalAt(terrain, outDir, cellSizeM * 2.0, coarseWave);
        const Vec3d blendedNormal = normalized(toDouble(mesh.normals[top]) * 0.55 + outNormal * 0.45);
        if (stride > 1 && i > 0) {
            // Split the original apron on its chord as well. This avoids
            // six additional terrain probes for each inserted edge point.
            const Vec3d fromAt = toDouble(mesh.positions.back()), fromNormal = toDouble(mesh.normals.back()), fromDir = radialDirs.back();
            const float fromH = mesh.heights.back();
            for (int k = 1; k < stride; ++k) {
                const double q = static_cast<double>(k) / stride;
                const uint32_t above = edge[i - static_cast<size_t>(stride - k)];
                outLower.push_back(static_cast<uint32_t>(mesh.positions.size()));
                mesh.positions.push_back(toFloat(fromAt * (1. - q) + lowered * q));
                mesh.normals.push_back(toFloat(normalized(fromNormal * (1. - q) + blendedNormal * q)));
                mesh.heights.push_back(static_cast<float>((1. - q) * fromH + q * apronH));
                mesh.waters.push_back(mesh.waters[above]);
                mesh.masks.push_back(mesh.masks[above]);
                radialDirs.push_back(normalized(fromDir * (1. - q) + outDir * q));
            }
        }
        outLower.push_back(static_cast<uint32_t>(mesh.positions.size()));
        mesh.positions.push_back(toFloat(lowered));
        mesh.normals.push_back(toFloat(blendedNormal));
        mesh.heights.push_back(static_cast<float>(apronH));
        mesh.waters.push_back(mesh.waters[top]);
        mesh.masks.push_back(mesh.masks[top]);
        radialDirs.push_back(outDir);
    }
    for (uint32_t k = 0; k + 1 < static_cast<uint32_t>(edge.size()); ++k) {
        const uint32_t t0 = edge[k];
        const uint32_t t1 = edge[k + 1];
        const uint32_t b0 = firstSkirt + k;
        const uint32_t b1 = firstSkirt + k + 1;
        mesh.indices.push_back(t0);
        mesh.indices.push_back(b0);
        mesh.indices.push_back(b1);
        mesh.indices.push_back(t0);
        mesh.indices.push_back(b1);
        mesh.indices.push_back(t1);
    }
}

// Appends one skirt strip. edge lists the vertex indices it hangs from in counter-clockwise order
// around the chunk, which makes the strip face away from the chunk interior. Each new vertex is
// its top moved outM out from the chunk's middle (along the ground) and depthM down. The new
// vertices' indices are put in outLower (in the order of edge), and their "up" added to radialDirs.
void appendSkirtStrip(const std::vector<uint32_t>& edge, std::vector<Vec3d>& radialDirs, double outM, double depthM,
                      ChunkMesh& mesh, std::vector<uint32_t>& outLower) {
    const uint32_t firstSkirt = static_cast<uint32_t>(mesh.positions.size());
    outLower.clear();
    for (const uint32_t top : edge) {
        // (Positions are kept relative to the chunk's middle, so a position is also the way out from it.)
        const Vec3d at = toDouble(mesh.positions[top]);
        const Vec3d up = radialDirs[top];
        Vec3d out = at - up * dot(at, up);
        const double far = length(out);
        out = far > 1.0e-6 ? out * (1.0 / far) : Vec3d{0.0, 0.0, 0.0};
        const Vec3d lowered = at + out * outM - up * depthM;
        outLower.push_back(static_cast<uint32_t>(mesh.positions.size()));
        mesh.positions.push_back(toFloat(lowered));
        mesh.normals.push_back(mesh.normals[top]);
        mesh.heights.push_back(mesh.heights[top]);
        mesh.waters.push_back(mesh.waters[top]);
        mesh.masks.push_back(mesh.masks[top]);
        radialDirs.push_back(up);
    }
    for (uint32_t k = 0; k + 1 < static_cast<uint32_t>(edge.size()); ++k) {
        const uint32_t t0 = edge[k];
        const uint32_t t1 = edge[k + 1];
        const uint32_t b0 = firstSkirt + k;
        const uint32_t b1 = firstSkirt + k + 1;
        mesh.indices.push_back(t0);
        mesh.indices.push_back(b0);
        mesh.indices.push_back(b1);
        mesh.indices.push_back(t0);
        mesh.indices.push_back(b1);
        mesh.indices.push_back(t1);
    }
}

} // namespace

namespace {

// A wall narrower than a cell falls between the grid's corners: one stands on top, the next below, and the face breaks into
// tall teeth. Where the ground is that steep a corner takes the mean height of the ground around it (as an image does with an
// edge), so the wall becomes a slope two cells wide, which is the steepest thing a grid can draw straight.
// (Low steps count too: a ledge half a cell high that runs slantwise over the grid shows as a zigzag in its light and its snow.)
double tooSteep(double rise, double cellM) { return smoothstep(0.42, 0.85, rise / cellM); }

double meanHeight(const TerrainModel& terrain, const Vec3d& dir, const Vec3d& alongU, const Vec3d& alongV, double height, double wave) {
    static constexpr double kAt[8][2] = {{0.125, 0.375}, {-0.375, 0.125}, {-0.125, -0.375}, {0.375, -0.125}, {0.44, 0.44}, {-0.44, 0.44}, {-0.44, -0.44}, {0.44, -0.44}};
    double sum = height;
    for (const auto& at : kAt) { sum += terrain.heightDrawn(normalized(dir + alongU * at[0] + alongV * at[1]), wave); }
    return sum / 9.0;
}

// The ground at half steps of a grid, asked for once and then shared: a steep corner needs the eight points around it, and its
// neighbours need most of the same ones.
class HalfSteps {
public:
    HalfSteps(const TerrainModel& terrain, const NodeId& node, int cells, double wave)
        : terrain_(terrain), node_(node), area_(nodeBounds(node)), side_(2 * cells + 1), wave_(wave) {}
    double at(int x, int y) { // (in half cells)
        double& h = at0(x, y);
        if (std::isnan(h)) { h = terrain_.heightDrawn(faceUvToDirection(node_.face, area_.u0 + area_.size * x / (side_ - 1), area_.v0 + area_.size * y / (side_ - 1)), wave_); }
        return h;
    }
    void put(int x, int y, double h) { at0(x, y) = h; }
    double mean(int i, int j) { // over the cell around a corner of the grid
        const int x = 2 * i, y = 2 * j;
        return 0.25 * at(x, y) + 0.125 * (at(x - 1, y) + at(x + 1, y) + at(x, y - 1) + at(x, y + 1))
             + 0.0625 * (at(x - 1, y - 1) + at(x + 1, y - 1) + at(x - 1, y + 1) + at(x + 1, y + 1));
    }

private:
    double& at0(int x, int y) {
        if (known_.empty()) { known_.assign(static_cast<size_t>(side_) * static_cast<size_t>(side_), std::numeric_limits<double>::quiet_NaN()); }
        return known_[static_cast<size_t>(y) * static_cast<size_t>(side_) + static_cast<size_t>(x)];
    }
    const TerrainModel& terrain_;
    NodeId node_;
    NodeBounds area_;
    int side_;
    double wave_;
    std::vector<double> known_;
};

} // namespace

DrawnFace drawnFaceAt(const ChunkMesh& drawn, double u, double v) {
    DrawnFace face;
    const int side = static_cast<int>(std::lround(std::sqrt(static_cast<double>(drawn.surfaceVertexCount))));
    if (side < 2 || (drawn.broad.empty() && drawn.steep.empty())) { return face; }
    const double x = clampd(u, 0.0, 1.0) * (side - 1), y = clampd(v, 0.0, 1.0) * (side - 1);
    const int i = std::min(static_cast<int>(x), side - 2), j = std::min(static_cast<int>(y), side - 2);
    const double s = x - i, t = y - j;
    const auto between = [&](const std::vector<Vec3f>& of) {
        const auto at = [&](int a, int b) { return toDouble(of[static_cast<size_t>((j + b) * side + i + a)]); };
        return normalized((at(0, 0) * (1.0 - s) + at(1, 0) * s) * (1.0 - t) + (at(0, 1) * (1.0 - s) + at(1, 1) * s) * t);
    };
    if (!drawn.broad.empty()) { face.broad = between(drawn.broad); face.wide = 0.8 * (1.0 - smoothstep(3.0, 14.0, drawn.cellSizeM)); }
    if (drawn.steep.empty()) { face.normal = face.broad; return face; }
    face.normal = between(drawn.normals);
    const auto near = [&](int a, int b) { return static_cast<double>(drawn.steep[static_cast<size_t>((j + b) * side + i + a)]); };
    face.steep = (near(0, 0) * (1.0 - s) + near(1, 0) * s) * (1.0 - t) + (near(0, 1) * (1.0 - s) + near(1, 1) * s) * t;
    return face;
}

double chunkMinWavelengthM(const NodeId& node, double radiusM, int resolution) {
    // Two cells per wavelength is the finest a grid can carry.
    return 2.0 * nodeEdgeLengthM(node, radiusM) / static_cast<double>(resolution);
}

bool clearOfTowns(const TerrainModel& terrain, const NodeId& node) {
    const double width = nodeEdgeLengthM(node, terrain.radiusM());
    for (const TerrainModel::Site& site : terrain.sites()) {
        if (terrain.radiusM() * std::acos(std::clamp(dot(site.dir, nodeCenterDirection(node)), -1.0, 1.0)) < site.radiusM + site.blendM + site.terraceMaxReachM + 0.75 * width) { return false; }
    }
    return true;
}

namespace {
// The older land kept round settlements, seen from afar. The cures of the open country's ridges do not reach it: a mountain 5 km off was drawn up to 22 m lower
// than the one its trees were planted on. (Nothing here changes the land one walks on, nor a tile that a settlement's own ground reaches.)
bool olderFarLand(const TerrainModel& terrain, const NodeId& node) {
    const double width = nodeEdgeLengthM(node, terrain.radiusM());
    return terrain.nature() && terrain.nature()->midGrid > 0.0 && width > 330.0 && width < 7000.0 && terrain.wildAt(nodeCenterDirection(node)) < 1.0 && clearOfTowns(terrain, node);
}
} // namespace

double shownWavelengthM(const TerrainModel& terrain, const NodeId& node, int resolution) {
    return chunkMinWavelengthM(node, terrain.radiusM(), resolution) * (olderFarLand(terrain, node) ? 0.5 : 1.0);
}

double drawnLandM(const TerrainModel& terrain, const NodeId& tile, const ChunkMeshParams& plan, const Vec3d& unitDir) {
    const NodeBounds area = nodeBounds(tile);
    const FaceUv uv = directionToFaceUv(unitDir);
    const int n = plan.resolution;
    const double coarse = shownWavelengthM(terrain, tile, plan.strataEdge > 0 ? plan.strataEdge : n), cell = nodeEdgeLengthM(tile, terrain.radiusM()) / n;
    const double x = clampd((uv.u - area.u0) / area.size, 0.0, 1.0) * n, y = clampd((uv.v - area.v0) / area.size, 0.0, 1.0) * n;
    const int i = std::min(n - 1, static_cast<int>(x)), j = std::min(n - 1, static_cast<int>(y));
    const auto high = [&](int a, int b) {
        const bool middle = plan.strataEdge > 0 && a > 0 && b > 0 && a < n && b < n;
        return terrain.heightDrawn(faceUvToDirection(tile.face, area.u0 + area.size * a / n, area.v0 + area.size * b / n), middle ? cell : coarse); };
    return lerpd(lerpd(high(i, j), high(i + 1, j), x - i), lerpd(high(i, j + 1), high(i + 1, j + 1), x - i), y - j);
}

int landscapeResolution(const TerrainModel& terrain, const NodeId& node) {
    const int base = ChunkMeshParams{}.resolution;
    const double width = nodeEdgeLengthM(node, terrain.radiusM());
    // Keep the collision grid close to the pilot and avoid spending
    // geometry on spherical curvature at orbital scales.
    const bool finer = width >= 1100. && width < 2250. && terrain.nature() && terrain.nature()->midGrid > 0.0 && terrain.wildAt(nodeCenterDirection(node)) >= 1.0;
    const bool older = !finer && width >= 1100. && width < 4500. && olderFarLand(terrain, node);
    if ((width < 2250. && !finer && !older) || width > 52000. || (!terrain.params().living && !terrain.nature())) return base;
    const NodeBounds bounds = nodeBounds(node);
    // The open country has one fineness for all of a size: where a plain with 32 pieces to a border met a mountain with 64, the border
    // of each showed another ridge, and a step of 30 to 170 m stood between them. (Only the open sea keeps to the few.)
    if (older || (terrain.nature() && terrain.wildAt(nodeCenterDirection(node)) >= 1.0)) {
        for (int k = 0; k < 9; ++k) {
            if (!terrain.sampleAt(faceUvToDirection(node.face, bounds.u0 + 0.5 * (k % 3) * bounds.size, bounds.v0 + 0.5 * (k / 3) * bounds.size), 2. * width / base).underWater()) { return 2 * base; }
        }
        return base;
    }
    const double wave = 2. * width / base;
    double lo = 1.e10, hi = -1.e10, ridges = 0.;
    unsigned dry = 0;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            const Vec3d at = faceUvToDirection(node.face, bounds.u0 + (.1 + .4*x)*bounds.size,
                                               bounds.v0 + (.1 + .4*y)*bounds.size);
            const TerrainSample sample = terrain.sampleAt(at, wave);
            if (sample.underWater()) continue;
            ++dry;
            lo = std::min(lo, sample.heightM);
            hi = std::max(hi, sample.heightM);
            ridges = std::max(ridges, sample.mountain);
        }
    }
    if (dry < 2) return base;
    const double span = hi - lo;
    const double needed = std::min(1740., width * .196);
    return (span > needed || (ridges > .56 && span > needed * .56)) ? 2*base : base;
}

ChunkMeshParams strataLandscape(const TerrainModel& terrain, const NodeId& node) {
    ChunkMeshParams plan{landscapeResolution(terrain, node), true};
    const auto kind = terrain.params().terrainKind;
    const bool desert = kind == EPlanetTerrainKind::Desert;
    if ((!desert && kind != EPlanetTerrainKind::Earthlike) || !terrain.hasActiveStamps()) return plan;
    const double width = nodeEdgeLengthM(node, terrain.radiusM());
    // Keep the walking and collision grids, far shells and orbital mesh unchanged.
    if (width < 70. || width > 8200.) return plan;

    // Open country: the drawn face must lie close to the rocks set in it, and towers and walls a kilometre off need
    // cells of a few metres, or they are drawn as pointed hats. Eight probes a side find a tower a tenth of a patch wide.
    const bool plain = plan.resolution == 32 || width < 2250.; // (64 for a tile of 1.5 km with NatureParams::midGrid)
    if (terrain.nature() && width > 140. && width < 4200. && plain && terrain.wildAt(nodeCenterDirection(node)) >= 1.0) {
        constexpr int many = 9;
        const NodeBounds area = nodeBounds(node);
        double h[many * many], most = 0.0;
        for (int k = 0; k < many * many; ++k) {
            const int i = k % many, j = k / many;
            h[k] = terrain.heightAt(faceUvToDirection(node.face, area.u0 + i * area.size / (many - 1), area.v0 + j * area.size / (many - 1)), width / 64.);
            if (i) { most = std::max(most, std::abs(h[k] - h[k - 1])); }
            if (j) { most = std::max(most, std::abs(h[k] - h[k - many])); }
        }
        const double lean = most * (many - 1) / width;
        if (lean > 0.45) { return ChunkMeshParams{lean > 0.85 && width < 2100. && terrain.nature()->rockWalls <= 0.0 ? 128 : 64, true, width < 2250. ? plan.resolution : 32}; } // (with a rock skin the land itself is not seen there)
    }

    // A tidal flat is all creeks and pools a few metres wide and a foot deep. On the common grid none of them could be held: kilometres of bare brown lay
    // there, and what water was left in them stood in polygons.
    if (terrain.nature() && terrain.nature()->shores > 0.0 && terrain.nature()->sea && width < 2300. && plain && terrain.wildAt(nodeCenterDirection(node)) >= 1.0) {
        const NodeBounds area = nodeBounds(node);
        for (int k = 0; k < 9; ++k) {
            const Vec3d at = faceUvToDirection(node.face, area.u0 + (0.1 + 0.4 * (k % 3)) * area.size, area.v0 + (0.1 + 0.4 * (k / 3)) * area.size);
            const double high = terrain.heightAt(at, width / 16.);
            if (high > -2.5 && high < 1.6 && terrain.shelterAt(at) > 0.25) { return ChunkMeshParams{width < 160. ? 64 : 128, true, plan.resolution}; }
        }
    }

    // At most 16 probes per node, always at the same planet addresses. Slope
    // across a quarter of the tile identifies a sustained wall or a high spur.
    // The shorter scarps in the sedimentary basin have gentler mean slopes.
    constexpr int count = 4;
    const NodeBounds bounds = nodeBounds(node);
    double heights[count * count]{};
    double rise = 0.;
    int dry = 0;
    for (int j = 0; j < count; ++j) {
        for (int i = 0; i < count; ++i) {
            const Vec3d at = faceUvToDirection(node.face, bounds.u0 + (i + .5) * bounds.size / count,
                                               bounds.v0 + (j + .5) * bounds.size / count);
            const TerrainSample sample = terrain.sampleAt(at, width / 32.);
            if (sample.heightM > 100. && !sample.underWater() && sample.stampWeight > .3f) ++dry;
            const int k = i + j * count;
            heights[k] = sample.heightM;
            if (i) rise = std::max(rise, std::abs(heights[k] - heights[k - 1]));
            if (j) rise = std::max(rise, std::abs(heights[k] - heights[k - count]));
        }
    }
    const double grade = rise * count / width;
    if (dry < 3 || grade <= (desert ? .37 : .47)) return plan;
    // Keep the same grid on broad faces, with one less octave of prefilter.
    // Only the strongest near walls can take one more subdivision. The
    // perimeter and apron retain their original footprint in both cases.
    plan.strataEdge = plan.resolution;
    if (plan.resolution == 32 && width >= 500. && width <= 2100. && grade > (desert ? 1.04 : 1.35)) {
        plan.resolution = 64;
    }
    return plan;
}

namespace {

void initDetail(const NodeId& node, int size, bool emitErosion, ChunkDetail& outDetail) {
    outDetail.size = size;
    outDetail.up = nodeCenterDirection(node);
    const Vec3d pole = std::fabs(outDetail.up.z) < 0.999 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    outDetail.east = normalized(cross(pole, outDetail.up));
    outDetail.north = cross(outDetail.up, outDetail.east);
    outDetail.texels.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
    outDetail.erosionTexels.resize(emitErosion ? outDetail.texels.size() : 0);
    outDetail.ground.resize(outDetail.keepGround ? outDetail.texels.size() / 4 : 0);
    outDetail.facings.resize(outDetail.ground.size());
}

uint8_t detailByte(double v) {
    return static_cast<uint8_t>(clampd(std::round(v), 0., 255.));
}

} // namespace

int chunkDetailResolution(const NodeId& node, double radiusM, const ChunkMeshParams& params) {
    // Refining the interior of a steep tile must not halve the resolution
    // of its erosion and normal survey. Match the original edge spacing.
    int cells = params.strataEdge > 0 ? params.strataEdge : params.resolution;
    if (nodeEdgeLengthM(node, radiusM) < 2250.0) { cells = std::min(cells, 32); } // (more points to a border of these are no reason for fewer in the picture)
    return nodeEdgeLengthM(node, radiusM) < 25.0 * cells ? 64 : 128;
}

namespace {
// Corners of the finest patches, kept for everything that stands on them. Eleven kinds of plant ask for the same piece of ground, each on its own thread, and
// most of them close to the eye, where the patch itself has just been built.
struct DrawnPatch { const void* terrain = nullptr; uint64_t node = 0, land = 0; int cells = 0; std::vector<float> height; std::vector<uint8_t> wet; };
constexpr size_t kDrawnKept = 1024; // (5 MB)
std::mutex drawnLock;
std::shared_ptr<const DrawnPatch>* drawnPatches() { static std::unique_ptr<std::shared_ptr<const DrawnPatch>[]> all(new std::shared_ptr<const DrawnPatch>[kDrawnKept]); return all.get(); }
int finestLevel(const TerrainModel& t) { return levelForEdgeLength(t.radiusM(), t.params().finestTileM); } // (as the game's finest patch: PlanetActor.cpp, MaxLevel)

std::shared_ptr<const DrawnPatch> keepDrawn(const TerrainModel& terrain, const ChunkMesh& mesh, int cells) {
    auto one = std::make_shared<DrawnPatch>();
    const size_t count = static_cast<size_t>(cells + 1) * static_cast<size_t>(cells + 1);
    one->terrain = &terrain; one->node = packNodeId(mesh.node); one->land = terrain.landSerial(); one->cells = cells;
    one->height.assign(mesh.heights.begin(), mesh.heights.begin() + static_cast<std::ptrdiff_t>(count)); one->wet.resize(count);
    for (size_t k = 0; k < count; ++k) { one->wet[k] = mesh.waters[k] > mesh.heights[k] - 0.20f; }
    const std::lock_guard<std::mutex> hold(drawnLock);
    drawnPatches()[mix64(one->node) % kDrawnKept] = one;
    return one;
}
} // namespace

void buildChunkMesh(const TerrainModel& terrain, const NodeId& node, const ChunkMeshParams& params,
                    ChunkMesh& outMesh) {
    const int n = params.resolution;
    const int samplesPerSide = n + 1;
    const double radius = terrain.radiusM();
    const NodeBounds bounds = nodeBounds(node);
    const double cellUv = bounds.size / static_cast<double>(n);
    const bool strata = params.strataEdge > 0 && (params.strataEdge == n || params.strataEdge * 2 == n || params.strataEdge * 4 == n);
    const int edgeCells = strata ? params.strataEdge : n;
    const bool split = edgeCells != n;
    const int stride = n / edgeCells; // this many cells of the middle to one of the edge
    const double edgeStep = nodeEdgeLengthM(node, radius) / static_cast<double>(edgeCells);
    const double minWavelength = shownWavelengthM(terrain, node, edgeCells);
    // Each size of patch used to ask for its border at the fineness of its own edge. A gorge or a crest that the larger of two neighbours
    // could not carry was gone from its border and still in the other's: slits of 30 to 60 m stood open in the mountains two kilometres
    // off. In the open country the border therefore asks nearly the same question, whatever the size of the patch: at 9 m, and at rather less
    // than half the distance between its points where that is more. (Finer, and it is chance which gully a point hits: rows of teeth.
    // Coarser, and neighbours of two sizes part again. Measured both ways: Tools/planet_lab/more/gap.cpp and check_jagged.sh.)
    const bool sharedRim = params.sharedEdge && terrain.nature();
    int dense = 1; // points of the border to one of its land
    bool whole = false, bare = false, older = false, broadTile = false; // (bare: every point of the border lies in the land itself, for all sizes the same; evened out over each size's own step they stood 11 m apart where a border crosses a cliff)
    // (A tile that may carry a rock skin keeps its plain border: the skin counts the points. Larger ones carry none: buildCliffSkin.)
    if (sharedRim && terrain.nature()->wholeBorders > 0.0 && (terrain.nature()->rockWalls <= 0.0 || (terrain.nature()->wallBorders > 0.0 && nodeEdgeLengthM(node, radius) > 4200.0))) {
        const double width = nodeEdgeLengthM(node, radius), cell = width / n;
        dense = width > 7000.0 ? 1 : cell > 40.0 ? 4 : cell > 18.0 ? 2 : 1; // (so that its points lie 12 m apart; those of tiles smaller than 700 m do already)
        broadTile = terrain.nature()->wideBorders > 0.0 && width > 7000.0 && width < 60000.0; // (those from 12 to 49 km: cut on demand, below, and asked at 48 m: at 9 m one of them cost 300 ms, for a gain nobody sees from there)
        bare = width < 7000.0 || broadTile;
        for (int k = 0; bare && !older && k < 9; ++k) { if (terrain.wildAt(faceUvToDirection(node.face, bounds.u0 + bounds.size * 0.5 * (k % 3), bounds.v0 + bounds.size * 0.5 * (k / 3))) < 1.0) { older = true; } }
        // The older land that is kept round settlements, too (walls of 55 m stood in the mountains round the first valley), but no tile that a settlement's
        // own ground reaches, and none of the small ones, which are the land one stands on.
        if (older) {
            // (wholeBorders 2: all but the finest, 24 m wide, which alone are walked on. At a cliff a tile of 200 m stood beside one of 50 m with a slit as high as the wall.)
            bare = width > (terrain.nature()->wholeBorders > 1.5 ? 40.0 : 330.0) && clearOfTowns(terrain, node);
            if (!bare) { dense = 1; }
        }
        whole = bare && cell > (terrain.nature()->wholeBorders > 1.5 ? 1.0 : 4.0);
    }
    // (The older land is smooth between its cliffs, so there the common question is asked at 3 m and no teeth come of it; small tiles then agree as well.)
    const double sharedM = std::min(minWavelength, broadTile ? 48.0 : bare ? (older && terrain.nature()->wholeBorders > 1.5 ? 3.0 : 9.0) : std::max(9.0, params.sharedEdgeShare * edgeStep)), rimStep = sharedRim ? std::min(edgeStep, sharedM) : edgeStep;
    const auto rimWave = [&](const Vec3d& dir) { return bare ? sharedM : sharedRim ? lerpd(minWavelength, sharedM, saturate(terrain.wildAt(dir))) : minWavelength; };

    outMesh.node = node;
    outMesh.positions.clear();
    outMesh.normals.clear();
    outMesh.heights.clear();
    outMesh.waters.clear();
    outMesh.masks.clear();
    outMesh.steep.clear();
    outMesh.broad.clear();
    outMesh.land.clear();
    outMesh.places.clear();
    const bool retainErosion = terrain.hasActiveStamps();
    const size_t grid = static_cast<size_t>(n + 1);
    outMesh.masks.reserve(grid * (grid + (params.skirts ? 8 : 0)));
    outMesh.indices.clear();
    outMesh.cellSizeM = nodeEdgeLengthM(node, radius) / static_cast<double>(n);

    const Vec3d centerDir = nodeCenterDirection(node);
    outMesh.origin = centerDir * (radius + terrain.heightDrawn(centerDir, minWavelength));

    // Where a fine middle meets its coarse edge within a few cells, the two ground heights differ by metres and the seam stands
    // up as a row of teeth. In the open country the coarse ground is therefore carried on inward from the edge, and the fine one
    // comes in over the next few of its cells. (Older places keep their ground, so the whole patch must lie clear of them.)
    bool calmRim = split && params.calmEdge && terrain.nature();
    for (int k = 0; calmRim && k < 9; ++k) {
        calmRim = terrain.wildAt(faceUvToDirection(node.face, bounds.u0 + bounds.size * 0.5 * (k % 3), bounds.v0 + bounds.size * 0.5 * (k / 3))) >= 1.0;
    }
    const bool keep = outMesh.keepSamples && calmRim && n >= 128;
    outMesh.samples.clear();
    if (keep) { outMesh.samples.reserve(static_cast<size_t>(samplesPerSide) * static_cast<size_t>(samplesPerSide)); }
    const auto fromRim = [n](int i, int j) { return std::min(std::min(i, n - i), std::min(j, n - j)); };

    // Border normals have their own tangent-space probes. Interior normals
    // only read neighbours inside the grid, including its outer edge.
    std::vector<Vec3d> samples(static_cast<size_t>(samplesPerSide) * static_cast<size_t>(samplesPerSide));
    std::vector<double> sampleHeights(samples.size());
    std::vector<float> sampleWaters(samples.size());
    std::vector<Vec3d> sampleDirs(samples.size());
    // A river too narrow for the coarse edge is let go there (riverCarried), while the middle still carries it: every edge it crossed stood
    // across the water as a dam, a hundred metres thick. Along such a river the fine ground therefore reaches to the very edge.
    // The same where the edge does carry it, but with points farther apart than the river is wide.
    // (Two fine patches agree on it; a coarser neighbour lies higher, and its skirt closes the step.)
    std::vector<float> channel, edgeHeights;
    const auto channelAt = [&](const TerrainSample& s) { return s.riverHalfM > 0.0 && s.riverPlainHalfM > 0.0 && (riverCarried(s.riverPlainHalfM, sharedRim ? sharedM : minWavelength) < 1.0 || s.riverHalfM < 1.6 * outMesh.cellSizeM * stride)
        ? (1.0 - smoothstep(s.riverHalfM + 6.0, s.riverHalfM + 24.0, s.riverMiddleM)) * riverCarried(s.riverPlainHalfM, outMesh.cellSizeM) : 0.0; };
    const auto sampleIndex = [samplesPerSide](int i, int j) {
        return static_cast<size_t>(j) * static_cast<size_t>(samplesPerSide) + static_cast<size_t>(i);
    };
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const double u = bounds.u0 + cellUv * static_cast<double>(i);
            const double v = bounds.v0 + cellUv * static_cast<double>(j);
            const Vec3d dir = faceUvToDirection(node.face, u, v);
            // The averaged height mips and the triangles both smooth
            // relief. Keep the original filter at the boundary. In the
            // interior the stamp footprint contracts to half a cell.
            double wave = minWavelength;
            if (strata) {
                const int rim = std::min(std::min(i, n-i), std::min(j, n-j));
                wave = lerpd(minWavelength, outMesh.cellSizeM, calmRim ? (rim > 0 ? 1.0 : 0.0) : smoothstep(0., split ? 1.5 * stride : 2., rim));
            }
            if (sharedRim && fromRim(i, j) == 0) { wave = rimWave(dir); }
            const TerrainSample sample = terrain.sampleDrawn(dir, wave);
            if (keep) { outMesh.samples.push_back(sample); }
            const double h = sample.heightM;
            const size_t idx = sampleIndex(i, j);
            sampleDirs[idx] = dir;
            sampleHeights[idx] = h;
            sampleWaters[idx] = static_cast<float>(sample.waterHeightM);
            if (calmRim) {
                if (const double open = channelAt(sample); open > 0.0) {
                    if (channel.empty()) { channel.assign(samples.size(), 0.0f); edgeHeights.assign(samples.size(), 0.0f); }
                    channel[idx] = static_cast<float>(open);
                    if (fromRim(i, j) == 0) { const TerrainSample close = terrain.sampleDrawn(dir, outMesh.cellSizeM); edgeHeights[idx] = static_cast<float>(close.heightM); sampleWaters[idx] = static_cast<float>(close.waterHeightM); }
                }
            }
            SurfaceMasks mask;
            mask.mountain = static_cast<float>(sample.mountain);
            mask.riverDistanceM = static_cast<float>(sample.riverDistanceM);
            if (retainErosion) {
                mask.stampWeight = sample.stampWeight;
                mask.flow = detailByte(sample.flowMask*255.);
                mask.talus = detailByte(sample.talusMask*255.);
                mask.wear = detailByte(sample.wearMask*255.);
                mask.strata = detailByte(sample.strataMask*255.);
            }
            outMesh.masks.push_back(mask);
            samples[idx] = dir * (radius + h);
        }
    }
    std::vector<Vec3d> rimNormals; // asked for already while looking for steep ground
    // (Only in the open country: the ground around the older places stays as it was, corner by corner.)
    if (terrain.nature() && outMesh.cellSizeM < 400.0) {
        std::vector<double> share(samples.size(), 0.0);
        rimNormals.resize(samples.size());
        const std::vector<double> raw(sampleHeights);
        bool any = false;
        for (int j = 0; j <= n; ++j) {
            for (int i = 0; i <= n; ++i) {
                const size_t idx = sampleIndex(i, j);
                const int ring = fromRim(i, j);
                const bool rim = ring == 0;
                if (rim) {
                    // Both sides of a border must agree, so it asks around itself and not along either grid.
                    if (split && (i + j) % stride != 0) { continue; }
                    const Vec3d& dir = sampleDirs[idx];
                    double around[4], rise = 0.0, sum = 0.0;
                    const double rimM = rimWave(dir); // (one step to look around for all sizes as well)
                    rimNormals[idx] = surfaceNormalAt(terrain, dir, rimStep, rimM, around);
                    // (Its light, though, is that of the cells beside it, or the border of a far patch draws a line.)
                    if (outMesh.cellSizeM > 1.5 * rimStep) { const double cell = std::min(edgeStep, outMesh.cellSizeM); rimNormals[idx] = surfaceNormalAt(terrain, dir, cell, lerpd(minWavelength, cell, saturate(terrain.wildAt(dir)))); }
                    for (const double h : around) { rise = std::max(rise, std::fabs(h - sampleHeights[idx])); sum += h; }
                    const Vec3d side = normalized(cross(std::fabs(dir.z) < 0.999 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0), dir)), ahead = cross(dir, side);
                    const double q = rimStep / radius;
                    const double w = bare ? 0.0 : tooSteep(rise, rimStep) * terrain.wildAt(dir);
                    if (w > 0.0) { sampleHeights[idx] = lerpd(sampleHeights[idx], 0.5 * meanHeight(terrain, dir, side * q, ahead * q, sampleHeights[idx], rimM) + 0.125 * sum, w); share[idx] = -1.0; any = true; }
                    continue;
                }
                double rise = 0.0;
                for (int b = -1; b <= 1; ++b) { for (int a = -1; a <= 1; ++a) { rise = std::max(rise, std::fabs(raw[sampleIndex(i + a, j + b)] - raw[idx])); } }
                const double w = tooSteep(rise, outMesh.cellSizeM);
                // (The bed of a river that reaches the edge stays as it is: averaged with the edge's bank it would be dammed again. Its dry banks are
                // averaged like any ground: left out, a wall over the river stood in teeth.)
                if (w > 0.0) { share[idx] = w * terrain.wildAt(sampleDirs[idx]) * (channel.empty() || static_cast<double>(sampleWaters[idx]) <= raw[idx] ? 1.0 : 1.0 - static_cast<double>(channel[idx])); any = any || share[idx] > 0.0; }
            }
        }
        if (any) {
            std::vector<double> mean(sampleHeights);
            HalfSteps ground(terrain, node, n, outMesh.cellSizeM);
            for (int j = 1; j < n; ++j) {
                for (int i = 1; i < n; ++i) {
                    const size_t idx = sampleIndex(i, j);
                    if (share[idx] <= 0.0) { continue; }
                    // On a slope the corners already known are enough. A wall is narrower than their step, and so is a ridge for the
                    // great far patches: there the ground in between is asked for too.
                    double rise = 0.0;
                    for (const size_t other : {idx - 1, idx + 1, idx - grid, idx + grid}) { rise = std::max(rise, std::fabs(raw[other] - raw[idx])); }
                    if (outMesh.cellSizeM < 60.0 && rise < 1.3 * outMesh.cellSizeM) {
                        mean[idx] = 0.25 * raw[idx] + 0.125 * (raw[idx - 1] + raw[idx + 1] + raw[idx - grid] + raw[idx + grid])
                                  + 0.0625 * (raw[idx - grid - 1] + raw[idx - grid + 1] + raw[idx + grid - 1] + raw[idx + grid + 1]);
                        continue;
                    }
                    ground.put(2 * i, 2 * j, raw[idx]);
                    mean[idx] = ground.mean(i, j);
                }
            }
            for (int j = 1; j < n; ++j) {
                for (int i = 1; i < n; ++i) {
                    const size_t idx = sampleIndex(i, j);
                    if (share[idx] <= 0.0) { continue; }
                    const double around = 0.25 * mean[idx] + 0.125 * (mean[idx - 1] + mean[idx + 1] + mean[idx - grid] + mean[idx + grid])
                                        + 0.0625 * (mean[idx - grid - 1] + mean[idx - grid + 1] + mean[idx + grid - 1] + mean[idx + grid + 1]);
                    sampleHeights[idx] = lerpd(sampleHeights[idx], around, share[idx]);
                }
            }
            for (size_t idx = 0; idx < samples.size(); ++idx) { if (share[idx] != 0.0) { samples[idx] = sampleDirs[idx] * (radius + sampleHeights[idx]); } }
        }
    }

    // A great patch smooths its land to its cells, its border does not: that one row stood up as a line across the mountain, with snow of
    // its own along it. What the border has more or less than its land runs out inward over a few cells.
    if (sharedRim && !split && minWavelength > 2.5 * sharedM) {
        std::vector<double> more[4]; // left, right, lower and upper border
        for (int s = 0; s < 4; ++s) {
            for (int k = 0; k <= n; ++k) {
                const size_t idx = s == 0 ? sampleIndex(0, k) : s == 1 ? sampleIndex(n, k) : s == 2 ? sampleIndex(k, 0) : sampleIndex(k, n);
                more[s].push_back(sampleHeights[idx] - terrain.heightDrawn(sampleDirs[idx], minWavelength));
            }
        }
        // (A bare border is as rough as the land, and its ups and downs stood as rows of teeth on the cells beside it. Only the calm part of the difference runs inward.)
        for (int turn = 0; bare && turn < 6; ++turn) {
            for (std::vector<double>& side : more) { const std::vector<double> was(side); for (size_t k = 1; k + 1 < side.size(); ++k) { side[k] = 0.25 * (was[k - 1] + 2.0 * was[k] + was[k + 1]); } }
        }
        const auto share = [](int cellsIn) { return 1.0 - smoothstep(0.0, 6.0, cellsIn); };
        for (int j = 1; j < n; ++j) {
            for (int i = 1; i < n; ++i) {
                if (fromRim(i, j) >= 6) { continue; }
                const size_t idx = sampleIndex(i, j);
                if (sampleWaters[idx] > sampleHeights[idx] - 6.0) { continue; }
                const size_t x = static_cast<size_t>(i), y = static_cast<size_t>(j);
                const double l = share(i), r = share(n - i), b = share(j), u = share(n - j);
                const double sides = l * more[0][y] + r * more[1][y] + b * more[2][x] + u * more[3][x];
                const double corners = l * b * more[0][0] + l * u * more[0][static_cast<size_t>(n)] + r * b * more[1][0] + r * u * more[1][static_cast<size_t>(n)];
                sampleHeights[idx] += (sides - corners) * (bare ? 1.0 : saturate(terrain.wildAt(sampleDirs[idx])));
                samples[idx] = sampleDirs[idx] * (radius + sampleHeights[idx]);
            }
        }
    }

    // (With a bare border nothing has to be carried over: every point of it lies in the land, as the middle does.)
    if (split && !bare) {
        // Each odd perimeter sample lies on the original triangle edge.
        // This works independently of the adjacent terrain LOD and across
        // cube faces. Even samples use exactly the original directions.
        const auto chord = [&](int k, size_t mid, size_t offset) {
            const int past = k % stride;
            const size_t a = mid - offset * static_cast<size_t>(past), b = a + offset * static_cast<size_t>(stride);
            const double s = static_cast<double>(past) / stride;
            samples[mid] = samples[a] * (1. - s) + samples[b] * s;
            sampleHeights[mid] = (1. - s) * sampleHeights[a] + s * sampleHeights[b];
        };
        for (int k = 1; k < n; ++k) {
            if (k % stride == 0) { continue; }
            chord(k, sampleIndex(k, 0), 1);
            chord(k, sampleIndex(k, n), 1);
            chord(k, sampleIndex(0, k), grid);
            chord(k, sampleIndex(n, k), grid);
        }
        // (A shared border lies in the fine ground itself: only its straight pieces have to be met, within two of its cells.)
        const int band = (sharedRim ? 2 : 5) * stride; // cells from the edge to where the fine ground is alone
        std::vector<Vec3d> broad;
        std::vector<double> broadHeights;
        if (calmRim) {
            broad = samples; broadHeights = sampleHeights;
            HalfSteps coarse(terrain, node, edgeCells, minWavelength);
            for (int j = stride; !sharedRim && j < n; j += stride) {
                for (int i = stride; i < n; i += stride) {
                    if (fromRim(i, j) > band) { continue; }
                    // (As the edge itself: averaged where it is too steep for the coarse grid.)
                    const size_t idx = sampleIndex(i, j);
                    const Vec3d& dir = sampleDirs[idx];
                    const int x = 2 * (i / stride), y = 2 * (j / stride);
                    double h = coarse.at(x, y), rise = 0.0;
                    for (const double other : {coarse.at(x - 2, y), coarse.at(x + 2, y), coarse.at(x, y - 2), coarse.at(x, y + 2)}) { rise = std::max(rise, std::fabs(other - h)); }
                    if (const double w = tooSteep(rise, edgeStep); w > 0.0) { h = lerpd(h, coarse.mean(x / 2, y / 2), w); }
                    broadHeights[idx] = h; broad[idx] = dir * (radius + h);
                }
            }
        }
        for (int j = 1; calmRim && j < n; ++j) {
            for (int i = 1; i < n; ++i) {
                const double fine = std::max(smoothstep(0.0, static_cast<double>(band - stride), fromRim(i, j)), channel.empty() ? 0.0 : static_cast<double>(channel[sampleIndex(i, j)]));
                if (fine >= 1.0) { continue; }
                const int a = std::min(i / stride, edgeCells - 1) * stride, b = std::min(j / stride, edgeCells - 1) * stride;
                const double s = static_cast<double>(i - a) / stride, q = static_cast<double>(j - b) / stride;
                const size_t c00 = sampleIndex(a, b), c10 = sampleIndex(a + stride, b), c01 = sampleIndex(a, b + stride), c11 = sampleIndex(a + stride, b + stride), idx = sampleIndex(i, j);
                const Vec3d at = (broad[c00] * (1. - s) + broad[c10] * s) * (1. - q) + (broad[c01] * (1. - s) + broad[c11] * s) * q;
                const double h = (broadHeights[c00] * (1. - s) + broadHeights[c10] * s) * (1. - q) + (broadHeights[c01] * (1. - s) + broadHeights[c11] * s) * q;
                samples[idx] = at * (1.0 - fine) + samples[idx] * fine;
                sampleHeights[idx] = lerpd(h, sampleHeights[idx], fine);
            }
        }
        // (Last, since the ground beside it is laid from the edge's coarse heights.)
        for (size_t idx = 0; idx < channel.size(); ++idx) {
            if (channel[idx] <= 0.0f || fromRim(static_cast<int>(idx % grid), static_cast<int>(idx / grid)) != 0) { continue; }
            sampleHeights[idx] = lerpd(sampleHeights[idx], static_cast<double>(edgeHeights[idx]), static_cast<double>(channel[idx]));
            samples[idx] = sampleDirs[idx] * (radius + sampleHeights[idx]);
        }
    }

    if (params.heightsOnly) {
        for (size_t idx = 0; idx < samples.size(); ++idx) { outMesh.heights.push_back(static_cast<float>(sampleHeights[idx])); outMesh.waters.push_back(sampleWaters[idx]); }
        outMesh.surfaceVertexCount = static_cast<uint32_t>(samples.size());
        return;
    }

    const uint32_t vertsPerSide = static_cast<uint32_t>(n + 1);
    const size_t surfaceVertices = static_cast<size_t>(vertsPerSide) * static_cast<size_t>(vertsPerSide);
    const size_t vertexCapacity = surfaceVertices + (params.skirts ? 8 * grid : 0);
    outMesh.positions.reserve(vertexCapacity);
    outMesh.normals.reserve(outMesh.positions.capacity());
    outMesh.heights.reserve(outMesh.positions.capacity());
    outMesh.waters.reserve(outMesh.positions.capacity());

    std::vector<Vec3d> radialDirs;
    radialDirs.reserve(vertexCapacity);

    double maxDistSq = 0.0;
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            const size_t idx = sampleIndex(i, j);
            const Vec3d local = samples[idx] - outMesh.origin;
            const bool isBorder = (i == 0 || i == n || j == 0 || j == n);
            Vec3d normal;
            if (split && isBorder && (i+j)%stride != 0) {
                // Filled from the final original edge normals below.
                normal = sampleDirs[idx];
            } else if (isBorder) {
                // Consistent face-independent tangent-frame gradient along chunk boundaries, softly
                // blended with the coarser LOD gradient so adjacent chunks across cube-face edges
                // and LOD transitions meet without lighting crease seams.
                const Vec3d fineN = rimNormals.empty() ? surfaceNormalAt(terrain, sampleDirs[idx], rimStep, rimWave(sampleDirs[idx])) : rimNormals[idx];
                if (node.level > 0) {
                    const Vec3d coarseN = surfaceNormalAt(terrain, sampleDirs[idx], edgeStep * 2.0, minWavelength * 2.0);
                    normal = normalized(fineN * 0.65 + coarseN * 0.35);
                } else {
                    normal = fineN;
                }
            } else {
                const Vec3d du = samples[sampleIndex(i + 1, j)] - samples[sampleIndex(i - 1, j)];
                const Vec3d dv = samples[sampleIndex(i, j + 1)] - samples[sampleIndex(i, j - 1)];
                normal = normalized(cross(du, dv));
            }
            outMesh.positions.push_back(toFloat(local));
            outMesh.normals.push_back(toFloat(normal));
            outMesh.heights.push_back(static_cast<float>(sampleHeights[idx]));
            outMesh.waters.push_back(sampleWaters[idx]);
            radialDirs.push_back(sampleDirs[idx]);
            const double distSq = dot(local, local);
            if (distSq > maxDistSq) {
                maxDistSq = distSq;
            }
        }
    }
    if (split) {
        const auto blend = [&](int k, size_t mid, size_t offset) {
            auto& normals = outMesh.normals;
            const int past = k % stride;
            const size_t a = mid - offset * static_cast<size_t>(past), b = a + offset * static_cast<size_t>(stride);
            normals[mid] = toFloat(normalized(toDouble(normals[a]) * (stride - past) + toDouble(normals[b]) * past));
        };
        for (int k = 1; k < n; ++k) {
            if (k % stride == 0) { continue; }
            blend(k, sampleIndex(k, 0), 1);
            blend(k, sampleIndex(k, n), 1);
            blend(k, sampleIndex(0, k), grid);
            blend(k, sampleIndex(n, k), grid);
        }
    }
    outMesh.surfaceVertexCount = static_cast<uint32_t>(outMesh.positions.size());
    if (terrain.nature() && !strata && params.sharedEdge && node.level == finestLevel(terrain) && terrain.wildAt(centerDir) >= 1.0) { keepDrawn(terrain, outMesh, n); }
    if (terrain.nature() && terrain.lifeAt(node.level > 3 ? nodeCenterDirection(node) : sampleDirs[0]) > 0.0) {
        // (Twice the mean over a square: as smooth as a bell, and no direction of the grid stands out.)
        const int wide = static_cast<int>(clampd(std::lround(1.2 / outMesh.cellSizeM), 1.0, 3.0));
        outMesh.broad = outMesh.normals;
        std::vector<Vec3f> was;
        for (int pass = 0; pass < 4; ++pass) {
            was = outMesh.broad;
            for (int j = 0; j <= n; ++j) {
                for (int i = 0; i <= n; ++i) {
                    Vec3d sum;
                    for (int k = -wide; k <= wide; ++k) {
                        const int a = pass & 1 ? i : std::clamp(i + k, 0, n), b = pass & 1 ? std::clamp(j + k, 0, n) : j;
                        sum = sum + toDouble(was[sampleIndex(a, b)]);
                    }
                    outMesh.broad[sampleIndex(i, j)] = toFloat(normalized(sum));
                }
            }
        }
    }
    if (terrain.nature()) {
        // The corners of a steep face and all their neighbours: a texel at the foot or the lip of a wall belongs to it too.
        std::vector<float> own(surfaceVertices);
        bool any = false;
        for (size_t v = 0; v < surfaceVertices; ++v) {
            const double lean = dot(toDouble(outMesh.normals[v]), sampleDirs[v]);
            own[v] = lean < 0.80 ? static_cast<float>((1.0 - smoothstep(0.52, 0.80, lean)) * terrain.lifeAt(sampleDirs[v])) : 0.0f; // (59 and 37 degrees)
            any = any || own[v] > 0.0f;
        }
        if (any) {
            outMesh.steep.resize(surfaceVertices);
            for (int j = 0; j <= n; ++j) {
                for (int i = 0; i <= n; ++i) {
                    float most = 0.0f;
                    for (int b = std::max(j - 1, 0); b <= std::min(j + 1, n); ++b) { for (int a = std::max(i - 1, 0); a <= std::min(i + 1, n); ++a) { most = std::max(most, own[sampleIndex(a, b)]); } }
                    outMesh.steep[sampleIndex(i, j)] = most;
                }
            }
        }
    }

    const auto vertexIndex = [vertsPerSide](int i, int j) {
        return static_cast<uint32_t>(j) * vertsPerSide + static_cast<uint32_t>(i);
    };
    outMesh.indices.reserve(static_cast<size_t>(n) * static_cast<size_t>(n) * 6 +
                            (params.skirts ? static_cast<size_t>(n) * 48 : 0));
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const uint32_t v00 = vertexIndex(i, j);
            const uint32_t v10 = vertexIndex(i + 1, j);
            const uint32_t v01 = vertexIndex(i, j + 1);
            const uint32_t v11 = vertexIndex(i + 1, j + 1);
            outMesh.indices.push_back(v00);
            outMesh.indices.push_back(v10);
            outMesh.indices.push_back(v11);
            outMesh.indices.push_back(v00);
            outMesh.indices.push_back(v11);
            outMesh.indices.push_back(v01);
        }
    }
    outMesh.surfaceIndexCount = static_cast<uint32_t>(outMesh.indices.size());

    const uint32_t further = static_cast<uint32_t>(outMesh.positions.size());
    std::vector<uint32_t> starts; // where the further points of each piece of the border begin, side by side, and one more for the end
    const auto piece = [n](int side, int k) { return static_cast<size_t>(side * n + k); };
    if (whole) {
        // The four sides in the order of the skirts: bottom, right, top (right to left), left (top to bottom).
        for (int side = 0; side < 4; ++side) {
            const auto corner = [&](int q) { return side == 0 ? sampleIndex(q, 0) : side == 1 ? sampleIndex(n, q) : side == 2 ? sampleIndex(n - q, n) : sampleIndex(0, n - q); };
            struct Point { Vec3d dir; double height, water, column, row; };
            const auto ask = [&](double along) {
                const double column = side == 0 ? along : side == 1 ? n : side == 2 ? n - along : 0.0, row = side == 0 ? 0.0 : side == 1 ? along : side == 2 ? n : n - along;
                const Vec3d dir = faceUvToDirection(node.face, bounds.u0 + cellUv * column, bounds.v0 + cellUv * row);
                const TerrainSample s = terrain.sampleDrawn(dir, rimWave(dir)); // (as a finer tile asks for its own corner here)
                return Point{dir, s.heightM, s.waterHeightM, column, row};
            };
            const auto lay = [&](const Point& at, size_t a, size_t b, double q) {
                outMesh.positions.push_back(toFloat(at.dir * (radius + at.height) - outMesh.origin));
                outMesh.normals.push_back(toFloat(normalized(toDouble(outMesh.normals[a]) * (1.0 - q) + toDouble(outMesh.normals[b]) * q)));
                outMesh.heights.push_back(static_cast<float>(at.height));
                outMesh.waters.push_back(static_cast<float>(at.water));
                outMesh.masks.push_back(outMesh.masks[q < 0.5 ? a : b]);
                outMesh.places.push_back({static_cast<float>(at.column), static_cast<float>(at.row), -1});
                radialDirs.push_back(at.dir);
            };
            if (broadTile) {
                // A piece of 100 to 400 m is cut in halves for as long as the land lies further off it than one sees from ten kilometres up. With points 24 to 48 m apart everywhere
                // such a tile cost thirty times as much, and it is the first that a start waits for.
                const double most = 4.0 + 6.0 * saturate((outMesh.cellSizeM - 90.0) / 300.0), least = 20.0 / outMesh.cellSizeM;
                const auto halve = [&](const auto& self, int k, double from, double fromM, double to, double toM, size_t a, size_t b) -> void {
                    const Point middle = ask(0.5 * (from + to));
                    const bool first = to - from > 0.99; // (always once more: a gully in one half does not show in the middle)
                    if (!first && std::fabs(middle.height - 0.5 * (fromM + toM)) < most) { return; }
                    if (to - from > 2.0 * least) { self(self, k, from, fromM, 0.5 * (from + to), middle.height, a, b); }
                    lay(middle, a, b, 0.5 * (from + to) - k);
                    if (to - from > 2.0 * least) { self(self, k, 0.5 * (from + to), middle.height, to, toM, a, b); }
                };
                for (int k = 0; k < n; ++k) {
                    const size_t a = corner(k), b = corner(k + 1);
                    starts.push_back(static_cast<uint32_t>(outMesh.positions.size()));
                    halve(halve, k, k, sampleHeights[a], k + 1.0, sampleHeights[b], a, b);
                }
                continue;
            }
            // Points 12 m apart at most, the same ones for every size of tile. Where the border crosses a cliff, 70 m high within
            // 24 m of ground, a straight piece passes 17 m beside it: there, and one piece to either side, they lie 3 m apart.
            const int many = n * dense, finer = std::max(1, static_cast<int>(std::lround(outMesh.cellSizeM / dense / 3.0)));
            std::vector<Point> points(static_cast<size_t>(many));
            std::vector<double> line(static_cast<size_t>(many) + 1);
            for (int e = 0; e <= many; ++e) {
                if (e % dense == 0) { line[static_cast<size_t>(e)] = sampleHeights[corner(e / dense)]; }
                else { points[static_cast<size_t>(e)] = ask(static_cast<double>(e) / dense); line[static_cast<size_t>(e)] = points[static_cast<size_t>(e)].height; }
            }
            const auto steep = [&](int e) { return e >= 0 && e < many && std::fabs(line[static_cast<size_t>(e) + 1] - line[static_cast<size_t>(e)]) > 0.6 * outMesh.cellSizeM / dense; };
            for (int k = 0; k < n; ++k) {
                const size_t a = corner(k), b = corner(k + 1);
                starts.push_back(static_cast<uint32_t>(outMesh.positions.size()));
                for (int e = k * dense; e < (k + 1) * dense; ++e) {
                    const int parts = finer > 1 && (steep(e - 1) || steep(e) || steep(e + 1)) ? finer : 1;
                    for (int f = e % dense == 0 ? 1 : 0; f < parts; ++f) {
                        const double along = (e + static_cast<double>(f) / parts) / dense, q = along - k;
                        const Point at = f == 0 ? points[static_cast<size_t>(e)] : ask(along);
                        lay(at, a, b, q);
                    }
                }
            }
        }
        starts.push_back(static_cast<uint32_t>(outMesh.positions.size()));
        // Every triangle at the border is cut into as many as its side has pieces.
        const auto put = [&](uint32_t a, uint32_t b, uint32_t c) { outMesh.land.insert(outMesh.land.end(), {a, b, c}); };
        outMesh.land.reserve(outMesh.indices.size() + static_cast<size_t>(4 * n + 5 * (starts.back() - further)) * 9);
        const auto cut = [&](uint32_t p, uint32_t q, uint32_t r, int firstSide, int firstK, int nextSide, int nextK) { // (pq and qr may lie on the border; -1: they do not)
            std::vector<uint32_t> a{p}, b{q};
            if (firstSide >= 0) { for (uint32_t e = starts[piece(firstSide, firstK)]; e < starts[piece(firstSide, firstK) + 1]; ++e) { a.push_back(e); } }
            if (nextSide >= 0) { for (uint32_t e = starts[piece(nextSide, nextK)]; e < starts[piece(nextSide, nextK) + 1]; ++e) { b.push_back(e); } }
            b.push_back(r);
            if (firstSide < 0) { for (size_t e = 0; e + 1 < b.size(); ++e) { put(p, b[e], b[e + 1]); } return; }
            if (nextSide < 0) { a.push_back(q); for (size_t e = 0; e + 1 < a.size(); ++e) { put(a[e], a[e + 1], r); } return; }
            // (Both sides are cut, a corner of the tile: back from the corner, a step along one and a step along the other.)
            put(a.back(), q, b[1]);
            size_t e = a.size() - 1, f = 1;
            while (e > 0 || f + 1 < b.size()) {
                if (e > 0) { put(a[e - 1], a[e], b[f]); --e; }
                if (f + 1 < b.size()) { put(a[e], b[f], b[f + 1]); ++f; }
            }
        };
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                const uint32_t v00 = vertexIndex(i, j), v10 = vertexIndex(i + 1, j), v01 = vertexIndex(i, j + 1), v11 = vertexIndex(i + 1, j + 1);
                cut(v00, v10, v11, j == 0 ? 0 : -1, i, i == n - 1 ? 1 : -1, j);
                cut(v11, v01, v00, j == n - 1 ? 2 : -1, n - 1 - i, i == 0 ? 3 : -1, n - 1 - j);
            }
        }
    }

    if (params.skirts) {
        // The curtain is deep enough to close the gap to a neighbour drawn one level coarser, whose
        // ground can differ by the gullies it is too coarse to show: a few cells' height on a mountainside.
        const double apronOut = edgeStep * kApronOutCells;
        // Recess the lip, not the end of the curtain. The steeper
        // interior can otherwise expose an apron over the next slope.
        const double recessM = strata ? edgeStep * .6 : 0.;
        const double skirtDepth = edgeStep * kSkirtCells + 0.05 - recessM;
        std::vector<uint32_t> edges[4];
        for (std::vector<uint32_t>& edge : edges) {
            edge.reserve(vertsPerSide);
        }
        std::vector<uint8_t> corners[4]; // (which of a side's points are corners of the land: the strips ask the ground at those only)
        if (whole) {
            for (int side = 0; side < 4; ++side) {
                for (int k = 0; k <= n; ++k) {
                    edges[side].push_back(side == 0 ? vertexIndex(k, 0) : side == 1 ? vertexIndex(n, k) : side == 2 ? vertexIndex(n - k, n) : vertexIndex(0, n - k));
                    corners[side].push_back(1);
                    if (k < n) { for (uint32_t e = starts[piece(side, k)]; e < starts[piece(side, k) + 1]; ++e) { edges[side].push_back(e); corners[side].push_back(0); } }
                }
            }
        } else {
        for (int i = 0; i <= n; ++i) { // bottom, left to right
            edges[0].push_back(vertexIndex(i, 0));
        }
        for (int j = 0; j <= n; ++j) { // right, bottom to top
            edges[1].push_back(vertexIndex(n, j));
        }
        for (int i = n; i >= 0; --i) { // top, right to left
            edges[2].push_back(vertexIndex(i, n));
        }
        for (int j = n; j >= 0; --j) { // left, top to bottom
            edges[3].push_back(vertexIndex(0, j));
        }
        }
        // The four aprons first, then the four curtains hung from them: eight strips of one border's
        // length each, in the same order both times (the game tells a skirt vertex's place by that).
        std::vector<uint32_t> aprons[4];
        std::vector<uint32_t> unused;
        unused.reserve(vertsPerSide);
        for (int side = 0; side < 4; ++side) {
            aprons[side].reserve(vertsPerSide);
            appendApronStrip(terrain, edges[side], radialDirs, stride, apronOut, edgeStep, minWavelength,
                             recessM, outMesh, aprons[side], whole ? &corners[side] : nullptr, whole && terrain.nature()->wholeBorders > 1.5);
        }
        for (int side = 0; side < 4; ++side) {
            appendSkirtStrip(aprons[side], radialDirs, 0.0, skirtDepth, outMesh, unused);
        }
        for (int strip = 0; whole && strip < 8; ++strip) {
            const int side = strip % 4;
            for (const uint32_t v : edges[side]) {
                ChunkMesh::Place at{0.0f, 0.0f, side};
                if (v < further) { at.column = static_cast<float>(v % vertsPerSide); at.row = static_cast<float>(v / vertsPerSide); }
                else { at = outMesh.places[v - further]; at.side = side; }
                outMesh.places.push_back(at);
            }
        }
    }

    if (whole) { outMesh.land.insert(outMesh.land.end(), outMesh.indices.begin() + outMesh.surfaceIndexCount, outMesh.indices.end()); }

    outMesh.boundingRadiusM = std::sqrt(maxDistSq) +
                              (params.skirts ? edgeStep * (kSkirtCells + kApronOutCells + kApronDownCells) + 0.1 : 0.0);
}

void buildChunkDetail(const TerrainModel& terrain, const NodeId& node, int size, ChunkDetail& outDetail, const ChunkMesh* drawn, bool facingAndSnowOnly) {
    const double radius = terrain.radiusM();
    const NodeBounds bounds = nodeBounds(node);
    const double texelUv = bounds.size / static_cast<double>(size - 1);
    const double texelM = nodeEdgeLengthM(node, radius) / static_cast<double>(size - 1);
    // A little finer than the texels can strictly carry: this picture is only ever shaded
    // from, and a mountainside with its smaller gullies slightly soft looks better than one
    // without them. (A mesh cannot take the same liberty: there it shows as saw teeth.)
    const double minWavelength = 1.2 * texelM;

    // A fifth of the work here is asking for a snow that cannot lie: never in a desert, nor where even the top is too warm for it.
    bool noSnow = false;
    if (facingAndSnowOnly && terrain.params().living) {
        noSnow = terrain.params().terrainKind == EPlanetTerrainKind::Desert;
        if (!noSnow && drawn && !drawn->heights.empty() && texelM * size < 20000.0) {
            const double top = static_cast<double>(*std::max_element(drawn->heights.begin(), drawn->heights.end()));
            double coldest = 99.0;
            for (int k = 0; k < 9; ++k) {
                coldest = std::min(coldest, terrain.temperatureAt(faceUvToDirection(node.face, bounds.u0 + bounds.size * 0.5 * (k % 3), bounds.v0 + bounds.size * 0.5 * (k / 3)), top));
            }
            noSnow = coldest > 9.0;
        }
    }

    const bool emitErosion = terrain.hasActiveStamps();
    initDetail(node, size, emitErosion, outDetail);

    // Stream the full survey through a three-row central-difference
    // stencil. Keep the one-sample border on every edge, but never hold
    // a whole second copy of the tile in each worker's scratch buffers.
    const size_t side = static_cast<size_t>(size + 2);
    std::vector<Vec3d> points(3 * side);
    std::vector<TerrainSample> samples(points.size());
    std::vector<Vec3d> dirs(points.size());
    const auto row = [side](int y) { return static_cast<size_t>((y + 1) % 3) * side; };
    // The mesh's own samples, one ring wider and with its edge asked for as finely as its middle.
    const int cells = drawn && !drawn->samples.empty() ? static_cast<int>(std::lround(std::sqrt(static_cast<double>(drawn->samples.size())))) - 1 : 0;
    std::vector<TerrainSample> own;
    const size_t wide = static_cast<size_t>(cells + 3);
    if (cells > 0) {
        own.resize(wide * wide);
        for (int j = -1; j <= cells + 1; ++j) {
            for (int i = -1; i <= cells + 1; ++i) {
                const bool inside = i > 0 && j > 0 && i < cells && j < cells;
                own[static_cast<size_t>(j + 1) * wide + static_cast<size_t>(i + 1)] = inside ? drawn->samples[static_cast<size_t>(j) * static_cast<size_t>(cells + 1) + static_cast<size_t>(i)]
                    : terrain.sampleDrawn(faceUvToDirection(node.face, bounds.u0 + bounds.size * i / cells, bounds.v0 + bounds.size * j / cells), drawn->cellSizeM);
            }
        }
    }
    const auto known = [&](int x, int y) {
        // Heights by a curve through four corners each way, so that the picture stays as sharp as they are; all else from the nearest.
        const double at = clampd(static_cast<double>(x) * cells / (size - 1.0), -1.0, cells + 1.0), to = clampd(static_cast<double>(y) * cells / (size - 1.0), -1.0, cells + 1.0);
        const int i = std::clamp(static_cast<int>(std::floor(at)), 0, cells - 1), j = std::clamp(static_cast<int>(std::floor(to)), 0, cells - 1);
        const auto weights = [](double s, double* w) {
            w[0] = 0.5 * s * (-1.0 + s * (2.0 - s)); w[1] = 0.5 * (2.0 + s * s * (3.0 * s - 5.0)); w[2] = 0.5 * s * (1.0 + s * (4.0 - 3.0 * s)); w[3] = 0.5 * s * s * (s - 1.0);
        };
        double wx[4], wy[4], h = 0.0;
        weights(at - i, wx); weights(to - j, wy);
        for (int q = 0; q < 4; ++q) {
            const TerrainSample* line = &own[static_cast<size_t>(j + q) * wide + static_cast<size_t>(i)];
            h += wy[q] * (line[0].heightM * wx[0] + line[1].heightM * wx[1] + line[2].heightM * wx[2] + line[3].heightM * wx[3]);
        }
        TerrainSample s = own[static_cast<size_t>(std::lround(to) + 1) * wide + static_cast<size_t>(std::lround(at) + 1)];
        s.heightM = h;
        return s;
    };
    const auto sampleRow = [&](int y) {
        const size_t base = row(y);
        for (int x = -1; x <= size; ++x) {
            const auto dir = faceUvToDirection(node.face, bounds.u0 + texelUv * x, bounds.v0 + texelUv * y);
            const size_t index = base + static_cast<size_t>(x + 1);
            dirs[index] = dir;
            samples[index] = cells > 0 ? known(x, y) : terrain.sampleDrawn(dir, minWavelength);
            points[index] = dir * (radius + samples[index].heightM);
        }
    };
    sampleRow(-1);
    sampleRow(0);
    // On cube-face borders use the canonical tangent frame to match across faces.
    const bool touchesFaceEdge = (bounds.u0 <= -1.0 + 1e-9 || bounds.u0 + bounds.size >= 1.0 - 1e-9 ||
                                  bounds.v0 <= -1.0 + 1e-9 || bounds.v0 + bounds.size >= 1.0 - 1e-9);
    for (int y = 0; y < size; ++y) {
        sampleRow(y + 1);
        const size_t before = row(y - 1), current = row(y), after = row(y + 1);
        for (int x = 0; x < size; ++x) {
            const size_t column = static_cast<size_t>(x + 1);
            const size_t index = current + column;
            Vec3d normal;
            if (touchesFaceEdge && (x == 0 || x == size - 1 || y == 0 || y == size - 1)) {
                normal = surfaceNormalAt(terrain, dirs[index], texelM, minWavelength);
            } else {
                const Vec3d du = points[index + 1] - points[index - 1];
                const Vec3d dv = points[after + column] - points[before + column];
                normal = normalized(cross(du, dv));
            }
            if (outDetail.keepGround) {
                const size_t kept = static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x);
                outDetail.ground[kept] = samples[index]; outDetail.facings[kept] = toFloat(normal);
            }
            Vec3d lies = normal;
            if (drawn && terrain.nature()) {
                const DrawnFace face = drawnFaceAt(*drawn, x / (size - 1.0), y / (size - 1.0));
                if (face.steep > 0.0) { normal = normalized(normal * (1.0 - face.steep) + face.normal * face.steep); }
                lies = groundLies(normal, face);
            }
            const double slopeDeg = std::acos(clampd(dot(lies, dirs[index]), -1.0, 1.0)) * (180.0 / kPi);
            const Vec3d poleward = Vec3d(0.0, 0.0, dirs[index].z < 0.0 ? -1.0 : 1.0) - dirs[index] * std::fabs(dirs[index].z);
            const GroundDetail mix = noSnow ? GroundDetail{} : groundDetailAt(terrain, dirs[index], samples[index], slopeDeg, dot(lies, poleward), texelM);
            // Store rock as what lies under the snow, rather than the uncovered fraction.
            const double rock = mix.snow < 0.999 ? mix.rock / (1.0 - mix.snow) : 1.0;
            uint8_t* texel = &outDetail.texels[(static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4];
            texel[0] = detailByte(128.0 + 127.0 * dot(normal, outDetail.east));
            texel[1] = detailByte(128.0 + 127.0 * dot(normal, outDetail.north));
            texel[2] = detailByte(255.0 * rock);
            if (facingAndSnowOnly) {
                // This place is free there: the river, wherever the mesh does not carry its water itself.
                double wet = 0.0;
                const TerrainSample& at = samples[index];
                const double meshWave = drawn ? 2.0 * drawn->cellSizeM : minWavelength;
                if (at.riverHalfM > 0.0) {
                    const double painted = riverPainted(at.riverPlainHalfM, meshWave);
                    // (Taken over from the mesh the distance is that of its nearest corner, too rough for a line.)
                    if (painted > 0.0 && at.riverMiddleM < at.riverHalfM + texelM + (cells > 0 ? 1.5 * drawn->cellSizeM : 0.0)) {
                        wet = painted * riverShare(terrain, dirs[index], cells > 0 ? terrain.sampleDrawn(dirs[index], minWavelength) : at, texelM);
                    }
                }
                texel[2] = detailByte(255.0 * std::sqrt(saturate(wet))); // (a root, so that a thin river far off is not lost in eight bits)
            }
            // (A bare world has no snow: there the last number says how dark the ground is, in its broad sheets
            // of old lava. It is kept here, texel by texel, and not on the mesh's corners, which far off are
            // hundreds of metres apart and would draw a sheet's edge as a row of teeth.)
            texel[3] = detailByte(255.0 * (terrain.params().living ? mix.snow : mix.dryness));
            if (emitErosion) {
                const TerrainSample& smp = samples[index];
                uint8_t* et = &outDetail.erosionTexels[(static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4];
                et[0] = detailByte(255.0 * static_cast<double>(smp.flowMask));
                et[1] = detailByte(255.0 * static_cast<double>(smp.talusMask));
                et[2] = detailByte(255.0 * static_cast<double>(smp.wearMask));
                et[3] = detailByte(255.0 * static_cast<double>(smp.strataMask));
            }
        }
    }
}

DrawnGround drawnGroundAt(const TerrainModel& terrain, const Vec3d& unitDir) {
    if (!terrain.nature() || terrain.wildAt(unitDir) < 1.0) { const TerrainSample s = terrain.sampleAt(unitDir); return {s.heightM, s.waterHeightM > s.heightM - 0.20}; }
    const NodeId node = nodeContaining(unitDir, finestLevel(terrain));
    const uint64_t id = packNodeId(node), land = terrain.landSerial();
    const auto fits = [&](const std::shared_ptr<const DrawnPatch>& q) { return q && q->terrain == &terrain && q->node == id && q->land == land; };
    static thread_local std::shared_ptr<const DrawnPatch> last;
    if (!fits(last)) {
        { const std::lock_guard<std::mutex> hold(drawnLock); last = drawnPatches()[mix64(id) % kDrawnKept]; }
        if (!fits(last)) {
            ChunkMeshParams plan; plan.resolution = landscapeResolution(terrain, node); plan.skirts = false; plan.heightsOnly = true;
            ChunkMesh mesh; buildChunkMesh(terrain, node, plan, mesh);
            last = keepDrawn(terrain, mesh, plan.resolution);
        }
    }
    const DrawnPatch& p = *last;
    const NodeBounds box = nodeBounds(node);
    const FaceUv at = directionToFaceUv(unitDir);
    const double x = clampd((at.u - box.u0) / box.size, 0.0, 1.0) * p.cells, y = clampd((at.v - box.v0) / box.size, 0.0, 1.0) * p.cells;
    const int i = std::min(p.cells - 1, static_cast<int>(x)), j = std::min(p.cells - 1, static_cast<int>(y));
    const double a = x - i, b = y - j;
    DrawnGround out;
    const auto corner = [&](int di, int dj) { const size_t k = static_cast<size_t>((j + dj) * (p.cells + 1) + i + di); out.wet = out.wet || p.wet[k]; return static_cast<double>(p.height[k]); };
    const double low = corner(0, 0), high = corner(1, 1); // (cut from corner 00 to corner 11, as the mesh is)
    out.heightM = a >= b ? low + (corner(1, 0) - low) * (a - b) + (high - low) * b : low + (corner(0, 1) - low) * (b - a) + (high - low) * a;
    return out;
}

DrawnGround nearlyDrawnGroundAt(const TerrainModel& terrain, const Vec3d& unitDir) {
    if (!terrain.nature() || terrain.wildAt(unitDir) < 1.0) { return drawnGroundAt(terrain, unitDir); }
    const NodeId node = nodeContaining(unitDir, finestLevel(terrain));
    const int n = landscapeResolution(terrain, node);
    const double wave = chunkMinWavelengthM(node, terrain.radiusM(), n);
    const NodeBounds box = nodeBounds(node);
    const FaceUv at = directionToFaceUv(unitDir);
    const double x = clampd((at.u - box.u0) / box.size, 0.0, 1.0) * n, y = clampd((at.v - box.v0) / box.size, 0.0, 1.0) * n;
    const int i = std::min(n - 1, static_cast<int>(x)), j = std::min(n - 1, static_cast<int>(y));
    const double a = x - i, b = y - j;
    DrawnGround out;
    const auto corner = [&](int di, int dj) {
        const TerrainSample s = terrain.sampleDrawn(faceUvToDirection(node.face, box.u0 + box.size * (i + di) / n, box.v0 + box.size * (j + dj) / n), wave);
        out.wet = out.wet || s.waterHeightM > s.heightM - 0.20;
        return s.heightM;
    };
    const double low = corner(0, 0), high = corner(1, 1);
    out.heightM = a >= b ? low + (corner(1, 0) - low) * (a - b) + (high - low) * b : low + (corner(0, 1) - low) * (b - a) + (high - low) * a;
    return out;
}

double landError(const TerrainModel& terrain, const NodeId& node) {
    const double edge = nodeEdgeLengthM(node, terrain.radiusM());
    double sum = 0.0;
    for (uint32_t i = 0; i < 9; ++i) {
        const uint32_t column = i % 3, row = i / 3;
        const NodeId place{node.face, static_cast<uint8_t>(node.level + 2), node.x * 4 + column + (column ? 1 : 0), node.y * 4 + row + (row ? 1 : 0)};
        const Vec3d at = nodeCenterDirection(place);
        const double off = terrain.heightAt(at, 1.2 * edge / 32.0) - terrain.heightAt(at, 1.2 * edge / 64.0);
        sum += off * off;
    }
    return std::sqrt(sum / 9.0) / edge;
}

} // namespace planet
