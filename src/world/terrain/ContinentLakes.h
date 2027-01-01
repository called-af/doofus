#pragma once

#include "../block/BlockType.h"
#include "../liquid/LiquidType.h"
#include "TerrainSample.h"

#include <algorithm>

// Water-filled hollows on elevated continent highlands. One deterministic lake
// footprint is rolled per coarse cell, only where the surrounding terrain is
// higher (a natural basin) and the dominant biome family is Mountain/Plains.
struct ContinentLakeColumnSample
{
    bool active = false;
    int rawHeight = 0;   // continent height before the basin carve
    int groundTop = 0;   // carved ground surface (top solid block)
    int waterTop = -1;   // flat lake water surface (may be <= groundTop on shore)
    float mask = 0.0f;   // 1 at basin center, fading to 0 at the basin edge
    bool mountainFamily = false;

    bool hasWater() const
    {
        return active && waterTop > groundTop;
    }

    int highestSolidTop() const
    {
        if (!active)
            return rawHeight;
        return std::max(groundTop, waterTop);
    }
};

class ContinentLakes
{
public:
    // Sample a lake column. Terrain may be supplied by callers that already
    // sampled it; rawHeight <= 0 means "compute lazily only inside a lake cell".
    // overlaysKnownClear lets callers that already verified this column has no
    // Volcanic/Frost/Desert/DesertSpike/Hell-Pillar overlay skip the expensive
    // blockedByOverlay() re-check (which otherwise resamples all overlays for
    // every column).
    static ContinentLakeColumnSample sampleColumn(int worldX, int worldZ,
                                                  const TerrainSample *terrain = nullptr,
                                                  int rawHeight = -1,
                                                  bool overlaysKnownClear = false);

    static bool isActiveAt(int worldX, int worldZ);

    static int applyTerrainHeight(int rawHeight,
                                  const ContinentLakeColumnSample &sample);

    // Bed / shore materials matching the voxel generator and LOD mesher.
    static BlockType sampleTopBlock(int worldX, int worldZ,
                                    const ContinentLakeColumnSample &sample);
    static BlockType sampleSubBlock(int worldX, int worldZ, int y,
                                    const ContinentLakeColumnSample &sample);

    // Full column query (solid / air / bed) for a lake column.
    static BlockType sampleBlockAt(int worldX, int worldZ, int y,
                                   const ContinentLakeColumnSample &sample);

    // Liquid query: true only inside the lake water fill.
    static LiquidType sampleLiquidAt(int worldX, int worldZ, int y,
                                     const ContinentLakeColumnSample &sample);
};
