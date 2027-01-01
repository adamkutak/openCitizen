// Minimal dependency-free test harness for the standalone core tests.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "PlanetTypes.h"

struct TestCase {
    const char* name;
    void (*fn)();
};

std::vector<TestCase>& testRegistry();
extern int gTestFailures;
extern int gTestChecks;

// A file name of this run alone: the parts run side by side in one folder, and one deleted the map that another was just reading.
inline std::string ownFile(const char* name) {
    static const unsigned lot = std::random_device{}();
    return "Intermediate/Standalone/" + std::string(name) + "_" + std::to_string(lot) + ".pnat";
}

struct TestRegistrar {
    TestRegistrar(const char* name, void (*fn)()) { testRegistry().push_back(TestCase{name, fn}); }
};

#define TEST(name)                                              \
    static void test_##name();                                  \
    static TestRegistrar registrar_##name(#name, &test_##name); \
    static void test_##name()

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++gTestChecks;                                                       \
        if (!(cond)) {                                                       \
            ++gTestFailures;                                                 \
            std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                                        \
    do {                                                                                             \
        ++gTestChecks;                                                                               \
        const double checkA = (a);                                                                   \
        const double checkB = (b);                                                                   \
        if (!(std::fabs(checkA - checkB) <= (eps))) {                                                \
            ++gTestFailures;                                                                         \
            std::printf("    FAIL %s:%d: %s = %.12g, expected %.12g (+-%g)\n", __FILE__, __LINE__,   \
                        #a, checkA, checkB, static_cast<double>(eps));                               \
        }                                                                                            \
    } while (0)

// Repeatable random numbers for tests.
struct TestRandom {
    uint64_t state;

    explicit TestRandom(uint64_t seed) : state(seed) {}

    double unit() {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
    }

    double range(double lo, double hi) { return lo + (hi - lo) * unit(); }

    // Uniformly distributed direction on the unit sphere.
    planet::Vec3d direction() {
        const double z = range(-1.0, 1.0);
        const double phi = range(0.0, 2.0 * planet::kPi);
        const double r = std::sqrt(1.0 - z * z);
        return planet::Vec3d(r * std::cos(phi), r * std::sin(phi), z);
    }
};
