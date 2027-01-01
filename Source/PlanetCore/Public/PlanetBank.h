// The river bank under a city's quay walls. The city's own grid of heights has a point every 16 m; a wall that runs across it got a pointed heap at every
// corner. This strip lays a bank there that follows the wall. Built once from the file its city gives (meridian_bank.bnk), then shared by all who ask.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace planet {

class BankStrip {
    static constexpr int kSide = 10;                      // cells to a block
    static constexpr int kBlocks = 340;                   // blocks to a side
    static constexpr int kMiddle = kBlocks * kSide / 2;
    struct Cell { float height = 0.f, share = 0.f; };
    std::vector<int32_t> blocks;
    std::vector<Cell> cells;
    double step = 2.5;

    const Cell* at(int i, int j) const {
        i += kMiddle; j += kMiddle;
        if (i < 0 || j < 0 || i >= kBlocks * kSide || j >= kBlocks * kSide) { return nullptr; }
        const int32_t block = blocks[static_cast<size_t>(j / kSide * kBlocks + i / kSide)];
        return block < 0 ? nullptr : &cells[static_cast<size_t>(block + j % kSide * kSide + i % kSide)];
    }

public:
    size_t count = 0;

    // "BNK1", int32 cells, double step (metres); a cell: int16 east and north of the site's middle (in steps), int16 height over the sea (cm), uint8 share, uint8 0.
    static std::shared_ptr<const BankStrip> read(const uint8_t* data, size_t size) {
        int32_t many; double step;
        if (size < 16 || std::memcmp(data, "BNK1", 4) != 0) { return nullptr; }
        std::memcpy(&many, data + 4, 4); std::memcpy(&step, data + 8, 8);
        if (many < 1 || many > 4000000 || !(step > .5 && step < 20.) || size != 16u + 8u * static_cast<size_t>(many)) { return nullptr; }
        auto out = std::make_shared<BankStrip>(); out->step = step; out->count = static_cast<size_t>(many); out->blocks.assign(kBlocks * kBlocks, -1);
        for (const uint8_t* q = data + 16; q < data + size; q += 8) {
            int16_t east, north, height; std::memcpy(&east, q, 2); std::memcpy(&north, q + 2, 2); std::memcpy(&height, q + 4, 2);
            const int i = east + kMiddle, j = north + kMiddle;
            if (i < 0 || j < 0 || i >= kBlocks * kSide || j >= kBlocks * kSide) { return nullptr; }
            int32_t& block = out->blocks[static_cast<size_t>(j / kSide * kBlocks + i / kSide)];
            if (block < 0) { block = static_cast<int32_t>(out->cells.size()); out->cells.resize(out->cells.size() + kSide * kSide); }
            out->cells[static_cast<size_t>(block + j % kSide * kSide + i % kSide)] = {static_cast<float>(height) * .01f, static_cast<float>(q[6]) / 255.f};
        }
        return out;
    }

    // The ground at a place, from what it would be without the strip (metres over the sea); wild is how much of the natural land's own detail stays.
    double lay(double east, double north, double landM, double& wild, double* much = nullptr) const { // (much: how much of the bank there is, 0 to 1)
        const double x = east / step, y = north / step, i = std::floor(x), j = std::floor(y);
        if (!(std::abs(x) < 1.e6 && std::abs(y) < 1.e6)) { return landM; }
        double share = 0., height = 0.;
        for (int k = 0; k < 4; ++k) {
            const Cell* c = at(static_cast<int>(i) + (k & 1), static_cast<int>(j) + (k >> 1));
            if (!c || c->share <= 0.f) { continue; }
            const double w = (k & 1 ? x - i : 1. - x + i) * (k >> 1 ? y - j : 1. - y + j) * static_cast<double>(c->share);
            share += w; height += w * static_cast<double>(c->height);
        }
        if (share <= 0.) { return landM; }
        wild = std::min(wild, 1. - share);
        if (much) { *much = std::max(*much, std::min(share, 1.)); }
        return landM + (height / share - landM) * share;
    }
};

} // namespace planet
