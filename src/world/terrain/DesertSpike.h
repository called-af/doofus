#pragma once

#include "../block/BlockType.h"

static constexpr int kMaxDesertSpikeSpans = 8;

struct DesertSpikeSpan
{
    int bottomY = 0;
    int topY = 0;
};

struct DesertSpikeColumnSample
{
    float mask = 0.0f;         // 0 = outside; 0..1 = transition; 1 = core
    float transition = 0.0f;   // 0 = core; 0..1 outer skirt toward neighbor biome
    float heightOffset = 0.0f; // rocky mounds + boulders height offset
    float rockMask = 0.0f;     // 0..1 local rockiness (basalt/stone boulders & mounds)

    int spikeSpanCount = 0;
    DesertSpikeSpan spikeSpans[kMaxDesertSpikeSpans];

    bool hasSpikes() const { return spikeSpanCount > 0; }

    bool hasSpikeAt(int y) const
    {
        for (int i = 0; i < spikeSpanCount; ++i)
        {
            if (y >= spikeSpans[i].bottomY && y <= spikeSpans[i].topY)
                return true;
        }
        return false;
    }

    int highestSpikeTop() const
    {
        int best = -1;
        for (int i = 0; i < spikeSpanCount; ++i)
            best = (i == 0) ? spikeSpans[i].topY
                            : (spikeSpans[i].topY > best ? spikeSpans[i].topY : best);
        return best;
    }

    const DesertSpikeSpan *spikeSpanAt(int y) const
    {
        for (int i = 0; i < spikeSpanCount; ++i)
        {
            if (y >= spikeSpans[i].bottomY && y <= spikeSpans[i].topY)
                return &spikeSpans[i];
        }
        return nullptr;
    }
};

class DesertSpike
{
public:
    static DesertSpikeColumnSample sampleColumn(int worldX, int worldZ);
    static float getMask(int worldX, int worldZ);
    static bool isActiveAt(int worldX, int worldZ);

    static int applyTerrainHeight(int rawHeight, const DesertSpikeColumnSample &sample);

    static BlockType sampleBodyBlock(int worldX, int worldZ, int y, int topY,
                                     float mask, float rockMask,
                                     float transition = 0.0f);
    static BlockType sampleSpikeBlock(int worldX, int worldZ, int y,
                                      int spikeBottomY, int spikeTopY);
};
