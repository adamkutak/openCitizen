#include "PlanetChunkMesh.h"
#include "PlanetCubeSphere.h"
#include "PlanetPreview.h"
#include "PlanetScatter.h"
#include "PlanetTreeProfile.h"
#include "TestHarness.h"

#include <algorithm>
#include <cmath>

using namespace planet;

namespace {

const double kMeshTestRadius = 50000.0;

TerrainModel makeMeshTestTerrain() {
    return TerrainModel(makeEarthlikeParams(kMeshTestRadius, 42));
}

NodeId makeNode(int face, int level, uint32_t x, uint32_t y) {
    NodeId node;
    node.face = static_cast<uint8_t>(face);
    node.level = static_cast<uint8_t>(level);
    node.x = x;
    node.y = y;
    return node;
}

Vec3d worldPosition(const ChunkMesh& mesh, uint32_t vertex) {
    return mesh.origin + toDouble(mesh.positions[vertex]);
}

uint32_t gridVertex(int resolution, int i, int j) {
    return static_cast<uint32_t>(j * (resolution + 1) + i);
}

} // namespace

TEST(chunk_mesh_has_the_expected_layout) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ChunkMeshParams params;
    params.resolution = 16;
    ChunkMesh mesh;
    buildChunkMesh(terrain, makeNode(0, 6, 20, 33), params, mesh);

    const uint32_t side = 17;
    CHECK(mesh.surfaceVertexCount == side * side);
    CHECK(mesh.positions.size() == side * side + 8 * side);
    CHECK(mesh.normals.size() == mesh.positions.size());
    CHECK(mesh.heights.size() == mesh.positions.size());
    CHECK(mesh.surfaceIndexCount == 16u * 16u * 6u);
    CHECK(mesh.indices.size() == 16u * 16u * 6u + 8u * 16u * 6u);
    for (const uint32_t index : mesh.indices) {
        CHECK(index < mesh.positions.size());
    }
    CHECK(mesh.boundingRadiusM > 0.0);
    for (uint32_t v = 0; v < mesh.positions.size(); ++v) {
        CHECK(length(toDouble(mesh.positions[v])) <= mesh.boundingRadiusM + 1e-3);
    }

    params.skirts = false;
    buildChunkMesh(terrain, makeNode(0, 6, 20, 33), params, mesh);
    CHECK(mesh.positions.size() == side * side);
    CHECK(mesh.indices.size() == mesh.surfaceIndexCount);
}

// The streaming of a low flight ranks tiles by it: high rough land must count for more than the bottom of the sea, and the same tile always the same.
TEST(land_error_is_larger_in_mountains_than_on_smooth_ground) {
    const TerrainModel terrain = makeMeshTestTerrain();
    double high = 0.0, low = 0.0;
    int highs = 0, lows = 0;
    for (int face = 0; face < 6; ++face) {
        for (uint32_t i = 0; i < 64; ++i) {
            const NodeId node = makeNode(face, 6, (i % 8) * 8 + 3, (i / 8) * 8 + 5);
            const double error = landError(terrain, node);
            CHECK(std::isfinite(error) && error >= 0.0 && error < 1.0);
            CHECK(error == landError(terrain, node));
            const double mountain = terrain.sampleAt(nodeCenterDirection(node), 20.0).mountain;
            if (mountain > 0.5) { high += error; ++highs; }
            else if (mountain < 0.05) { low += error; ++lows; }
        }
    }
    CHECK(highs > 5 && lows > 5);
    CHECK(high / std::max(1, highs) > 1.5 * low / std::max(1, lows));
}

TEST(chunk_mesh_faces_outward_on_every_face) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ChunkMeshParams params;
    params.resolution = 16;
    ChunkMesh mesh;
    TestRandom rng(41);
    for (int face = 0; face < kFaceCount; ++face) {
        for (int level = 2; level <= 12; level += 5) {
            const double cells = static_cast<double>(1ull << level);
            const NodeId node = makeNode(face, level, static_cast<uint32_t>(rng.unit() * cells),
                                         static_cast<uint32_t>(rng.unit() * cells));
            buildChunkMesh(terrain, node, params, mesh);

            for (uint32_t t = 0; t < mesh.surfaceIndexCount; t += 3) {
                const Vec3d a = worldPosition(mesh, mesh.indices[t]);
                const Vec3d b = worldPosition(mesh, mesh.indices[t + 1]);
                const Vec3d c = worldPosition(mesh, mesh.indices[t + 2]);
                CHECK(dot(cross(b - a, c - a), normalized(a + b + c)) > 0.0);
            }
            for (uint32_t v = 0; v < mesh.surfaceVertexCount; ++v) {
                const Vec3d normal = toDouble(mesh.normals[v]);
                const Vec3d world = worldPosition(mesh, v);
                CHECK_NEAR(length(normal), 1.0, 1e-5);
                CHECK(dot(normal, normalized(world)) > 0.1);
                const double height = length(world) - kMeshTestRadius;
                CHECK(height >= terrain.minHeightM() - 0.5 && height <= terrain.maxHeightM() + 0.5);
                CHECK_NEAR(height, static_cast<double>(mesh.heights[v]), 0.05);
            }
        }
    }
}

TEST(chunk_mesh_matches_the_terrain_function) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ChunkMeshParams params;
    params.resolution = 16;
    const NodeId node = makeNode(4, 9, 100, 300);
    ChunkMesh mesh;
    buildChunkMesh(terrain, node, params, mesh);
    const double minWavelength = chunkMinWavelengthM(node, kMeshTestRadius, params.resolution);
    for (uint32_t v = 0; v < mesh.surfaceVertexCount; ++v) {
        const Vec3d world = worldPosition(mesh, v);
        const Vec3d expected = terrain.surfacePoint(normalized(world), minWavelength);
        CHECK_NEAR(length(world - expected), 0.0, 0.01);
    }
}

TEST(chunk_meshes_meet_without_gaps_on_the_same_face) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ChunkMeshParams params;
    params.resolution = 16;
    const int n = params.resolution;
    ChunkMesh left, right, above;
    buildChunkMesh(terrain, makeNode(2, 7, 40, 61), params, left);
    buildChunkMesh(terrain, makeNode(2, 7, 41, 61), params, right);
    buildChunkMesh(terrain, makeNode(2, 7, 40, 62), params, above);
    for (int k = 0; k <= n; ++k) {
        const Vec3d a = worldPosition(left, gridVertex(n, n, k));
        const Vec3d b = worldPosition(right, gridVertex(n, 0, k));
        CHECK_NEAR(length(a - b), 0.0, 0.01);
        // Normals agree too, so lighting has no seam.
        const Vec3d na = toDouble(left.normals[gridVertex(n, n, k)]);
        const Vec3d nb = toDouble(right.normals[gridVertex(n, 0, k)]);
        CHECK_NEAR(length(na - nb), 0.0, 1e-3);

        const Vec3d c = worldPosition(left, gridVertex(n, k, n));
        const Vec3d d = worldPosition(above, gridVertex(n, k, 0));
        CHECK_NEAR(length(c - d), 0.0, 0.01);
    }
}

TEST(chunk_meshes_meet_without_gaps_across_a_cube_edge) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ChunkMeshParams params;
    params.resolution = 16;
    const int n = params.resolution;
    const int level = 7;
    const uint32_t last = (1u << level) - 1u;
    for (uint32_t k = 5; k < last; k += 37) {
        // +X face, right-hand column, against +Y face, top row.
        ChunkMesh onX, onY;
        buildChunkMesh(terrain, makeNode(0, level, last, k), params, onX);
        buildChunkMesh(terrain, makeNode(2, level, k, last), params, onY);
        for (int s = 0; s <= n; ++s) {
            const Vec3d a = worldPosition(onX, gridVertex(n, n, s));
            const Vec3d b = worldPosition(onY, gridVertex(n, s, n));
            CHECK_NEAR(length(a - b), 0.0, 0.01);
            // Normals match across cube-face boundaries too, preventing lighting creases.
            const Vec3d na = toDouble(onX.normals[gridVertex(n, n, s)]);
            const Vec3d nb = toDouble(onY.normals[gridVertex(n, s, n)]);
            CHECK_NEAR(length(na - nb), 0.0, 1e-3);
        }
    }
}

TEST(chunk_skirts_hang_below_the_surface) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ChunkMeshParams params;
    params.resolution = 16;
    ChunkMesh mesh;
    buildChunkMesh(terrain, makeNode(3, 8, 77, 12), params, mesh);
    // Skirt triangles are (top, bottom, bottom) then (top, bottom, top): first the aprons, which slope out and
    // down from the border, then the curtains, which hang from the aprons' outer edges.
    const uint32_t perSide = 17;
    CHECK(mesh.positions.size() == mesh.surfaceVertexCount + 8 * perSide);
    uint32_t fromBorder = 0;
    uint32_t fromApron = 0;
    for (uint32_t t = mesh.surfaceIndexCount; t < mesh.indices.size(); t += 6) {
        const uint32_t top = mesh.indices[t];
        const uint32_t bottom = mesh.indices[t + 1];
        fromBorder += top < mesh.surfaceVertexCount ? 1 : 0;
        fromApron += top >= mesh.surfaceVertexCount && top < mesh.surfaceVertexCount + 4 * perSide ? 1 : 0;
        CHECK(bottom >= mesh.surfaceVertexCount);
        CHECK(length(worldPosition(mesh, bottom)) < length(worldPosition(mesh, top)));
    }
    CHECK(fromBorder == 4 * 16);
    CHECK(fromApron == 4 * 16);
    // An apron's edge is further from the chunk's middle than the border it hangs from; a curtain's is not.
    const uint32_t apron = mesh.surfaceVertexCount + 5;
    const uint32_t curtain = mesh.surfaceVertexCount + 4 * perSide + 5;
    CHECK(length(toDouble(mesh.positions[apron])) > length(toDouble(mesh.positions[5])) + mesh.cellSizeM);
    CHECK_NEAR(length(toDouble(mesh.positions[curtain]) - toDouble(mesh.positions[apron])), mesh.cellSizeM * 3.0 + 0.05, 0.02);
}

TEST(scatter_level_helper_picks_the_closest_node_size) {
    const int level = levelForEdgeLength(kMeshTestRadius, 200.0);
    NodeId node;
    node.level = static_cast<uint8_t>(level);
    const double edge = nodeEdgeLengthM(node, kMeshTestRadius);
    CHECK(edge > 200.0 / 1.5 && edge < 200.0 * 1.5);
}

TEST(scatter_is_deterministic_and_respects_its_rules) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ScatterLayer layer;
    layer.layerId = 1;
    layer.variantCount = 3;
    const int level = levelForEdgeLength(kMeshTestRadius, 200.0);

    TestRandom rng(51);
    int nodesWithTrees = 0;
    size_t mostInOneNode = 0;
    for (int i = 0; i < 400 && nodesWithTrees < 12; ++i) {
        const Vec3d dir = rng.direction();
        if (terrain.heightAt(dir) < 5.0) {
            continue;
        }
        const NodeId node = nodeContaining(dir, level);
        std::vector<ScatterInstance> first;
        std::vector<ScatterInstance> second;
        scatterNode(terrain, node, layer, first);
        std::vector<ScatterGround> roots;
        scatterNode(terrain, node, layer, second, &roots);

        CHECK(first.size() == roots.size());
        CHECK(first.size() == second.size());
        if (first.empty()) {
            continue;
        }
        ++nodesWithTrees;
        mostInOneNode = first.size() > mostInOneNode ? first.size() : mostInOneNode;

        const NodeBounds bounds = nodeBounds(node);
        const double cells = std::round(nodeEdgeLengthM(node, kMeshTestRadius) / layer.spacingM);
        CHECK(static_cast<double>(first.size()) <= cells * cells);

        for (size_t k = 0; k < first.size(); ++k) {
            const ScatterInstance& a = first[k];
            const ScatterInstance& b = second[k];
            CHECK(a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z);
            CHECK(a.yawRad == b.yawRad && a.scale == b.scale && a.variant == b.variant);

            const Vec3d up = normalized(a.position);
            const double height = length(a.position) - kMeshTestRadius;
            const TerrainSample at = terrain.sampleAt(up);
            CHECK(heightAboveWaterM(at) >= 0.25); // on dry ground
            CHECK_NEAR(height, at.heightM, 1e-6); // sits on the full-detail surface
            CHECK(terrain.slopeDegAt(up) < layer.maxSlopeDeg);
            if (k < roots.size()) {
                const auto& root = roots[k];
                CHECK_NEAR(terrain.slopeDegAt(up), root.slopeDeg, 1.e-5);
                const auto n = toDouble(root.normal);
                CHECK_NEAR(length(n), 1., 1.e-6);
                CHECK_NEAR(dot(n, up), std::cos(root.slopeDeg * kPi / 180.), 1.e-6);
                const Vec3d ref = std::fabs(up.z) < .9 ? Vec3d(0.,0.,1.) : Vec3d(1.,0.,0.);
                const Vec3d east = normalized(cross(ref, up));
                for (const Vec3d& axis : {east, cross(up, east)}) {
                    const auto d = normalized(up + axis * (2. / terrain.radiusM()));
                    const auto run = axis * 2. + up * (terrain.heightAt(d) - root.sample.heightM);
                    CHECK_NEAR(dot(n, run), 0., 1.e-5);
                }
            }
            CHECK(a.scale >= layer.scaleMin && a.scale <= layer.scaleMax);
            CHECK(a.variant < layer.variantCount);
            CHECK_NEAR(length(toDouble(a.up) - up), 0.0, 1e-6);

            const FaceUv fuv = directionToFaceUv(up);
            CHECK(fuv.face == node.face);
            CHECK(fuv.u >= bounds.u0 && fuv.u <= bounds.u0 + bounds.size);
            CHECK(fuv.v >= bounds.v0 && fuv.v <= bounds.v0 + bounds.size);
        }
    }
    std::printf("    densest sampled node: %zu trees in about 4 hectares\n", mostInOneNode);
    CHECK(nodesWithTrees >= 12);
    CHECK(mostInOneNode > 50);
}

TEST(wide_grass_beds_overlap_without_changing_per_cell_random_draws) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ScatterLayer layer;
    layer.spacingM = 1.8;
    layer.layerId = 15;
    layer.variantCount = 4096;
    layer.clusterWavelengthM = 0.;
    layer.maxSlopeDeg = 89.9;
    layer.minTempC = -120.;
    layer.maxTempC = 120.;
    layer.minMoisture = -1.;
    TestRandom rng(32);
    const int level = levelForEdgeLength(kMeshTestRadius, 64.);
    size_t seen = 0;
    for (int trial = 0; trial < 80 && seen < 1500; ++trial) {
        const auto direction = rng.direction();
        if (terrain.heightAt(direction) < 100.) continue;
        const auto node = nodeContaining(direction, level);
        const auto bounds = nodeBounds(node);
        const double cells = std::round(nodeEdgeLengthM(node, terrain.radiusM()) / layer.spacingM);
        std::vector<ScatterInstance> broad, rooted, half;
        layer.jitterScale = 1.;
        layer.densityScale = 1.;
        scatterNode(terrain, node, layer, broad);
        layer.jitterScale = .325;
        scatterNode(terrain, node, layer, rooted);
        layer.densityScale = .5;
        scatterNode(terrain, node, layer, half);
        size_t matching = 0, shared = 0;
        for (const auto& plant : rooted) {
            const auto uv = directionToFaceUv(normalized(plant.position));
            for (double x : {(uv.u - bounds.u0) * cells / bounds.size, (uv.v - bounds.v0) * cells / bounds.size}) {
                CHECK(std::fabs(x - std::floor(x) - .5) < .130001);
            }
            if (matching < half.size() && length(plant.position - half[matching].position) == 0.) {
                CHECK(plant.variant == half[matching].variant);
                CHECK(plant.yawRad == half[matching].yawRad);
                ++matching;
            }
            for (const auto& other : broad) {
                if (plant.yawRad == other.yawRad && plant.scale == other.scale && plant.variant == other.variant) {
                    ++shared;
                    break;
                }
            }
        }
        CHECK(matching == half.size());
        CHECK(shared > .96 * rooted.size());
        CHECK(half.size() > .40 * rooted.size() && half.size() < .60 * rooted.size());
        seen += rooted.size();
    }
    CHECK(seen >= 1500);
}

TEST(scatter_keeps_out_of_the_sea_and_off_cliffs) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ScatterLayer layer;
    const Vec3d dir(1.0, 0.0, 0.0);
    const auto at = [](double heightM, double waterM = kNoWaterM) {
        TerrainSample sample;
        sample.heightM = heightM;
        sample.waterHeightM = waterM;
        return sample;
    };
    CHECK(scatterDensityAt(terrain, layer, dir, at(-5.0, 0.0), 0.0) == 0.0);
    CHECK(scatterDensityAt(terrain, layer, dir, at(0.5), 0.0) == 0.0);
    CHECK(scatterDensityAt(terrain, layer, dir, at(100.0), 60.0) == 0.0);
    // In a river or lake, however high up it is.
    CHECK(scatterDensityAt(terrain, layer, dir, at(100.0, 101.0), 0.0) == 0.0);
    // Too cold at the pole, whatever the terrain.
    CHECK(scatterDensityAt(terrain, layer, Vec3d(0.0, 0.0, 1.0), at(100.0), 0.0) == 0.0);
    // Trees follow the same limits.
    const ScatterLayer forest = forestLayer();
    CHECK(scatterDensityAt(terrain, forest, dir, at(-5.0, 0.0), 0.0) == 0.0);
    CHECK(scatterDensityAt(terrain, forest, dir, at(100.0, 101.0), 0.0) == 0.0);
    CHECK(scatterDensityAt(terrain, forest, dir, at(100.0), 60.0) == 0.0);
}

TEST(forest_thins_out_gradually_and_shrinks_at_its_edges) {
    const TerrainModel terrain = makeMeshTestTerrain();
    TestRandom rng(71);
    int open = 0;
    int thin = 0;
    int closed = 0;
    for (int i = 0; i < 20000; ++i) {
        const Vec3d dir = rng.direction();
        const TerrainSample sample = terrain.sampleAt(dir);
        const double cover = forestCoverAt(terrain, dir, sample, terrain.slopeDegAt(dir));
        CHECK(cover >= 0.0 && cover <= 1.0);
        if (sample.underWater()) {
            CHECK(cover == 0.0);
            continue;
        }
        open += cover < 0.05 ? 1 : 0;
        thin += cover >= 0.05 && cover < 0.8 ? 1 : 0;
        closed += cover >= 0.8 ? 1 : 0;
    }
    std::printf("    land: %d open, %d thin woods, %d closed forest\n", open, thin, closed);
    // All three exist, and the in-between is a real share: edges are gradients, not lines.
    CHECK(open > 500 && closed > 500);
    CHECK(thin * 5 > closed);
}

TEST(ground_mix_weights_are_valid_everywhere) {
    const TerrainModel terrain = makeMeshTestTerrain();
    TestRandom rng(61);
    int forested = 0;
    for (int i = 0; i < 4000; ++i) {
        const Vec3d dir = rng.direction();
        const TerrainSample sample = terrain.sampleAt(dir);
        const GroundMix mix = groundMixAt(terrain, dir, sample, terrain.slopeDegAt(dir));
        const double sum = mix.forestFloor + mix.rock + mix.sand + mix.snow;
        CHECK(mix.forestFloor >= 0.0 && mix.rock >= 0.0 && mix.sand >= 0.0 && mix.snow >= 0.0);
        CHECK(sum <= 1.0 + 1e-9); // grass is the remainder
        CHECK(mix.dryness >= 0.0 && mix.dryness <= 1.0);
        CHECK(mix.forest >= 0.0 && mix.forest <= 1.0);
        if (sample.underWater()) {
            CHECK(mix.forest == 0.0); // a sea or river bed
            CHECK(sample.waterHeightM > 0.0 ? mix.rock > 0.5 : mix.sand == 1.0);
        }
        forested += mix.forestFloor > 0.3 ? 1 : 0;
    }
    CHECK(forested > 50);
    // A cliff is rock, the pole is snow.
    TerrainSample high;
    high.heightM = 300.0;
    CHECK(groundMixAt(terrain, Vec3d(1.0, 0.0, 0.0), high, 55.0).rock > 0.9);
    CHECK(groundMixAt(terrain, Vec3d(0.0, 0.0, 1.0), high, 5.0).snow > 0.9);
}

TEST(ground_mix_weights_are_valid_for_all_archetypes) {
    const TerrainParams allParams[] = {
        makeCinderParams(250000.0, 11),
        makeIceMoonParams(150000.0, 23),
        makeDesertParams(380000.0, 31),
        makeAlpineParams(210000.0, 37),
        makeOceanParams(510000.0, 47),
        makeToxicParams(280000.0, 59),
    };
    TestRandom rng(62);
    for (const TerrainParams& params : allParams) {
        const TerrainModel model(params);
        for (int i = 0; i < 600; ++i) {
            const Vec3d dir = rng.direction();
            const TerrainSample sample = model.sampleAt(dir);
            const GroundMix mix = groundMixAt(model, dir, sample, model.slopeDegAt(dir));
            const double sum = mix.forestFloor + mix.rock + mix.sand + mix.snow;
            CHECK(mix.forestFloor >= 0.0 && mix.rock >= 0.0 && mix.sand >= 0.0 && mix.snow >= 0.0);
            CHECK(sum <= 1.0 + 1e-9);
            CHECK(mix.dryness >= 0.0 && mix.dryness <= 1.0);
            CHECK(mix.forest >= 0.0 && mix.forest <= 1.0);
        }
    }
}

TEST(earthlike_has_open_meadows_dense_forests_steep_cliffs_and_varied_coasts) {
    const TerrainModel terrain(makeEarthlikeParams(200000.0, 42));
    TestRandom rng(101);
    int tempLowland = 0;
    int openMeadow = 0;
    int denseForest = 0;
    int landSamples = 0;
    int gentleValley = 0;
    int steepCliff = 0;
    int sandyBeach = 0;
    int seaCliff = 0;

    for (int i = 0; i < 30000; ++i) {
        const Vec3d dir = rng.direction();
        const TerrainSample s = terrain.sampleAt(dir);
        if (s.underWater()) {
            continue;
        }
        ++landSamples;
        const double slope = terrain.slopeDegAt(dir, 10.0);
        if (slope < 8.0) {
            ++gentleValley;
        }
        if (slope > 35.0) {
            ++steepCliff;
        }
        const Climate c = terrain.climateAt(dir, s.heightM);
        const GroundMix mix = groundMixAt(terrain, dir, s, slope);
        if (s.heightM >= 15.0 && s.heightM <= 550.0 && c.temperatureC >= 8.0 && c.temperatureC <= 26.0 &&
            c.moisture >= 0.35 && slope < 22.0) {
            ++tempLowland;
            if (mix.forest < 0.05) {
                ++openMeadow;
            } else if (mix.forest >= 0.65) {
                ++denseForest;
            }
        }
    }

    // Directly sample coastlines by bisecting ocean-to-land pairs to verify both sheltered
    // sandy beaches and exposed sheer rocky sea cliffs occur across the planet's shores.
    int coastPoints = 0;
    for (int i = 0; i < 40000 && coastPoints < 200; ++i) {
        const Vec3d a = rng.direction();
        const double ha = terrain.heightAt(a);
        if (ha >= 0.0) {
            continue;
        }
        const Vec3d hlp = std::fabs(a.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
        const Vec3d east = normalized(cross(hlp, a));
        const Vec3d north = cross(a, east);
        const double ang = rng.unit() * 2.0 * kPi;
        Vec3d b = normalized(a + (east * std::cos(ang) + north * std::sin(ang)) * (1200.0 / terrain.radiusM()));
        if (terrain.heightAt(b) <= 0.0) {
            continue;
        }
        // Bisect to the shoreline (within ~2 m horizontally).
        Vec3d lo = a;
        Vec3d hi = b;
        for (int step = 0; step < 10; ++step) {
            const Vec3d mid = normalized(lo + hi);
            if (terrain.heightAt(mid) <= 0.0) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        // Step 35 m inland from the waterline to classify the coast face.
        const Vec3d inlandDir = normalized(hi - lo * dot(hi, lo));
        const Vec3d shorePt = normalized(hi + inlandDir * (35.0 / terrain.radiusM()));
        const TerrainSample ss = terrain.sampleAt(shorePt);
        if (ss.underWater() || ss.waterHeightM > 0.0) {
            continue;
        }
        ++coastPoints;
        const double shoreSlope = terrain.slopeDegAt(shorePt, 8.0);
        const GroundMix sm = groundMixAt(terrain, shorePt, ss, shoreSlope);
        if (sm.sand > 0.45 && shoreSlope < 16.0) {
            ++sandyBeach;
        } else if (sm.rock > 0.45 && shoreSlope > 18.0) {
            ++seaCliff;
        }
    }

    const double meadowShare = tempLowland > 0 ? static_cast<double>(openMeadow) / tempLowland : 0.0;
    const double forestShare = tempLowland > 0 ? static_cast<double>(denseForest) / tempLowland : 0.0;
    const double cliffShare = landSamples > 0 ? static_cast<double>(steepCliff) / landSamples : 0.0;
    const double valleyShare = landSamples > 0 ? static_cast<double>(gentleValley) / landSamples : 0.0;

    // Verify findScenicSite lands in a gentle open-to-mixed valley with tall nearby peaks.
    const Vec3d site = findScenicSite(terrain);
    const TerrainSample siteSample = terrain.sampleAt(site);
    const double siteSlope = terrain.slopeDegAt(site, 20.0);
    const double siteCover = forestCoverAt(terrain, site, siteSample, siteSlope);
    const Vec3d helper = std::fabs(site.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d east = normalized(cross(helper, site));
    const Vec3d north = cross(site, east);
    double maxPeakRise = 0.0;
    for (int k = 0; k < 16; ++k) {
        const double ang = static_cast<double>(k) * (kPi / 8.0);
        const Vec3d t = east * std::cos(ang) + north * std::sin(ang);
        for (const double dist : {2000.0, 4500.0, 8000.0}) {
            const double rise = terrain.heightAt(normalized(site + t * (dist / terrain.radiusM())), 100.0) - siteSample.heightM;
            if (rise > maxPeakRise) {
                maxPeakRise = rise;
            }
        }
    }

    std::printf("    temperate lowlands: %.0f%% open meadows, %.0f%% dense forest; land: %.0f%% gentle (<8d), %.1f%% cliffs (>35d); coasts: %d sandy, %d sea-cliffs; scenic peak rise %.0f m\n",
                meadowShare * 100.0, forestShare * 100.0, valleyShare * 100.0, cliffShare * 100.0,
                sandyBeach, seaCliff, maxPeakRise);
    CHECK(tempLowland > 1000);
    CHECK(meadowShare > 0.25 && meadowShare < 0.65);
    CHECK(forestShare > 0.15 && forestShare < 0.60);
    CHECK(valleyShare > 0.30);
    CHECK(steepCliff > 200);
    CHECK(sandyBeach > 10);
    CHECK(seaCliff > 5);
    CHECK(!siteSample.underWater() && siteSlope < 8.5 && siteCover < 0.50);
    CHECK(maxPeakRise > 350.0);
}

TEST(pass2_pelagos_kharis_and_vesper_surface_character) {
    TestRandom rng(303);

    // 1) Kharis (Desert): 50..70% erg dune provinces, pure golden sand on 25..35 deg erg slip-faces,
    //    and exposed red sandstone rock outside ergs.
    const TerrainModel desert(makeDesertParams(380000.0, 31));
    int desertTotal = 0;
    int desertErg = 0;
    int ergSlipChecked = 0;
    int ergSlipPureSand = 0;
    int rockyMesaCount = 0;
    for (int i = 0; i < 6000; ++i) {
        const Vec3d dir = rng.direction();
        const TerrainSample s = desert.sampleAt(dir);
        const double prov = desert.duneProvinceAt(dir);
        const double slope = desert.slopeDegAt(dir, 8.0);
        const GroundMix m = groundMixAt(desert, dir, s, slope);
        ++desertTotal;
        if (prov > 0.5) {
            ++desertErg;
        }
        if (prov > 0.85 && s.mountain < 0.12 && slope >= 22.0 && slope <= 36.0) {
            ++ergSlipChecked;
            if (m.sand > 0.92 && m.rock < 0.08) {
                ++ergSlipPureSand;
            }
        }
        if (prov < 0.15 && m.rock > 0.55) {
            ++rockyMesaCount;
        }
    }
    const double ergShare = static_cast<double>(desertErg) / desertTotal;
    std::printf("    Kharis: erg share %.0f%%, erg slip-faces pure sand %d/%d, rocky mesa samples %d\n",
                ergShare * 100.0, ergSlipPureSand, ergSlipChecked, rockyMesaCount);
    CHECK(ergShare > 0.45 && ergShare < 0.78);
    CHECK(ergSlipChecked > 5);
    CHECK(ergSlipPureSand == ergSlipChecked);
    CHECK(rockyMesaCount > 50);

    // 2) Pelagos (Ocean): broad shallow turquoise lagoons, gentle buildable islands, white sandy beaches,
    //    and lush green inland hills.
    const TerrainModel ocean(makeOceanParams(510000.0, 47));
    int shallowLagoon = 0;
    int buildableFlat = 0;
    int whiteBeach = 0;
    int lushHill = 0;
    for (int i = 0; i < 8000; ++i) {
        const Vec3d dir = rng.direction();
        const TerrainSample s = ocean.sampleAt(dir);
        if (s.heightM >= -6.5 && s.heightM < -0.2) {
            ++shallowLagoon;
        } else if (s.heightM > 0.5) {
            const double slope = ocean.slopeDegAt(dir, 12.0);
            const GroundMix m = groundMixAt(ocean, dir, s, slope);
            if (s.heightM >= 2.0 && s.heightM <= 24.0 && slope < 12.0) {
                ++buildableFlat;
            }
            if (s.heightM <= 9.0 && m.sand > 0.55) {
                ++whiteBeach;
            }
            if (s.heightM > 18.0 && s.heightM < 120.0 && slope < 26.0 && m.rock < 0.15) {
                ++lushHill;
            }
        }
    }
    std::printf("    Pelagos: shallow lagoons %d, buildable flats %d, white beaches %d, lush hills %d\n",
                shallowLagoon, buildableFlat, whiteBeach, lushHill);
    CHECK(shallowLagoon > 80);
    CHECK(buildableFlat > 30);
    CHECK(whiteBeach > 15);
    CHECK(lushHill > 80);

    // 3) Vesper (Alpine): snow blankets most terrain, lowest warm valleys still occasionally show
    //    green alpine grass fields, and dark boreal conifers thrive inside snowy valleys.
    const TerrainModel alpine(makeAlpineParams(210000.0, 37));
    int alpineLand = 0;
    int alpineSnowy = 0;
    int lowGrassValleys = 0;
    int snowyForest = 0;
    int bare = 0, buried = 0, partial = 0;
    // Broad limits isolate the snow response from slope and moisture tests.
    ScatterLayer rock;
    rock.clusterWavelengthM = 0.;
    rock.minMoisture = -1.;
    rock.minTempC = -90.;
    rock.maxSlopeDeg = 70.;
    ScatterLayer grass = rock;
    grass.snowSensitive = true;
    for (int i = 0; i < 6000; ++i) {
        const Vec3d dir = rng.direction();
        const TerrainSample s = alpine.sampleAt(dir);
        if (s.underWater()) {
            continue;
        }
        ++alpineLand;
        const double slope = alpine.slopeDegAt(dir, 10.0);
        const GroundMix m = groundMixAt(alpine, dir, s, slope);
        const double cover = snowCoverAt(alpine, dir, s.heightM, slope, alpine.climateAt(dir, s.heightM));
        CHECK(std::abs(m.snow - cover) < 1.e-10);
        const double total = scatterDensityAt(alpine, rock, dir, s, slope);
        const double low = scatterDensityAt(alpine, grass, dir, s, slope);
        CHECK(low >= 0. && low <= total);
        if (total > .01) {
            if (cover >= .77) {
                ++buried;
                CHECK(low == 0.);
            } else if (cover <= .09) {
                ++bare;
                CHECK(low == total);
            } else {
                ++partial;
                CHECK(low > 0. && low < total);
            }
        }
        if (m.snow > 0.55) {
            ++alpineSnowy;
        }
        if (s.heightM < 260.0 && m.snow < 0.25 && m.rock < 0.35) {
            ++lowGrassValleys;
        }
        if (m.snow > 0.55 && m.forest > 0.30) {
            ++snowyForest;
        }
    }
    const double snowShare = alpineLand > 0 ? static_cast<double>(alpineSnowy) / alpineLand : 0.0;
    std::printf("    Vesper: snowy land %.0f%% (%d/%d), low green valleys %d, boreal conifers in snow %d\n",
                snowShare * 100.0, alpineSnowy, alpineLand, lowGrassValleys, snowyForest);
    CHECK(snowShare > 0.50);
    CHECK(lowGrassValleys > 20);
    CHECK(snowyForest > 30);
    std::printf("    Understory in clear, partial and buried sites: %d %d %d\n", bare, partial, buried);
    CHECK(bare > 10 && partial > 10 && buried > 100);
}

TEST(pass4_kharis_dune_angle_of_repose_and_pelagos_gentle_shores) {
    // 1) Kharis (Desert): pure erg dunes stay at realistic 25..34 deg angle of repose (< 0.5% > 36 deg),
    //    never show rock blotches when ergSand >= 0.55 regardless of slope, while non-erg mesas stay rocky.
    const TerrainModel kharis(makeDesertParams(380000.0, 73));
    TestRandom rng(404);
    int pureErg = 0;
    int slip24to34 = 0;
    int over36 = 0;
    int nonErgRocky = 0;
    for (int i = 0; i < 12000; ++i) {
        const Vec3d dir = rng.direction();
        const double dp = kharis.duneProvinceAt(dir);
        const TerrainSample s = kharis.sampleAt(dir);
        const double sl = kharis.slopeDegAt(dir, 4.0);
        if (dp > 0.75 && s.mountain < 0.10) {
            ++pureErg;
            if (sl >= 24.0 && sl <= 34.0) {
                ++slip24to34;
            }
            if (sl > 36.0) {
                ++over36;
            }
            // Verify groundMixAt suppresses rock to 0.0 and keeps sand = 1.0 even at steep test slope.
            const GroundMix gm = groundMixAt(kharis, dir, s, 48.0);
            CHECK(gm.rock < 1.0e-6);
            CHECK(gm.sand > 1.0 - 1.0e-6);
        } else if (dp < 0.20 && sl > 28.0) {
            const GroundMix gm = groundMixAt(kharis, dir, s, sl);
            if (gm.rock > 0.75) {
                ++nonErgRocky;
            }
        }
    }
    const double over36Rate = pureErg > 0 ? static_cast<double>(over36) / static_cast<double>(pureErg) : 1.0;
    std::printf("    Kharis pure erg: %d pts, slip[24..34]=%d, >36=%.2f%% (%d), non-erg rocky=%d\n",
                pureErg, slip24to34, over36Rate * 100.0, over36, nonErgRocky);
    CHECK(pureErg > 500);
    CHECK(slip24to34 > 40);
    CHECK(over36Rate < 0.005);
    CHECK(nonErgRocky > 100);

    // 2) Pelagos (Ocean): archipelago shores ease gently into wide sandy beaches with no abrupt
    //    dark coastal bluff walls along the Shot 1 atoll fan or across planet-wide shores.
    const TerrainModel pelagos(makeOceanParams(510000.0, 89));
    const double r = pelagos.radiusM();
    const Vec3d cam = normalized(Vec3d(0.991159, 0.008138, -0.132432));
    const Vec3d look = normalized(Vec3d(0.087835, 0.707852, 0.700879));
    const Vec3d right = normalized(cross(look, cam));
    double maxFanSlope = 0.0;
    for (int fy = 10; fy <= 450; fy += 10) {
        for (int fx = -250; fx <= 250; fx += 10) {
            const Vec3d dir = normalized(cam + look * (static_cast<double>(fy) / r) +
                                         right * (static_cast<double>(fx) / r));
            if (pelagos.heightAt(dir) <= 0.0) {
                continue;
            }
            const double sl = pelagos.slopeDegAt(dir, 4.0);
            if (sl > maxFanSlope) {
                maxFanSlope = sl;
            }
        }
    }
    int shorePts = 0;
    int shoreSteep35 = 0;
    for (int i = 0; i < 12000; ++i) {
        const Vec3d dir = rng.direction();
        const double h = pelagos.heightAt(dir);
        if (h > 0.2 && h < 25.0) {
            ++shorePts;
            if (pelagos.slopeDegAt(dir, 6.0) > 35.0) {
                ++shoreSteep35;
            }
        }
    }
    const double steep35Rate = shorePts > 0 ? static_cast<double>(shoreSteep35) / static_cast<double>(shorePts) : 1.0;
    std::printf("    Pelagos Shot 1 fan maxSlope %.1f deg; planet shores >35d: %.2f%% (%d/%d)\n",
                maxFanSlope, steep35Rate * 100.0, shoreSteep35, shorePts);
    CHECK(maxFanSlope < 28.0);
    CHECK(shorePts > 500);
    CHECK(steep35Rate < 0.003);
}

TEST(pass5_vesper_cold_wintry_high_valleys_and_no_inland_sand) {
    // Regression test for Pass 5 Vesper ground character:
    // 1) Suppress warm sand completely at inland elevations (height > 18 m, including waterways).
    // 2) Keep dryness cold/moist (<= 0.35) so alpine ground never shifts into warm golden steppe.
    // 3) Transition smoothly into wintry snow & cold alpine rock above ~160..350 m so high valleys
    //    (400..700 m, including Shot 1) are genuinely wintry, while preserving green meadows < 120 m.
    const TerrainModel vesper(makeAlpineParams(210000.0, 79u));
    const double r = vesper.radiusM();

    // Check Vesper Shot 1 foreground ray (0..300 m).
    const Vec3d cam1 = normalized(Vec3d(-0.53989701960706493, 0.65824686969530877, -0.52461630431748474));
    const Vec3d look1 = normalized(Vec3d(-0.78198115188798156, -0.16160634724482092, 0.60198743061805882));
    for (int dist = 0; dist <= 300; dist += 25) {
        const Vec3d dir = normalized(cam1 + look1 * (static_cast<double>(dist) / r));
        const TerrainSample s = vesper.sampleAt(dir);
        const double sl = vesper.slopeDegAt(dir, 4.0);
        const GroundMix gm = groundMixAt(vesper, dir, s, sl);
        CHECK(gm.sand == 0.0);
        CHECK(gm.dryness <= 0.35);
        if (sl < 42.0) {
            CHECK(gm.snow > 0.95);
        }
    }

    // Planet-wide scan on Vesper.
    TestRandom rng(505);
    int inlandChecked = 0;
    int inlandSandViolations = 0;
    int highGentleChecked = 0;
    int highWintry = 0;
    int highWarmDry = 0;
    int lowGreenMeadows = 0;
    for (int i = 0; i < 10000; ++i) {
        const Vec3d dir = rng.direction();
        const TerrainSample s = vesper.sampleAt(dir);
        if (s.heightM <= 0.0) {
            continue;
        }
        const double sl = vesper.slopeDegAt(dir, 10.0);
        const GroundMix gm = groundMixAt(vesper, dir, s, sl);
        if (s.heightM > 18.0) {
            ++inlandChecked;
            if (gm.sand > 1.0e-6) {
                ++inlandSandViolations;
            }
        }
        if (!s.underWater() && s.heightM >= 400.0 && sl < 35.0) {
            ++highGentleChecked;
            if (gm.snow >= 0.90) {
                ++highWintry;
            }
            if (gm.dryness > 0.35) {
                ++highWarmDry;
            }
        }
        if (!s.underWater() && s.heightM > 2.0 && s.heightM < 120.0 && sl < 20.0) {
            const double grass = 1.0 - gm.snow - gm.rock - gm.sand - gm.forestFloor;
            if (grass > 0.25 && gm.dryness <= 0.35) {
                ++lowGreenMeadows;
            }
        }
    }
    std::printf("    Vesper Pass 5: inland>18m sand=%d/%d, high>=400m wintry=%d/%d (warmDry=%d), low<120m green meadows=%d\n",
                inlandSandViolations, inlandChecked, highWintry, highGentleChecked, highWarmDry, lowGreenMeadows);
    CHECK(inlandChecked > 1000);
    CHECK(inlandSandViolations == 0);
    CHECK(highGentleChecked > 500);
    CHECK(highWintry == highGentleChecked);
    CHECK(highWarmDry == 0);
    CHECK(lowGreenMeadows > 20);
}

TEST(ground_growth_creates_glades_and_understory_without_lod_or_face_seams) {
    double meadow = 0., woods = 0., low = 0., high = 0., wet = 0., dry = 0.;
    double minWood = 1., maxWood = 0., minFern = 1., maxFern = 0.;
    for (int i = 0; i < 800; ++i) {
        const Vec3d p{456782., 456782. + i * 0.5 - 200., 60.};
        const GroundGrowth a = groundGrowthAt(p, 123, 0., 0.);
        const GroundGrowth b = groundGrowthAt(p, 123, 1., 0.);
        const GroundGrowth c = groundGrowthAt(p + Vec3d{0.0001, 0., 0.}, 123, 1., 0.);
        const GroundGrowth d = groundGrowthAt(p, 123, 1., 1.);
        CHECK(a.grassChance >= b.grassChance && a.grassChance <= 1. && b.grassChance > 0.);
        CHECK(a.grassHeight >= b.grassHeight && b.grassHeight > 0.);
        CHECK(a.grassSpread >= b.grassSpread && b.grassSpread > 0.);
        CHECK(a.litter == 0. && b.litter >= 0.45 && b.litter <= 1.);
        CHECK(a.shade <= b.shade && b.shade <= 1. && a.shade >= 0.);
        CHECK(a.senescence >= b.senescence && b.senescence >= d.senescence);
        CHECK(std::abs(std::sin(b.phase)-std::sin(c.phase)) < .001);
        CHECK(a.phase == d.phase && std::abs(a.phase) <= kPi);
        CHECK(std::abs(b.senescence-c.senescence) < .001);
        CHECK(std::fabs(c.grassChance - b.grassChance) < 0.001);
        CHECK(b.fronds <= d.fronds && b.fronds >= 0. && d.fronds <= 1.);
        minWood = b.grassChance < minWood ? b.grassChance : minWood;
        maxWood = b.grassChance > maxWood ? b.grassChance : maxWood;
        minFern = b.fronds < minFern ? b.fronds : minFern;
        maxFern = b.fronds > maxFern ? b.fronds : maxFern;
        meadow += a.grassChance;
        woods += b.grassChance;
        low += b.grassHeight;
        high += a.grassHeight;
        wet += d.fronds;
        dry += b.fronds;
    }
    CHECK(woods < meadow * 0.55 && low < high * 0.8);
    CHECK(wet > dry && maxFern - minFern > 0.65);
    CHECK(maxWood - minWood > 0.42);
}

TEST(scatter_returns_original_ground_for_each_survivor) {
    const TerrainModel terrain = makeMeshTestTerrain();
    ScatterLayer plants;
    plants.spacingM = 7.;
    plants.clusterWavelengthM = 0.;
    std::vector<ScatterInstance> instances;
    std::vector<ScatterGround> samples;
    for (int i = 0; i < 100 && instances.size() < 20; ++i) {
        scatterNode(terrain, makeNode(i % 6, 10, i * 23 % 1024, i * 91 % 1024), plants, instances, &samples);
        CHECK(samples.size() == instances.size());
    }
    CHECK(instances.size() >= 20);
    for (size_t i = 0; i < samples.size(); ++i) {
        const Vec3d dir = normalized(instances[i].position);
        const auto check = terrain.sampleAt(dir);
        CHECK(std::fabs(samples[i].sample.heightM - check.heightM) < 1.e-5);
        CHECK(std::fabs(samples[i].slopeDeg - terrain.slopeDegAt(dir)) < 1.e-4);
        CHECK(!samples[i].sample.underWater());
    }
}


TEST(tree_profiles_preserve_stand_growth_and_scale_collision_with_bark) {
    CHECK(timberForMesh("sm_fir_a") == Timber::CanopyFir);
    CHECK(timberForMesh("sm_pine_b") == Timber::Pine);
    CHECK(timberForMesh("sm_fir_tree_01_a") == Timber::ScannedFir);
    CHECK(timberForMesh("sm_fir_sapling_medium_c") == Timber::YoungFir);
    CHECK(timberForMesh("sm_fir_apple") == Timber::Standard);

    for (int v = 0; v <= 12; ++v) {
        const double draw = v / 12.;
        double prev = 0.;
        for (int i = 0; i <= 100; ++i) {
            const double growth = 0.54 + i * 0.0081;
            const auto canopy = shapeTree(Timber::CanopyFir, 41.8, growth, draw);
            const auto pine = shapeTree(Timber::Pine, 23.7, growth, draw);
            const auto adult = shapeTree(Timber::ScannedFir, 18.8, growth, draw);
            const auto young = shapeTree(Timber::YoungFir, 12.4, growth, draw);
            CHECK(canopy.vertical > prev);
            prev = canopy.vertical;
            CHECK(canopy.vertical * 41.8 < 38.);
            CHECK(canopy.trunkDiameterM < 1.08);
            CHECK(canopy.trunkDiameterM > pine.trunkDiameterM);
            CHECK(adult.trunkDiameterM > young.trunkDiameterM);
            CHECK(young.sinkM >= young.vertical * .234);
            CHECK_NEAR(pine.trunkDiameterM / pine.radial, .97, 1e-8);
            CHECK_NEAR(adult.trunkDiameterM / adult.radial, .265, 1e-8);
            CHECK_NEAR(young.trunkDiameterM / young.radial, .104, 1e-8);
            for (const TreeShape& shape : {canopy, pine, adult, young}) {
                CHECK(shape.postHeightM <= 6. && shape.postHeightM > 3.);
                CHECK(shape.sinkM > 0. && shape.sinkM < .35);
                CHECK(std::abs(shape.leanRad) < .09);
            }
            const auto unchanged = shapeTree(Timber::Standard, 14., growth, draw);
            CHECK_NEAR(unchanged.radial, growth * 1.3, 1e-8);
            CHECK_NEAR(unchanged.trunkDiameterM, .42 * growth * 1.3, 1e-8);
        }
    }
}
