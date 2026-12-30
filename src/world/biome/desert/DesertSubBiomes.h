#pragma once

#include "../Biome.h"

class DesertCanyonBiome : public Biome
{
public:
    const char* getName() override { return "Desert Canyon"; }
    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;
    float idealTemp() const override { return 0.92f; }
    float idealHumidity() const override { return 0.08f; }
    float idealPeaks() const override { return 0.15f; }
};

class DesertOasisBiome : public Biome
{
public:
    const char* getName() override { return "Desert Oasis"; }
    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;
    float idealTemp() const override { return 0.78f; }
    float idealHumidity() const override { return 0.32f; }
    float idealPeaks() const override { return 0.0f; }
};

class DesertMesaBiome : public Biome
{
public:
    const char* getName() override { return "Desert Mesa"; }
    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;
    float idealTemp() const override { return 0.90f; }
    float idealHumidity() const override { return 0.10f; }
    float idealPeaks() const override { return 0.30f; }
};

class DesertBadlandsBiome : public Biome
{
public:
    const char* getName() override { return "Desert Badlands"; }
    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;
    float idealTemp() const override { return 0.94f; }
    float idealHumidity() const override { return 0.05f; }
    float idealPeaks() const override { return 0.35f; }
};
