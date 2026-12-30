#pragma once

#include "../Biome.h"

// Sub-biome "Frost Mountain" — massif salju/es yang lebih tinggi dan lebih
// jarang dari Volcanic Mountain, tumbuh hanya di puncak continent tertinggi
// dan selalu jauh dari gunung vulkanik. Puncaknya tumpul (bermulut), badannya
// gemuk dengan bahu tebal, dan kelompok ice spike berada di cirque / bahu /
// lereng gletser, bukan di puncak.
class FrostMountainBiome : public Biome
{
public:
    const char* getName() override { return "Frost Mountain"; }
    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;
    float idealTemp()     const override { return 0.05f; }
    float idealHumidity() const override { return 0.70f; }
    float idealPeaks()    const override { return 1.00f; }
};
