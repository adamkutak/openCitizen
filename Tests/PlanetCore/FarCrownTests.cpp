// The trees painted on far ground (Tools/planet/far_crowns.hlsl, the very text the ground's shader has): each is drawn whole.
#include "TestHarness.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {
using uint = uint32_t;
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float saturate(float a) { return std::clamp(a, 0.0f, 1.0f); }
float clamp(float a, float lo, float hi) { return std::clamp(a, lo, hi); }
float smoothstep(float a, float b, float x) { const float t = saturate((x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }
using std::max; using std::sqrt;
// A wood that ends at a line aslant over the cells, and here and there a hard step in it: at the trunk alone it may count.
struct Wood {
    double x = 0.0, y = 0.0; // the place that asks, in cells
    float at(float fromU, float fromV) const { const double u = x - static_cast<double>(fromU), v = y - static_cast<double>(fromV); return u * 0.8 + v * 0.6 > 3.0 ? (std::fmod(std::fabs(std::floor(u / 5.0 + 0.3)), 2.0) > 0.5 ? 0.95f : 0.45f) : 0.0f; }
};
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#ifdef __clang__
#pragma clang diagnostic ignored "-Wfloat-conversion"
#pragma clang diagnostic ignored "-Wimplicit-float-conversion"
#pragma clang diagnostic ignored "-Wshadow"
#endif
#define CROWN_WOOD const Wood &wood,
#define CROWN_STANDS(u, v) wood.at(u, v)
#include "../../Tools/planet/far_crowns.hlsl"
#pragma GCC diagnostic pop

FFarCrowns ask(double x, double y, float viewU, float longer, float ragged, int around, float least = .26f) {
    FFarCrowns out; const double cx = std::floor(x), cy = std::floor(y);
    out.Grow(Wood{x, y}, static_cast<int>(cx), static_cast<int>(cy), static_cast<float>(x - cx), static_cast<float>(y - cy), 7.6f, viewU, std::sqrt(1.0f - viewU * viewU), longer, ragged, least, around);
    return out;
}
} // namespace

TEST(far_crowns_are_drawn_whole_across_their_cells) {
    // Asked with the cells round about or with twice as many: the same. So nothing a crown reaches is left to a cell that is not asked.
    int stands = 0, asked = 0;
    for (int k = 0; k < 40000; ++k) {
        const double x = 40.0 * std::fmod(k * 0.7548776662, 1.0), y = 40.0 * std::fmod(k * 0.5698402910, 1.0); const float view = static_cast<float>(std::fmod(k * 0.31, 1.0));
        const float longer = k % 2 ? 1.6f : 1.0f, ragged = k % 3 ? 1.5f : 0.6f; const FFarCrowns one = ask(x, y, view, longer, ragged, 1), two = ask(x, y, view, longer, ragged, 2);
        CHECK(one.high == two.high && one.shade == two.shade && one.lotA == two.lotA && one.outU == two.outU);
        ++asked; stands += one.high > 0.0f;
    }
    CHECK(stands > asked / 8 && stands < asked * 3 / 4);
    // The wide crowns of a closed wood as well (-ClosedWoods), and they hide more of the ground.
    int closed = 0;
    for (int k = 0; k < 40000; ++k) {
        const double x = 40.0 * std::fmod(k * 0.7548776662, 1.0), y = 40.0 * std::fmod(k * 0.5698402910, 1.0); const float view = static_cast<float>(std::fmod(k * 0.31, 1.0));
        const float longer = k % 2 ? 1.6f : 1.0f, ragged = k % 3 ? 1.5f : 0.6f; const FFarCrowns one = ask(x, y, view, longer, ragged, 1, -.45f), two = ask(x, y, view, longer, ragged, 2, -.45f);
        CHECK(one.high == two.high && one.shade == two.shade && one.lotA == two.lotA && one.outU == two.outU); closed += one.high > 0.0f;
    }
    CHECK(closed > stands * 5 / 4);
    // And those of uneven size and outline.
    int mixed = 0;
    for (int k = 0; k < 40000; ++k) {
        const double x = 40.0 * std::fmod(k * 0.7548776662, 1.0), y = 40.0 * std::fmod(k * 0.5698402910, 1.0); const float view = static_cast<float>(std::fmod(k * 0.31, 1.0));
        const float longer = k % 2 ? 1.6f : 1.0f, ragged = k % 3 ? 1.5f : 0.6f; const FFarCrowns one = ask(x, y, view, longer, ragged, 1, -1.45f), two = ask(x, y, view, longer, ragged, 2, -1.45f);
        CHECK(one.high == two.high && one.shade == two.shade && one.lotA == two.lotA && one.outU == two.outU); mixed += one.high > 0.0f;
    }
    CHECK(mixed > stands * 5 / 4);
    // And no step where one cell gives way to the next, nor where the wood itself changes at a stroke: a crown is its trunk's alone.
    float most = 0.0f;
    for (int k = 0; k < 40000; ++k) {
        const bool upright = k % 2 == 0; const double line = std::floor(40.0 * std::fmod(k * 0.7548776662, 1.0)), along = 40.0 * std::fmod(k * 0.5698402910, 1.0);
        const auto at = [&](double off) { return upright ? ask(line + off, along, 0.6f, 1.3f, 1.0f, 1) : ask(along, line + off, 0.6f, 1.3f, 1.0f, 1); };
        const FFarCrowns before = at(-1e-4), after = at(1e-4); most = std::max({most, std::fabs(before.high - after.high), std::fabs(before.shade - after.shade)});
    }
    CHECK(most < 0.01f);
    // Right across the border of the wood: the crowns of its last trees hang out over the open land, and are not cut along it.
    int over = 0; most = 0.0f;
    for (int k = 0; k < 20000; ++k) {
        const double s = 40.0 * std::fmod(k * 0.7548776662, 1.0), x = 3.0 * 0.8 - 0.6 * s, y = 3.0 * 0.6 + 0.8 * s;
        const FFarCrowns before = ask(x - 8e-5, y - 6e-5, 0.6f, 1.3f, 1.0f, 1), after = ask(x + 8e-5, y + 6e-5, 0.6f, 1.3f, 1.0f, 1);
        most = std::max({most, std::fabs(before.high - after.high), std::fabs(before.shade - after.shade)}); over += before.high > 0.05f;
    }
    CHECK(most < 0.01f); CHECK(over > 500);
}
