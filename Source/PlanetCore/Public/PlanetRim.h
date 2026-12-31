// The strip of land along a city's outermost floors: it rises or falls to their edge, so that no step and no ditch stands between lawn and paving. Built
// once from the file its city gives (Tools/planet/make_rim.py), then shared by all who ask for the ground; metres on the site's east/north plane, floors over that plane.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace planet {

class RimStrip {
    static constexpr int kSide = 10;                      // cells to a block
    static constexpr int kBlocks = 220;                   // blocks to a side
    static constexpr int kMiddle = kBlocks * kSide / 2;   // (one to a line: MSVC refuses several in an exported class)
    struct Cell { float floor = 0.f, share = 0.f; bool land = false; };
    std::vector<int32_t> blocks;
    std::vector<Cell> cells;
    double step = 5.;

    const Cell* at(int i, int j) const {
        i += kMiddle; j += kMiddle;
        if (i < 0 || j < 0 || i >= kBlocks * kSide || j >= kBlocks * kSide) { return nullptr; }
        const int32_t block = blocks[static_cast<size_t>(j / kSide * kBlocks + i / kSide)];
        return block < 0 ? nullptr : &cells[static_cast<size_t>(block + j % kSide * kSide + i % kSide)];
    }

public:
    struct Box { float east, north, halfX, halfY, cosYaw, sinYaw, kind; }; // kind 2: a small landing place (its middle and half size); the city clears its own floors and plots
    struct Road { float east0, north0, east1, north1, half; };
    std::vector<Box> boxes;
    std::vector<Road> roads;

    static std::shared_ptr<const RimStrip> read(const uint8_t* data, size_t size) {
        int32_t many[3]; double step = 0.;
        if (size < 24 || std::memcmp(data, "RIM1", 4) != 0) { return nullptr; }
        std::memcpy(many, data + 4, 12); std::memcpy(&step, data + 16, 8);
        if (many[0] < 1 || many[1] < 0 || many[2] < 0 || many[0] > 4000000 || many[1] > 1000000 || many[2] > 1000000 || !(step > .5 && step < 50.)
            || size != 24u + 12u * static_cast<size_t>(many[0]) + sizeof(Box) * static_cast<size_t>(many[1]) + sizeof(Road) * static_cast<size_t>(many[2])) { return nullptr; }
        auto out = std::make_shared<RimStrip>(); out->step = step; out->blocks.assign(kBlocks * kBlocks, -1);
        const uint8_t* q = data + 24;
        for (int32_t k = 0; k < many[0]; ++k, q += 12) {
            int16_t row, column; float floor, away; std::memcpy(&row, q, 2); std::memcpy(&column, q + 2, 2); std::memcpy(&floor, q + 4, 4); std::memcpy(&away, q + 8, 4);
            const int i = column + kMiddle, j = row + kMiddle;
            if (i < 0 || j < 0 || i >= kBlocks * kSide || j >= kBlocks * kSide || !std::isfinite(floor) || !std::isfinite(away)) { return nullptr; }
            int32_t& block = out->blocks[static_cast<size_t>(j / kSide * kBlocks + i / kSide)];
            if (block < 0) { block = static_cast<int32_t>(out->cells.size()); out->cells.resize(out->cells.size() + kSide * kSide); }
            // Whole up to four metres from the floor, nothing from eighteen on.
            const float t = std::clamp(1.f - (away - 4.f) / 14.f, 0.f, 1.f);
            out->cells[static_cast<size_t>(block + j % kSide * kSide + i % kSide)] = {floor, t * t * (3.f - 2.f * t), away > 0.f};
        }
        out->boxes.resize(static_cast<size_t>(many[1])); if (many[1]) { std::memcpy(out->boxes.data(), q, sizeof(Box) * out->boxes.size()); q += sizeof(Box) * out->boxes.size(); }
        out->roads.resize(static_cast<size_t>(many[2])); if (many[2]) { std::memcpy(out->roads.data(), q, sizeof(Road) * out->roads.size()); }
        return out;
    }

    // Whether a place lies in the open land along the paving, forty metres wide.
    bool outside(double east, double north) const { const Cell* c = at(static_cast<int>(std::lround(east / step)), static_cast<int>(std::lround(north / step))); return c && c->land; }

    // How far from the middle of the nearest small landing place out there (metres): no wood stands round it.
    double toQuietPlace(double east, double north) const { double d = 1.0e9; for (const Box& b : boxes) { if (b.kind == 2.f) { d = std::min(d, std::hypot(east - static_cast<double>(b.east), north - static_cast<double>(b.north))); } } return d; }

    // The ground at a place of the strip, from what it would be without it, over the sea (plateM: how high the site's plane lies there). Where a wall holds the floor (seven metres over the
    // land, four under it) the land stays, and gives way to that smoothly; and it stays at the water.
    double raise(double east, double north, double plateM, double landM) const {
        const double x = east / step, y = north / step, i = std::floor(x), j = std::floor(y);
        double share = 0., floor = 0.;
        for (int k = 0; k < 4; ++k) {
            const Cell* c = at(static_cast<int>(i) + (k & 1), static_cast<int>(j) + (k >> 1));
            if (!c || c->share <= 0.f) { continue; }
            const double w = (k & 1 ? x - i : 1. - x + i) * (k >> 1 ? y - j : 1. - y + j) * static_cast<double>(c->share);
            share += w; floor += w * static_cast<double>(c->floor);
        }
        if (share <= 0.) { return landM; }
        const double up = plateM + floor / share - .12 - landM;
        const auto ease = [](double a, double b, double v) { const double t = std::clamp((v - a) / (b - a), 0., 1.); return t * t * (3. - 2. * t); };
        return landM + up * share * std::clamp((7. - up) / 3., 0., 1.) * std::clamp((up + 4.) / 2., 0., 1.) * ease(.2, .8, landM);
    }
};

} // namespace planet
