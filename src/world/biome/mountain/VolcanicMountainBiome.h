#pragma once

#include "../Biome.h"

// Tall continent peaks transformed into a hell-rock volcanic mountain.
class VolcanicMountainBiome : public Biome
{
public:
    const char* getName() override { return "Volcanic Mountain"; }

    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;

    float idealTemp()     const override { return 1.0f; }
    float idealHumidity() const override { return 0.0f; }
    float idealPeaks()    const override { return 1.0f; }
};
