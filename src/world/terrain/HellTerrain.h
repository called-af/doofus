#pragma once

#include "../Chunk.h"
#include "../biome/Biome.h"
#include "../block/BlockType.h"
#include "../liquid/LiquidType.h"

class HellTerrain
{
public:
    static float getSpineX(float worldZ);
    static float getCanyonDepthRatio(float worldX, float worldZ);
    static float getHellProvince(float worldX, float worldZ);
    static float getCrackIntensity(float worldX, float worldZ, float canyonRatio);
    static float getPillarBiomeMask(float worldX, float worldZ);
    static int getPillarExtraHeight(float worldX, float worldZ);
    
    static int sampleBaseFloorHeight(int worldX, int worldZ);
    static int sampleFloorHeight(int worldX, int worldZ);
    // Material at a specific Y inside a pillar column (matches chunk generation).
    static BlockType samplePillarBlockAt(int worldX, int worldZ, int y, int baseFloorY);
    static BlockType sampleBlock(int worldX, int worldZ, int surfaceHeight);
    static BlockType sampleSurfaceBlock(int worldX, int worldZ, float canyonRatio, float crackIntensity);
    static LiquidType sampleSurfaceLiquid(int worldX, int worldZ, float canyonRatio, float crackIntensity);
    static LiquidType sampleLiquidAt(int worldX, int worldZ, int y);
    static Biome* getBiome(int worldX, int worldZ);

    static void generateColumnBase(Chunk &chunk, int x, int z, int worldX, int worldZ,
                                   int floorH, float canyonRatio, float crackIntensity,
                                   int &outBaseFloorY);
    static void generateColumnSurface(Chunk &chunk, int x, int z, int y, int worldX, int worldZ,
                                      float canyonRatio, float crackIntensity);
};
