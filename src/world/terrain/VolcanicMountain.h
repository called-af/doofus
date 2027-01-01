#pragma once

#include "../block/BlockType.h"
#include "../liquid/LiquidType.h"

// Maximum disjoint vertical spike intervals tracked for one world column.
static constexpr int kMaxVolcanicSpikeSpans = 8;

struct VolcanicSpikeSpan
{
    int bottomY = 0;
    int topY = 0;
};

// Per-column sample for the Volcanic Mountain biome that grows on tall
// continent peaks. The massif is a union of several peaks, its outer edge
// blends into normal mountain Stone, its centre is punched through the
// continent, and inward-pointing rock spikes ring the mouth, the inner shaft
// and the outer biome edge.
struct VolcanicColumnSample
{
    float mask = 0.0f;        // 0 = outside; 0..1 transition; 1 = volcanic core
    float heightOffset = 0.0f; // additive union-of-mountains height at this column
    bool hollow = false;      // column is part of the central through-hole
    bool hasStomach = false;  // column intersects the subterranean stomach chamber
    int stomachFloorY = 0;    // top of the stomach lava/crust basin floor
    int stomachCeilingY = 0;  // bottom of the solid mountain roof above the stomach

    int spikeSpanCount = 0;
    VolcanicSpikeSpan spikeSpans[kMaxVolcanicSpikeSpans];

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

    const VolcanicSpikeSpan *spikeSpanAt(int y) const
    {
        for (int i = 0; i < spikeSpanCount; ++i)
        {
            if (y >= spikeSpans[i].bottomY && y <= spikeSpans[i].topY)
                return &spikeSpans[i];
        }
        return nullptr;
    }
};

class VolcanicMountain
{
public:
    static VolcanicColumnSample sampleColumn(int worldX, int worldZ);

    static float getMask(int worldX, int worldZ);
    // Cheap broad-phase test: true only when a spawned layout footprint
    // could possibly reach this column.
    static bool mayCoverColumn(int worldX, int worldZ);
    static bool isActiveAt(int worldX, int worldZ);
    static bool isHollow(int worldX, int worldZ);

    // True when a spawned volcanic mountain layout center lies within
    // maxDist of the given world position. Used by the Frost Mountain cell
    // roll to keep the two massif variants far apart.
    static bool hasSpawnedCenterNear(float worldX, float worldZ, float maxDist);

    // Apply the volcanic union-of-mountains height on top of the raw continent
    // height. Returns rawHeight unchanged outside the volcanic biome.
    static int applyTerrainHeight(int rawHeight, const VolcanicColumnSample &sample);

    // Material helpers shared by voxel generation, LOD meshing and queries.
    static BlockType sampleBodyBlock(int worldX, int worldZ, int y, float mask);
    static BlockType sampleSpikeBlock(int worldX, int worldZ, int y, int spikeTopY);
    static BlockType sampleSolidBlock(int worldX, int worldZ, int y);
    static BlockType sampleStomachFloorBlock(int worldX, int worldZ);
    static LiquidType sampleStomachFloorLiquid(int worldX, int worldZ);
};
