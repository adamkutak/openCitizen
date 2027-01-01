// The painted trees that stand (Tools/planet/stood_crowns.hlsl, one text for the shader and for here): a wood is one wood whatever cell asks, never lit by nonsense, dark toward a low sun and light with it behind.
#include "TestHarness.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace stood {
using uint = uint32_t;
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float clamp(float a, float lo, float hi) { return std::clamp(a, lo, hi); }
inline float saturate(float a) { return clamp(a, 0.f, 1.f); }
inline float smoothstep(float a, float b, float x) { const float t = saturate((x - a) / (b - a)); return t * t * (3.f - 2.f * t); }
inline float max(float a, float b) { return std::max(a, b); }
inline float min(float a, float b) { return std::min(a, b); }
using std::exp; using std::floor; using std::sqrt; using std::abs;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#define STOOD_WOOD float wood,
#define STOOD_PASS wood,
#define STOOD_STANDS(u, v) wood
#define STOOD_HERE wood
#include "../../Tools/planet/stood_crowns.hlsl"
#pragma GCC diagnostic pop

struct Place { float x, y, down, sunUp, aside; };
inline FStoodCrowns at(const Place& p, float wood, float needles, int cellX, int cellY) {
    const float cell = 6.f, e = p.down * .0174533f, h = p.sunUp * .0174533f, a = p.aside * .0174533f;
    FStoodCrowns t; t.Look(wood, cellX, cellY, p.x / cell - float(cellX), p.y / cell - float(cellY), cell, 0.f, -1.f, std::sin(e), std::cos(h) * std::sin(a), std::cos(h) * std::cos(a), std::sin(h), 22.f, needles, 1.f);
    return t;
}
inline double mean(float down, float sunUp, float aside, float needles) {
    double sum = 0.; int n = 0;
    for (float y = 0.f; y < 90.f; y += .83f) { for (float x = 0.f; x < 90.f; x += .77f) { const Place p{x + 300.f, y + 300.f, down, sunUp, aside}; sum += static_cast<double>(at(p, 1.f, needles, int(std::floor(p.x / 6.f)), int(std::floor(p.y / 6.f))).sunny); ++n; } }
    return sum / n;
}
} // namespace stood

TEST(stood_crowns_are_whole_across_cells) {
    using namespace stood;
    int off = 0, asked = 0; bool sound = true;
    for (const float down : {12.f, 30.f, 50.f, 80.f}) {
        for (int k = 0; k < 400; ++k) {
            // Two places a hair apart on both sides of a border between cells.
            const float along = 303.f + .37f * float(k);
            const FStoodCrowns a = at({360.f - .0005f, along, down, 25.f, 70.f}, .95f, .6f, 59, int(std::floor(along / 6.f))), b = at({360.f + .0005f, along, down, 25.f, 70.f}, .95f, .6f, 60, int(std::floor(along / 6.f)));
            ++asked; off += std::fabs(a.high - b.high) > .06f || a.lotA != b.lotA;
            for (const float v : {a.sunny, a.sky, a.high, a.hit}) { sound = sound && std::isfinite(v) && v >= 0.f && v <= 1.f; }
        }
    }
    CHECK(sound);
    CHECK(off < asked / 25);
}

TEST(stood_crowns_are_dark_toward_a_low_sun) {
    using namespace stood;
    for (const float needles : {0.f, 1.f}) {
        for (const float down : {15.f, 45.f}) {
            const double toward = mean(down, 15.f, 0.f, needles), behind = mean(down, 15.f, 180.f, needles);
            CHECK(behind > 2. * toward);
        }
    }
}

TEST(no_wood_no_stood_crowns) {
    using namespace stood;
    const FStoodCrowns t = at({303.f, 304.f, 60.f, 40.f, 60.f}, 0.f, 1.f, 50, 50);
    CHECK(t.hit == 0.f);
    CHECK(t.sunny > .6f);
}
