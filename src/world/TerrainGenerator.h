#pragma once

#include "Chunk.h"
#include "terrain/TerrainSample.h"
#include "terrain/HellTerrain.h"
#include "terrain/ContinentTerrain.h"
#include "terrain/VolcanicMountain.h"
#include "terrain/FrostMountain.h"
#include "terrain/DesertSpike.h"
#include "terrain/DesertTerrain.h"
#include "terrain/ContinentLakes.h"
#include "liquid/LiquidType.h"
#include "biome/BiomeManager.h"

#include <array>
#include <vector>

// Per-column precomputed cache (calculated once per chunk per column)
// Everything the LOD mesher needs for one world column, sampled in one pass.
// Avoids re-evaluating the same terrain/climate noise 3-4 times per column.
struct TerrainColumnSample
{
    int   floorH = 0;      // hell floor top (includes pillars)
    int   dynamicFloorH = 0; // dynamic hell floor before pillar addition
    bool  hasPillar = false; // floorH is a Hell Pillar Stone column
    int   contTop = 0;     // continent surface height (0 = no island)
    int   contBot = 0;     // continent body bottom
    float pDepth = 0.0f;   // smoothstep island depth (0=edge, 1=center)
    BlockType hellSurface = BlockType::Air;
    BlockType contSurface = BlockType::Air;
    LiquidType hellLiquid = LiquidType::None;       // Hell surface can be lava
    LiquidType stomachFloorLiquid = LiquidType::None; // Volcanic stomach lava

    // Volcanic Mountain overlays on the continent tier.
    float volcanicMask = 0.0f;
    bool  volcanic = false;        // mask > 0 (hell-rock / transition material)
    bool  volcanicHollow = false;  // continent column removed by central hole
    bool  volcanicStomach = false; // subterranean volcanic stomach chamber
    int   stomachFloorY = 0;
    int   stomachCeilingY = 0;
    BlockType stomachFloorSurface = BlockType::Air;
    bool  volcanicSpike = false; // has one or more spike spans
    int   volcanicSpikeSpanCount = 0;
    VolcanicSpikeSpan volcanicSpikeSpans[kMaxVolcanicSpikeSpans];

    // Frost Mountain overlays on the continent tier.
    float frostMask = 0.0f;
    bool  frost = false;         // mask > 0 (snow/ice / transition material)
    bool  frostSpike = false;    // has one or more ice spike spans
    int   frostSpikeSpanCount = 0;
    FrostSpikeSpan frostSpikeSpans[kMaxFrostSpikeSpans];

    // Desert Spike overlays on wide desert continent areas.
    bool  desertSpike = false;
    int   desertSpikeSpanCount = 0;
    DesertSpikeSpan desertSpikeSpans[kMaxDesertSpikeSpans];

    // Desert sub-biome overlay (Canyon / Oasis / Mesa / Badlands).
    DesertTerrainColumnSample desertTerrain;

    // Inland water-filled hollow (Mountain/Plains highlands only).
    ContinentLakeColumnSample lake;
};

struct ColumnCache
{
    TerrainSample terrain;  // noise sample (continentalness, plateau, etc.)
    float pRaw;             // (plateau - threshold) / (1 - threshold), clamped [0,1]
    float pDepth;           // smoothstep(pRaw)
    int floorH;             // base height
    bool isIsland;          // plateau >= plateauThreshold

    // Tier 1 Hell Canyon data
    float canyonDepthRatio; // 1.0 at spine center, 0.0 outside canyon
    float crackIntensity;   // 0.0 = solid basalt bedrock, 1.0 = deep molten lava crack/river
    float pillarMask;       // 0 = not Pillar Stone biome, >0..1 = pillar biome intensity
    int pillarExtraHeight;  // >0 = stone tower/outcrop column, 0 = dynamic biome floor

    // Volcanic Mountain overlay (hell-rock peak, central hole, inward spikes)
    VolcanicColumnSample volcanic;

    // Frost Mountain overlay (snow/ice blunt massif, cirque, ice spikes)
    FrostColumnSample frost;

    // Desert Spike overlay (tall rocky spires & boulders inside wide desert)
    DesertSpikeColumnSample desertSpike;

    // Desert sub-biome overlay (canyon carving, oasis lakes, mesa/badlands)
    DesertTerrainColumnSample desertTerrain;

    // Inland water-filled hollow (Mountain/Plains highlands only)
    ContinentLakeColumnSample lake;

    // Biome blend — dihitung sekali, dipakai ulang di generateSurface
    // ClimateSampler sudah include domain warp di dalamnya
    BiomeBlend biomeBlend;

    // Family dominan + patch palet batuan untuk penempatan gradasi kasar
    BiomeFamily family = BiomeFamily::Plains;
    float rockPatch = 0.5f;
};

class TerrainGenerator
{
public:
    static void generate(Chunk &chunk);


    static inline float getHellSpineX(float worldZ)
    {
        return HellTerrain::getSpineX(worldZ);
    }
    static inline float getHellCanyonDepthRatio(float worldX, float worldZ)
    {
        return HellTerrain::getCanyonDepthRatio(worldX, worldZ);
    }
    static inline float getHellCrackIntensity(float worldX, float worldZ, float canyonRatio)
    {
        return HellTerrain::getCrackIntensity(worldX, worldZ, canyonRatio);
    }

    // Standalone height and block samplers (does not require loaded Chunk)
    static int sampleHeightAt(int worldX, int worldZ);
    static bool isSolidAt(int worldX, int worldZ, int y);
    static BlockType sampleBlockAt(int worldX, int worldZ, int y);

    // Liquid query: returns the liquid occupying (x,y,z), or None.
    static LiquidType sampleLiquidAt(int worldX, int worldZ, int y);

    // Standalone multi-tier samplers for LOD & physics
    static int sampleHellFloorAt(int worldX, int worldZ);
    static int sampleContinentHeightAt(int worldX, int worldZ);
    static int sampleContinentBodyBottomAt(int worldX, int worldZ);

    // One-pass column sampler used by the LOD mesher (single TerrainSampler hit)
    static TerrainColumnSample sampleColumnAt(int worldX, int worldZ);
    static inline int estimateBodyBottom(int topHeight, float pDepth, int worldX = 0, int worldZ = 0)
    {
        return ContinentTerrain::estimateBodyBottom(topHeight, pDepth, worldX, worldZ);
    }

private:
    using ColumnGrid = std::array<std::array<ColumnCache, Chunk::SIZE>, Chunk::SIZE>;
    static ColumnGrid buildColumnCache(const Chunk &chunk);

    // Main passes
    static void generateBaseTerrain(Chunk &chunk, const ColumnGrid &cache);
    static void generateSurface(Chunk &chunk, const ColumnGrid &cache);
    static void generateCaves(Chunk &chunk, const ColumnGrid &cache);
};
