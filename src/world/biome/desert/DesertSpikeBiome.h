#pragma once

#include "../Biome.h"

class DesertSpikeBiome : public Biome
{
public:
    const char* getName() override { return "Desert Spike"; }

    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;

    float idealTemp()     const override { return 0.95f; }
    float idealHumidity() const override { return 0.05f; }
    float idealPeaks()    const override { return 0.25f; }
};
