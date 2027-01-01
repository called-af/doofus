#pragma once

#include "../block/BlockType.h"

// Maximum disjoint vertical ice-spike intervals tracked for one world column.
static constexpr int kMaxFrostSpikeSpans = 8;

struct FrostSpikeSpan
{
    int bottomY = 0;
    int topY = 0;
    bool tipDown = false; // hanging icicle: the sharp tip points down
};

// Per-column sample for the Frost Mountain biome that grows on the tallest
// continent peaks. The massif is a fat, blunt-topped union of peaks with thick
// shoulders and rock ribs; one flank carries a carved cirque bowl whose floor
// holds a flat frozen lake. Ice spikes live around the cirque head, the
// shoulder cliffs (hanging icicles), the broken glacier slope and the talus
// foreground — never on the summit itself.
struct FrostColumnSample
{
    float mask = 0.0f;        // 0 = outside; 0..1 transition; 1 = frost core
    float heightOffset = 0.0f; // additive union-of-mountains height at this column
    float cirqueMask = 0.0f;  // 0..1 carved cirque bowl intensity
    float lakeMask = 0.0f;    // 0..1 frozen-lake flattening inside the cirque
    float canyonMask = 0.0f;  // 0..1 inter-arm valley depth (1 = deep canyon floor)
    float boulderMask = 0.0f; // 0..1 rock outcrop/boulder profile at this column
    float crackMask = 0.0f;   // 0..1 radial snow fracture around boulders

    int spikeSpanCount = 0;
    FrostSpikeSpan spikeSpans[kMaxFrostSpikeSpans];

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

    const FrostSpikeSpan *spikeSpanAt(int y) const
    {
        for (int i = 0; i < spikeSpanCount; ++i)
        {
            if (y >= spikeSpans[i].bottomY && y <= spikeSpans[i].topY)
                return &spikeSpans[i];
        }
        return nullptr;
    }
};

class FrostMountain
{
public:
    static FrostColumnSample sampleColumn(int worldX, int worldZ);

    static float getMask(int worldX, int worldZ);
    // Cheap broad-phase test before computing per-column frost noise.
    static bool mayCoverColumn(int worldX, int worldZ);
    static bool isActiveAt(int worldX, int worldZ);

    // Apply the frost union-of-mountains height on top of the raw continent
    // height. Returns rawHeight unchanged outside the frost biome.
    static int applyTerrainHeight(int rawHeight, const FrostColumnSample &sample);

    // Material helpers shared by voxel generation, LOD meshing and queries.
    static BlockType sampleSurfaceBlock(int worldX, int worldZ, int topY,
                                        float mask, float cirque, float lake,
                                        float canyon = 0.0f, float boulder = 0.0f,
                                        float crack = 0.0f);
    static BlockType sampleVeneerBlock(int worldX, int worldZ, int y, int topY,
                                       float mask, float cirque, float lake,
                                       float canyon = 0.0f, float boulder = 0.0f,
                                       float crack = 0.0f);
    static BlockType sampleBodyBlock(int worldX, int worldZ, int y, int topY,
                                     float mask, float cirque,
                                     float canyon = 0.0f);
    static BlockType sampleSpikeBlock(int worldX, int worldZ, int y,
                                      const FrostSpikeSpan &span);
    static BlockType sampleSolidBlock(int worldX, int worldZ, int y);
};
