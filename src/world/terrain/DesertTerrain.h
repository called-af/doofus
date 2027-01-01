#pragma once

#include "../block/BlockType.h"
#include "../liquid/LiquidType.h"
#include "TerrainSample.h"

#include <algorithm>

static constexpr int kMaxDesertFeatureSpans = 4;

enum class DesertSubBiome : unsigned char
{
    None,
    Canyon,
    Oasis,
    Mesa,
    Badlands
};

struct DesertFeatureSpan
{
    int bottomY = 0;
    int topY = 0;
};

// Per-column sample for the additional desert sub-biomes layered on top of
// the normal continent surface. Canyon carves down (and may leave natural
// arch spans above the floor), Oasis flattens a lowland site and fills lake
// basins with Water, Mesa/Badlands raise stratified rock formations.
struct DesertTerrainColumnSample
{
    DesertSubBiome type = DesertSubBiome::None;
    float mask = 0.0f;        // 0 = outside; 0..1 = biome intensity

    int rawHeight = 0;        // raw continent surface height
    int groundTop = 0;        // top solid ground block before water fill
    int waterTop = -1;        // top water block (when waterTop > groundTop)
    BlockType surfaceBlock = BlockType::Sand;
    BlockType middleBlock = BlockType::Sand;

    float carveFactor = 0.0f; // canyon: 1 on floor, 0 at outer rim
    float transition = 0.0f;  // canyon: 0 on cliffs/floor, 0..1 outer rim blend
    float formation = 0.0f;   // mesa/badlands: formation footprint strength
    unsigned char materialVariant = 0; // oasis: 0 = white travertine (oasis1), 1 = terracotta rim (oasis)

    int bridgeSpanCount = 0;
    DesertFeatureSpan bridgeSpans[kMaxDesertFeatureSpans];

    bool active() const
    {
        return type != DesertSubBiome::None && mask > 0.0f;
    }

    int baseTop() const
    {
        return (waterTop > groundTop) ? waterTop : groundTop;
    }

    int highestSolidTop() const
    {
        int top = baseTop();
        for (int i = 0; i < bridgeSpanCount; ++i)
            top = std::max(top, bridgeSpans[i].topY);
        return top;
    }

    const DesertFeatureSpan *bridgeSpanAt(int y) const
    {
        for (int i = 0; i < bridgeSpanCount; ++i)
        {
            if (y >= bridgeSpans[i].bottomY && y <= bridgeSpans[i].topY)
                return &bridgeSpans[i];
        }
        return nullptr;
    }
};

class DesertTerrain
{
public:
    // Callers that already sampled TerrainSampler / continent height can pass
    // them in to avoid recomputing both per column.
    static DesertTerrainColumnSample sampleColumn(int worldX, int worldZ,
                                                  const TerrainSample *terrain = nullptr,
                                                  int rawTopHint = -1);
    static bool isActiveAt(int worldX, int worldZ);

    // Highest solid Y at this column (water / arch included).
    static int applyTerrainHeight(int rawHeight, const DesertTerrainColumnSample &sample);

    // Terrain material at a solid ground position (y <= groundTop).
    static BlockType sampleGroundBlock(int worldX, int worldZ, int y,
                                       const DesertTerrainColumnSample &sample);

    // Material of a canyon natural arch span.
    static BlockType sampleBridgeBlock(int worldX, int worldZ, int y,
                                       const DesertTerrainColumnSample &sample);

    // Full column query (solid / air / bridge / ground) matching generation.
    static BlockType sampleBlockAt(int worldX, int worldZ, int y,
                                   const DesertTerrainColumnSample &sample);

    // Liquid query: true only inside the oasis water fill.
    static LiquidType sampleLiquidAt(int worldX, int worldZ, int y,
                                     const DesertTerrainColumnSample &sample);

    static const char *subBiomeName(DesertSubBiome type);
};
