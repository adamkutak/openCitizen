// The strip that lays an even river bank under a city's quay walls (PlanetBank.h).
#include "PlanetBank.h"
#include "PlanetTerrain.h"
#include "TestHarness.h"

#include <cmath>
#include <vector>

namespace {
// A strip 5 cells wide along the north axis, 4 m over the sea; its outermost cells have no share.
std::vector<uint8_t> bankFile(int many = 5 * 21) {
    std::vector<uint8_t> out(16 + 8 * static_cast<size_t>(5 * 21));
    const double step = 2.5; const int32_t count = many;
    std::memcpy(out.data(), "BNK1", 4); std::memcpy(out.data() + 4, &count, 4); std::memcpy(out.data() + 8, &step, 8);
    uint8_t* q = out.data() + 16;
    for (int j = -10; j <= 10; ++j) {
        for (int i = -2; i <= 2; ++i, q += 8) {
            const int16_t east = static_cast<int16_t>(i), north = static_cast<int16_t>(j), height = 400;
            std::memcpy(q, &east, 2); std::memcpy(q + 2, &north, 2); std::memcpy(q + 4, &height, 2);
            q[6] = std::abs(i) == 2 ? 0 : 255; q[7] = 0;
        }
    }
    return out;
}
} // namespace

TEST(river_bank_strip_lays_its_height_and_ends_softly) {
    const std::vector<uint8_t> file = bankFile();
    const auto strip = planet::BankStrip::read(file.data(), file.size());
    CHECK(strip != nullptr);
    if (!strip) { return; }
    double wild = 1.;
    CHECK(std::abs(strip->lay(0., 0., 11., wild) - 4.) < 1e-6);
    CHECK(wild < 1e-6);
    wild = 1.;
    CHECK(strip->lay(30., 0., 11., wild) == 11.); // far from it nothing changes, not even the last bit
    CHECK(wild == 1.);
    // across its edge the ground has no step
    double before = 0.;
    for (int k = 0; k <= 800; ++k) {
        double any = 1.;
        const double at = strip->lay(k * .01, .3, 11., any);
        if (k > 0) { CHECK(std::abs(at - before) < .05); }
        before = at;
    }
}

TEST(river_bank_strip_says_how_much_of_it_there_is) {
    const std::vector<uint8_t> file = bankFile();
    const auto strip = planet::BankStrip::read(file.data(), file.size());
    CHECK(strip != nullptr);
    if (!strip) { return; }
    CHECK(planet::TerrainSample().bankShare == 0.);
    double wild = 1., much = 0.;
    strip->lay(30., 0., 11., wild, &much);
    CHECK(much == 0.); // exactly nothing beside it
    strip->lay(0., 0., 11., wild, &much);
    CHECK(std::abs(much - 1.) < 1e-6);
    // it fades out without a step, and never leaves 0 to 1
    double before = 1.;
    for (int k = 0; k <= 800; ++k) {
        double any = 1., here = 0.;
        strip->lay(k * .01, .3, 11., any, &here);
        CHECK(here >= 0. && here <= 1. && std::abs(here - before) < .01);
        CHECK(std::abs(any - (1. - here)) < 1e-9);
        before = here;
    }
    CHECK(before == 0.);
}

TEST(river_bank_strip_refuses_a_damaged_file) {
    std::vector<uint8_t> file = bankFile();
    CHECK(planet::BankStrip::read(file.data(), file.size() - 1) == nullptr);
    CHECK(planet::BankStrip::read(file.data(), 8) == nullptr);
    file[0] = 'X';
    CHECK(planet::BankStrip::read(file.data(), file.size()) == nullptr);
    file = bankFile(106);
    CHECK(planet::BankStrip::read(file.data(), file.size()) == nullptr);
}
