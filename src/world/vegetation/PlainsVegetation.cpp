#include "PlainsVegetation.h"

#include "../biome/BiomeManager.h"
#include "../climate/ClimateSampler.h"
#include "../terrain/ContinentTerrain.h"
#include "../terrain/ContinentLakes.h"
#include "../terrain/DesertSpike.h"
#include "../terrain/DesertTerrain.h"
#include "../terrain/TerrainSampler.h"
#include "../terrain/HellTerrain.h"
#include "../terrain/FrostMountain.h"
#include "../terrain/VolcanicMountain.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace
{

constexpr float kClusterCellSize = 84.0f;
constexpr float kClusterSpawnChance = 0.94f;
constexpr int kMaxClusterTrees = 42;
constexpr int kMaxTreeCanopyRadius = 10;

enum class TreeArchetype : uint8_t
{
    AncientOak = 0,
    UmbrellaCanopy = 1,
    WeepingWillow = 2,
    MultiStemBirch = 3,
    GiantPine = 4,
    PalmTree = 5
};

struct TreeInstance
{
    int x = 0;
    int z = 0;
    int groundY = 0;
    int height = 14;
    int canopyRadius = 6;
    uint32_t seed = 0;
    TreeArchetype type = TreeArchetype::AncientOak;
    bool valid = false;
};

struct ClusterLayout
{
    int cellX = 0;
    int cellZ = 0;
    uint32_t seed = 0;
    bool active = false;
    int minX = 0;
    int maxX = 0;
    int minZ = 0;
    int maxZ = 0;
    int treeCount = 0;
    TreeInstance trees[kMaxClusterTrees];
};

inline uint32_t hashCoords(int x, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline uint32_t hash3D(int x, int y, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(y) * 0x9e3779b1u) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline float hashFloat(int x, int z, uint32_t seed)
{
    return static_cast<float>(hashCoords(x, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

inline float hashFloat3D(int x, int y, int z, uint32_t seed)
{
    return static_cast<float>(hash3D(x, y, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

bool isVegetatedGrassGround(int worldX, int worldZ, int &outGroundY,
                              bool &outIsMountain, bool &outIsOasis)
{
    outIsOasis = false;
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    if (terrain.plateau < Setting::plateauThreshold)
        return false;

    const int h = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
    if (h <= 46 || h >= Chunk::HEIGHT - 30)
        return false;

    if (VolcanicMountain::isActiveAt(worldX, worldZ))
        return false;
    if (FrostMountain::isActiveAt(worldX, worldZ))
        return false;
    const DesertTerrainColumnSample desert = DesertTerrain::sampleColumn(worldX, worldZ);
    if (desert.active())
    {
        if (desert.type == DesertSubBiome::Oasis &&
            desert.waterTop <= desert.groundTop &&
            desert.groundTop > 46 && desert.groundTop < Chunk::HEIGHT - 30 &&
            (desert.surfaceBlock == BlockType::Grass ||
             desert.surfaceBlock == BlockType::Gypsum ||
             desert.surfaceBlock == BlockType::Travertine ||
             desert.surfaceBlock == BlockType::Sand ||
             desert.surfaceBlock == BlockType::Terracotta))
        {
            const DesertTerrainColumnSample dN = DesertTerrain::sampleColumn(worldX, worldZ - 2);
            const DesertTerrainColumnSample dS = DesertTerrain::sampleColumn(worldX, worldZ + 2);
            const DesertTerrainColumnSample dE = DesertTerrain::sampleColumn(worldX + 2, worldZ);
            const DesertTerrainColumnSample dW = DesertTerrain::sampleColumn(worldX - 2, worldZ);
            const bool dryNeighbors =
                (dN.waterTop <= dN.groundTop) && (dS.waterTop <= dS.groundTop) &&
                (dE.waterTop <= dE.groundTop) && (dW.waterTop <= dW.groundTop);
            if (dryNeighbors)
            {
                outGroundY = desert.groundTop;
                outIsMountain = false;
                outIsOasis = true;
                return true;
            }
        }
        return false;
    }
    if (DesertSpike::isActiveAt(worldX, worldZ))
        return false;

    // Keep trunks out of carved inland lake basins and their water surface.
    // The overlays above are already known clear, so only the Hell pillar
    // gate remains before skipping the expensive overlay re-check inside
    // ContinentLakes.
    if (HellTerrain::getPillarExtraHeight(worldX, worldZ) <= 0)
    {
        const ContinentLakeColumnSample lake = ContinentLakes::sampleColumn(
            worldX, worldZ, &terrain, h, true);
        if (lake.active)
            return false;
    }

    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
    const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);

    // Must have a Grass block on top (covers Plains, Mountain Grass, and grassy
    // Mountain slopes).
    if (BiomeManager::blendedTopBlock(blend, worldX, worldZ) != BlockType::Grass)
        return false;

    Biome *b = BiomeManager::getBiome(terrain, climate);
    if (!b)
        return false;
    const char *name = b->getName();
    const bool isPlains = (std::strcmp(name, "Plains") == 0);
    const bool isMountain = (std::strcmp(name, "Mountain") == 0 ||
                             std::strcmp(name, "Mountain Grass") == 0);
    if (!isPlains && !isMountain)
        return false;

    // Require gentle/moderate slope around the trunk so roots anchor cleanly.
    const int hN = ContinentTerrain::sampleHeightAt(
        worldX, worldZ - 3, TerrainSampler::sample(worldX, worldZ - 3));
    const int hS = ContinentTerrain::sampleHeightAt(
        worldX, worldZ + 3, TerrainSampler::sample(worldX, worldZ + 3));
    const int hE = ContinentTerrain::sampleHeightAt(
        worldX + 3, worldZ, TerrainSampler::sample(worldX + 3, worldZ));
    const int hW = ContinentTerrain::sampleHeightAt(
        worldX - 3, worldZ, TerrainSampler::sample(worldX - 3, worldZ));
    const int minN = std::min({h, hN, hS, hE, hW});
    const int maxN = std::max({h, hN, hS, hE, hW});
    const int maxSlope = isMountain ? 7 : 5;
    if (maxN - minN > maxSlope)
        return false;

    outGroundY = h;
    outIsMountain = isMountain;
    return true;
}

const ClusterLayout &getCluster(int cellX, int cellZ, uint32_t seedBase)
{
    struct Entry
    {
        int cellX = 0;
        int cellZ = 0;
        uint32_t seed = 0;
        bool valid = false;
        ClusterLayout layout{};
    };
    constexpr int kCacheSize = 32;
    static thread_local Entry cache[kCacheSize];
    static thread_local int nextSlot = 0;

    for (int i = 0; i < kCacheSize; ++i)
    {
        const Entry &e = cache[i];
        if (e.valid && e.cellX == cellX && e.cellZ == cellZ && e.seed == seedBase)
            return e.layout;
    }

    Entry &slot = cache[nextSlot];
    nextSlot = (nextSlot + 1) % kCacheSize;
    slot.cellX = cellX;
    slot.cellZ = cellZ;
    slot.seed = seedBase;
    slot.valid = true;

    ClusterLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    if (cellRand(6100u) >= kClusterSpawnChance)
    {
        slot.layout = layout;
        return slot.layout;
    }

    const float clusterCenterX = (static_cast<float>(cellX) + 0.22f + 0.56f * cellRand(6101u)) *
                                 kClusterCellSize;
    const float clusterCenterZ = (static_cast<float>(cellZ) + 0.22f + 0.56f * cellRand(6102u)) *
                                 kClusterCellSize;
    const float clusterRadius = 46.0f + 28.0f * cellRand(6103u);

    // Quick center check before spawning individual trees. For oases, allow the
    // cluster even if the exact center falls inside a water pool so palm trees
    // reliably spawn on the surrounding dry banks and islands.
    int centerGroundY = 0;
    bool centerIsMountain = false;
    bool centerIsOasis = false;
    const int ccx = static_cast<int>(std::floor(clusterCenterX));
    const int ccz = static_cast<int>(std::floor(clusterCenterZ));
    const bool centerOk = isVegetatedGrassGround(ccx, ccz, centerGroundY, centerIsMountain, centerIsOasis);
    if (!centerOk && DesertTerrain::sampleColumn(ccx, ccz).type != DesertSubBiome::Oasis)
    {
        slot.layout = layout;
        return slot.layout;
    }

    const int desiredCount = 24 + static_cast<int>(std::floor(cellRand(6104u) * 19.0f));
    const int targetCount = std::min(desiredCount, kMaxClusterTrees);

    // Bias each cluster toward 2-3 dominant archetypes + occasional accents
    const uint32_t styleRoll = hashCoords(cellX, cellZ, seedBase + 6105u) % 3u;

    layout.minX = std::numeric_limits<int>::max();
    layout.maxX = std::numeric_limits<int>::min();
    layout.minZ = std::numeric_limits<int>::max();
    layout.maxZ = std::numeric_limits<int>::min();

    for (int attempt = 0; attempt < 96 && layout.treeCount < targetCount; ++attempt)
    {
        const float a = hashFloat(cellX * 31 + attempt, cellZ * 17, seedBase + 6110u) *
                        6.28318530718f;
        const float r = clusterRadius * std::sqrt(
            hashFloat(cellX * 19, cellZ * 29 + attempt, seedBase + 6111u));
        const int tx = static_cast<int>(std::floor(clusterCenterX + std::cos(a) * r));
        const int tz = static_cast<int>(std::floor(clusterCenterZ + std::sin(a) * r));

        // Keep trunks spaced out so big canopies overlap densely without merging trunks
        bool tooClose = false;
        for (int i = 0; i < layout.treeCount; ++i)
        {
            const int dx = tx - layout.trees[i].x;
            const int dz = tz - layout.trees[i].z;
            if (dx * dx + dz * dz < 6 * 6)
            {
                tooClose = true;
                break;
            }
        }
        if (tooClose)
            continue;

        int groundY = 0;
        bool isMountain = false;
        bool isOasis = false;
        if (!isVegetatedGrassGround(tx, tz, groundY, isMountain, isOasis))
            continue;

        const uint32_t tSeed = hashCoords(tx, tz, seedBase + 6200u + static_cast<uint32_t>(attempt));
        auto tRand = [&](uint32_t salt)
        {
            return hashFloat(tx, tz, tSeed + salt);
        };

        const float archRoll = tRand(1u);
        TreeArchetype type = TreeArchetype::AncientOak;
        if (isOasis)
        {
            // Oasis banks & islands: mostly tropical palm trees with coconuts, plus occasional pines.
            type = (archRoll < 0.78f) ? TreeArchetype::PalmTree : TreeArchetype::GiantPine;
        }
        else if (isMountain)
        {
            // Mountain grass favors tall pines, ancient oaks, and birch
            if (archRoll < 0.48f) type = TreeArchetype::GiantPine;
            else if (archRoll < 0.78f) type = TreeArchetype::AncientOak;
            else type = TreeArchetype::MultiStemBirch;
        }
        else if (styleRoll == 0)
        {
            // Broadleaf oak & willow grove
            if (archRoll < 0.42f) type = TreeArchetype::AncientOak;
            else if (archRoll < 0.68f) type = TreeArchetype::WeepingWillow;
            else if (archRoll < 0.86f) type = TreeArchetype::UmbrellaCanopy;
            else type = TreeArchetype::MultiStemBirch;
        }
        else if (styleRoll == 1)
        {
            // Birch & umbrella savanna-plains grove
            if (archRoll < 0.40f) type = TreeArchetype::MultiStemBirch;
            else if (archRoll < 0.72f) type = TreeArchetype::UmbrellaCanopy;
            else if (archRoll < 0.90f) type = TreeArchetype::AncientOak;
            else type = TreeArchetype::WeepingWillow;
        }
        else
        {
            // Mixed tall pine & ancient oak grove
            if (archRoll < 0.42f) type = TreeArchetype::GiantPine;
            else if (archRoll < 0.74f) type = TreeArchetype::AncientOak;
            else if (archRoll < 0.90f) type = TreeArchetype::MultiStemBirch;
            else type = TreeArchetype::WeepingWillow;
        }

        TreeInstance inst{};
        inst.x = tx;
        inst.z = tz;
        inst.groundY = groundY;
        inst.seed = tSeed;
        inst.type = type;
        inst.valid = true;

        switch (type)
        {
        case TreeArchetype::AncientOak:
            inst.height = 12 + static_cast<int>(std::floor(tRand(2u) * 7.0f));
            inst.canopyRadius = 6 + static_cast<int>(std::floor(tRand(3u) * 3.0f));
            break;
        case TreeArchetype::UmbrellaCanopy:
            inst.height = 13 + static_cast<int>(std::floor(tRand(2u) * 7.0f));
            inst.canopyRadius = 7 + static_cast<int>(std::floor(tRand(3u) * 3.0f));
            break;
        case TreeArchetype::WeepingWillow:
            inst.height = 11 + static_cast<int>(std::floor(tRand(2u) * 5.0f));
            inst.canopyRadius = 6 + static_cast<int>(std::floor(tRand(3u) * 3.0f));
            break;
        case TreeArchetype::MultiStemBirch:
            inst.height = 12 + static_cast<int>(std::floor(tRand(2u) * 6.0f));
            inst.canopyRadius = 5 + static_cast<int>(std::floor(tRand(3u) * 2.5f));
            break;
        case TreeArchetype::GiantPine:
            inst.height = 17 + static_cast<int>(std::floor(tRand(2u) * 8.0f));
            inst.canopyRadius = 5 + static_cast<int>(std::floor(tRand(3u) * 2.0f));
            break;
        case TreeArchetype::PalmTree:
            inst.height = 9 + static_cast<int>(std::floor(tRand(2u) * 7.0f));
            inst.canopyRadius = 5 + static_cast<int>(std::floor(tRand(3u) * 2.0f));
            break;
        }

        inst.canopyRadius = std::min(inst.canopyRadius, kMaxTreeCanopyRadius);
        layout.trees[layout.treeCount++] = inst;

        layout.minX = std::min(layout.minX, tx - inst.canopyRadius);
        layout.maxX = std::max(layout.maxX, tx + inst.canopyRadius);
        layout.minZ = std::min(layout.minZ, tz - inst.canopyRadius);
        layout.maxZ = std::max(layout.maxZ, tz + inst.canopyRadius);
    }

    layout.active = (layout.treeCount > 0);
    slot.layout = layout;
    return slot.layout;
}

inline void setBlockInChunk(Chunk &chunk, int worldX, int y, int worldZ,
                            BlockType bt, bool overwriteLeaves)
{
    if (y <= 0 || y >= Chunk::HEIGHT - 1)
        return;
    const int lx = worldX - chunk.chunkX * Chunk::SIZE;
    const int lz = worldZ - chunk.chunkZ * Chunk::SIZE;
    if (lx < 0 || lx >= Chunk::SIZE || lz < 0 || lz >= Chunk::SIZE)
        return;

    const BlockType cur = chunk.blocks[lx][y][lz];
    if (cur == BlockType::Air ||
        (overwriteLeaves && (cur == BlockType::OakLeaves ||
                             cur == BlockType::BirchLeaves ||
                             cur == BlockType::PineLeaves ||
                             cur == BlockType::PalmLeaves)))
    {
        chunk.blocks[lx][y][lz] = bt;
        if (y > chunk.heightMap[lx][lz])
            chunk.heightMap[lx][lz] = y;
    }
}

void drawBranch(Chunk &chunk, float x0, float y0, float z0,
                float x1, float y1, float z1, BlockType logType)
{
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float dz = z1 - z0;
    const int steps = std::max(1, static_cast<int>(std::ceil(
        std::sqrt(dx * dx + dy * dy + dz * dz) * 1.4f)));
    for (int i = 0; i <= steps; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const int wx = static_cast<int>(std::lround(x0 + dx * t));
        const int wy = static_cast<int>(std::lround(y0 + dy * t));
        const int wz = static_cast<int>(std::lround(z0 + dz * t));
        setBlockInChunk(chunk, wx, wy, wz, logType, true);
    }
}

void drawLeafBlob(Chunk &chunk, int cx, int cy, int cz,
                  int rx, int ry, int rz, BlockType leafType, uint32_t seed)
{
    const int minX = std::max(chunk.chunkX * Chunk::SIZE, cx - rx);
    const int maxX = std::min(chunk.chunkX * Chunk::SIZE + Chunk::SIZE - 1, cx + rx);
    const int minZ = std::max(chunk.chunkZ * Chunk::SIZE, cz - rz);
    const int maxZ = std::min(chunk.chunkZ * Chunk::SIZE + Chunk::SIZE - 1, cz + rz);
    if (minX > maxX || minZ > maxZ)
        return;

    const float invRx = 1.0f / std::max(1.0f, static_cast<float>(rx));
    const float invRy = 1.0f / std::max(1.0f, static_cast<float>(ry));
    const float invRz = 1.0f / std::max(1.0f, static_cast<float>(rz));

    for (int wx = minX; wx <= maxX; ++wx)
    {
        const float nx = static_cast<float>(wx - cx) * invRx;
        for (int wz = minZ; wz <= maxZ; ++wz)
        {
            const float nz = static_cast<float>(wz - cz) * invRz;
            for (int y = cy - ry; y <= cy + ry; ++y)
            {
                const float ny = static_cast<float>(y - cy) * invRy;
                const float d2 = nx * nx + ny * ny + nz * nz;
                if (d2 <= 0.78f ||
                    (d2 <= 1.05f && hashFloat3D(wx, y, wz, seed) < 0.65f))
                {
                    setBlockInChunk(chunk, wx, y, wz, leafType, false);
                }
            }
        }
    }
}

void rasterizeAncientOak(Chunk &chunk, const TreeInstance &tree)
{
    const int tx = tree.x;
    const int tz = tree.z;
    const int gy = tree.groundY;
    const int H = tree.height;
    const int R = tree.canopyRadius;

    // Thick 2x2 lower trunk tapering to 1x1 upper trunk + flared roots
    const int thickTop = gy + (H * 2) / 3;
    for (int y = gy + 1; y <= gy + H - 2; ++y)
    {
        setBlockInChunk(chunk, tx, y, tz, BlockType::OakLog, true);
        if (y <= thickTop)
        {
            setBlockInChunk(chunk, tx + 1, y, tz, BlockType::OakLog, true);
            setBlockInChunk(chunk, tx, y, tz + 1, BlockType::OakLog, true);
            setBlockInChunk(chunk, tx + 1, y, tz + 1, BlockType::OakLog, true);
        }
    }
    // Root buttresses
    const int rootOffsets[4][2] = {{-1, 0}, {2, 0}, {0, -1}, {0, 2}};
    for (int i = 0; i < 4; ++i)
    {
        const int rx = tx + rootOffsets[i][0];
        const int rz = tz + rootOffsets[i][1];
        const int rh = 1 + static_cast<int>(hashFloat(rx, rz, tree.seed + 11u) * 2.5f);
        for (int y = gy; y <= gy + rh; ++y)
            setBlockInChunk(chunk, rx, y, rz, BlockType::OakLog, true);
    }

    // 4-5 angled boughs supporting overlapping canopy lobes
    const int branchCount = 4 + (hashCoords(tx, tz, tree.seed + 12u) & 1);
    const float baseAngle = hashFloat(tx, tz, tree.seed + 13u) * 6.28318530718f;
    for (int i = 0; i < branchCount; ++i)
    {
        const float a = baseAngle + static_cast<float>(i) *
                        (6.28318530718f / static_cast<float>(branchCount));
        const float len = static_cast<float>(R) * (0.55f + 0.25f *
            hashFloat(tx + i, tz, tree.seed + 14u));
        const int startY = gy + (H * 3) / 5 + (i % 2);
        const int endY = gy + H - 2 + (i % 2);
        const int ex = tx + static_cast<int>(std::lround(std::cos(a) * len));
        const int ez = tz + static_cast<int>(std::lround(std::sin(a) * len));
        drawBranch(chunk, static_cast<float>(tx), static_cast<float>(startY),
                   static_cast<float>(tz), static_cast<float>(ex),
                   static_cast<float>(endY), static_cast<float>(ez),
                   BlockType::OakLog);
        drawLeafBlob(chunk, ex, endY + 1, ez,
                     std::max(3, R - 2), 3, std::max(3, R - 2),
                     BlockType::OakLeaves, tree.seed + 20u + i);
    }

    // Central crown dome
    drawLeafBlob(chunk, tx, gy + H + 1, tz, R - 1, 3, R - 1,
                 BlockType::OakLeaves, tree.seed + 30u);
}

void rasterizeUmbrellaCanopy(Chunk &chunk, const TreeInstance &tree)
{
    const int tx = tree.x;
    const int tz = tree.z;
    const int gy = tree.groundY;
    const int H = tree.height;
    const int R = tree.canopyRadius;

    // Gentle leaning trunk splitting into wide flat umbrella branches
    const float leanA = hashFloat(tx, tz, tree.seed + 41u) * 6.28318530718f;
    const float leanX = std::cos(leanA) * 2.2f;
    const float leanZ = std::sin(leanA) * 2.2f;
    const int splitY = gy + (H * 2) / 3;
    drawBranch(chunk, static_cast<float>(tx), static_cast<float>(gy + 1),
               static_cast<float>(tz), static_cast<float>(tx) + leanX,
               static_cast<float>(splitY), static_cast<float>(tz) + leanZ,
               BlockType::OakLog);

    const int topX = tx + static_cast<int>(std::lround(leanX));
    const int topZ = tz + static_cast<int>(std::lround(leanZ));
    const int topY = gy + H;

    const int bCount = 5;
    for (int i = 0; i < bCount; ++i)
    {
        const float a = leanA + static_cast<float>(i) * (6.28318530718f / 5.0f);
        const float len = static_cast<float>(R) * 0.68f;
        const int ex = topX + static_cast<int>(std::lround(std::cos(a) * len));
        const int ez = topZ + static_cast<int>(std::lround(std::sin(a) * len));
        drawBranch(chunk, static_cast<float>(topX), static_cast<float>(splitY),
                   static_cast<float>(topZ), static_cast<float>(ex),
                   static_cast<float>(topY - 1), static_cast<float>(ez),
                   BlockType::OakLog);
        drawLeafBlob(chunk, ex, topY, ez, 4, 2, 4,
                     BlockType::BirchLeaves, tree.seed + 50u + i);
    }

    // Wide flat-topped umbrella disc
    drawLeafBlob(chunk, topX, topY + 1, topZ, R, 2, R,
                 BlockType::BirchLeaves, tree.seed + 60u);
}

void rasterizeWeepingWillow(Chunk &chunk, const TreeInstance &tree)
{
    const int tx = tree.x;
    const int tz = tree.z;
    const int gy = tree.groundY;
    const int H = tree.height;
    const int R = tree.canopyRadius;

    for (int y = gy + 1; y <= gy + H - 2; ++y)
    {
        setBlockInChunk(chunk, tx, y, tz, BlockType::OakLog, true);
        if (y <= gy + H / 2)
            setBlockInChunk(chunk, tx + 1, y, tz, BlockType::OakLog, true);
    }

    const int crownY = gy + H;
    const int bCount = 4;
    const float baseA = hashFloat(tx, tz, tree.seed + 71u) * 6.28318530718f;
    for (int i = 0; i < bCount; ++i)
    {
        const float a = baseA + static_cast<float>(i) * 1.5707963f;
        const int ex = tx + static_cast<int>(std::lround(std::cos(a) * (R * 0.55f)));
        const int ez = tz + static_cast<int>(std::lround(std::sin(a) * (R * 0.55f)));
        drawBranch(chunk, static_cast<float>(tx), static_cast<float>(gy + H - 3),
                   static_cast<float>(tz), static_cast<float>(ex),
                   static_cast<float>(crownY - 1), static_cast<float>(ez),
                   BlockType::OakLog);
    }

    drawLeafBlob(chunk, tx, crownY, tz, R, 3, R,
                 BlockType::OakLeaves, tree.seed + 72u);

    // Hanging willow leaf curtains around the outer canopy skirt
    const int minX = std::max(chunk.chunkX * Chunk::SIZE, tx - R);
    const int maxX = std::min(chunk.chunkX * Chunk::SIZE + Chunk::SIZE - 1, tx + R);
    const int minZ = std::max(chunk.chunkZ * Chunk::SIZE, tz - R);
    const int maxZ = std::min(chunk.chunkZ * Chunk::SIZE + Chunk::SIZE - 1, tz + R);
    for (int wx = minX; wx <= maxX; ++wx)
    {
        for (int wz = minZ; wz <= maxZ; ++wz)
        {
            const float d = std::sqrt(static_cast<float>((wx - tx) * (wx - tx) +
                                                         (wz - tz) * (wz - tz)));
            if (d < static_cast<float>(R - 2) || d > static_cast<float>(R))
                continue;
            const float roll = hashFloat(wx, wz, tree.seed + 75u);
            if (roll < 0.48f)
            {
                const int vineLen = 2 + static_cast<int>(roll * 10.0f);
                for (int dy = 1; dy <= vineLen; ++dy)
                {
                    const int vy = crownY - 2 - dy;
                    if (vy <= gy + 2)
                        break;
                    setBlockInChunk(chunk, wx, vy, wz, BlockType::BirchLeaves, false);
                }
            }
        }
    }
}

void rasterizeMultiStemBirch(Chunk &chunk, const TreeInstance &tree)
{
    const int tx = tree.x;
    const int tz = tree.z;
    const int gy = tree.groundY;
    const int H = tree.height;
    const int R = tree.canopyRadius;

    const int stemCount = 3;
    const float baseA = hashFloat(tx, tz, tree.seed + 81u) * 6.28318530718f;
    for (int s = 0; s < stemCount; ++s)
    {
        const float a = baseA + static_cast<float>(s) * (6.28318530718f / 3.0f);
        const float spread = 2.0f + hashFloat(tx + s, tz, tree.seed + 82u) * 2.5f;
        const int stemH = H - (s * 2);
        const int ex = tx + static_cast<int>(std::lround(std::cos(a) * spread));
        const int ez = tz + static_cast<int>(std::lround(std::sin(a) * spread));
        const int ey = gy + stemH;
        drawBranch(chunk, static_cast<float>(tx), static_cast<float>(gy + 1),
                   static_cast<float>(tz), static_cast<float>(ex),
                   static_cast<float>(ey), static_cast<float>(ez),
                   BlockType::BirchLog);
        drawLeafBlob(chunk, ex, ey + 1, ez,
                     std::max(3, R - 1), 3, std::max(3, R - 1),
                     BlockType::BirchLeaves, tree.seed + 90u + s);
    }
}

void rasterizeGiantPine(Chunk &chunk, const TreeInstance &tree)
{
    const int tx = tree.x;
    const int tz = tree.z;
    const int gy = tree.groundY;
    const int H = tree.height;
    const int R = tree.canopyRadius;

    for (int y = gy + 1; y <= gy + H; ++y)
        setBlockInChunk(chunk, tx, y, tz, BlockType::OakLog, true);

    const int startY = gy + 5;
    const int topY = gy + H + 2;
    const int minX = std::max(chunk.chunkX * Chunk::SIZE, tx - R);
    const int maxX = std::min(chunk.chunkX * Chunk::SIZE + Chunk::SIZE - 1, tx + R);
    const int minZ = std::max(chunk.chunkZ * Chunk::SIZE, tz - R);
    const int maxZ = std::min(chunk.chunkZ * Chunk::SIZE + Chunk::SIZE - 1, tz + R);

    for (int y = startY; y <= topY; ++y)
    {
        const float t = static_cast<float>(y - startY) /
                        std::max(1.0f, static_cast<float>(topY - startY));
        // Tiered pine whorl silhouette: wider every 3rd block
        const int tierMod = (y - startY) % 3;
        const float tierScale = (tierMod == 0) ? 1.0f : ((tierMod == 1) ? 0.72f : 0.48f);
        const float rad = std::max(0.8f, static_cast<float>(R) * (1.0f - t * 0.88f) * tierScale);
        const float radSq = rad * rad;
        for (int wx = minX; wx <= maxX; ++wx)
        {
            const float dx = static_cast<float>(wx - tx);
            for (int wz = minZ; wz <= maxZ; ++wz)
            {
                const float dz = static_cast<float>(wz - tz);
                if (dx * dx + dz * dz <= radSq + 0.35f)
                    setBlockInChunk(chunk, wx, y, wz, BlockType::PineLeaves, false);
            }
        }
    }
}

void rasterizePalmTree(Chunk &chunk, const TreeInstance &tree)
{
    auto tRand = [&](uint32_t salt)
    {
        return hashFloat(tree.x, tree.z, tree.seed + salt);
    };

    const int gy = tree.groundY;
    const int H = tree.height;
    const float leanAng = tRand(11u) * 6.28318530718f;
    const float leanDist = 1.6f + 2.4f * tRand(12u);
    const float cosL = std::cos(leanAng);
    const float sinL = std::sin(leanAng);

    // Curved palm trunk rising gracefully from groundY to crown.
    int crownX = tree.x;
    int crownZ = tree.z;
    for (int i = 1; i <= H; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(H);
        const float curve = t * t * leanDist;
        const int tx = static_cast<int>(std::lround(static_cast<float>(tree.x) + cosL * curve));
        const int tz = static_cast<int>(std::lround(static_cast<float>(tree.z) + sinL * curve));
        const int ty = gy + i;
        setBlockInChunk(chunk, tx, ty, tz, BlockType::PalmLog, true);
        crownX = tx;
        crownZ = tz;
    }

    const int crownY = gy + H;

    // Hanging coconuts clustered directly underneath the palm crown.
    static constexpr int kCocoDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int c = 0; c < 4; ++c)
    {
        if (tRand(30u + static_cast<uint32_t>(c)) < 0.72f)
        {
            const int cx = crownX + kCocoDirs[c][0];
            const int cz = crownZ + kCocoDirs[c][1];
            setBlockInChunk(chunk, cx, crownY - 1, cz, BlockType::Coconut, true);
            if (tRand(40u + static_cast<uint32_t>(c)) < 0.35f)
                setBlockInChunk(chunk, cx, crownY - 2, cz, BlockType::Coconut, false);
        }
    }

    // Small center cap above the crown log.
    setBlockInChunk(chunk, crownX, crownY + 1, crownZ, BlockType::PalmLeaves, false);

    // 7 arching tropical palm fronds fanning outward and drooping at the tips.
    const int frondCount = 6 + (tRand(21u) < 0.55f ? 1 : 0);
    const float baseRot = tRand(22u) * 6.28318530718f;
    for (int f = 0; f < frondCount; ++f)
    {
        const float ang = baseRot +
            (6.28318530718f * static_cast<float>(f)) / static_cast<float>(frondCount) +
            (tRand(50u + static_cast<uint32_t>(f)) - 0.5f) * 0.25f;
        const float fx = std::cos(ang);
        const float fz = std::sin(ang);
        const int frondLen = 4 + (tRand(60u + static_cast<uint32_t>(f)) < 0.5f ? 1 : 0);

        for (int s = 1; s <= frondLen; ++s)
        {
            const int wx = static_cast<int>(std::lround(static_cast<float>(crownX) + fx * static_cast<float>(s)));
            const int wz = static_cast<int>(std::lround(static_cast<float>(crownZ) + fz * static_cast<float>(s)));
            // Arch up near crown (s == 1..2), flat mid, droop downward at tip (s >= 4).
            int dy = 0;
            if (s <= 2) dy = 1;
            else if (s == 3) dy = 0;
            else if (s == 4) dy = -1;
            else dy = -2;
            setBlockInChunk(chunk, wx, crownY + dy, wz, BlockType::PalmLeaves, false);

            // Slightly wider frond mid-blade.
            if (s == 2 || s == 3)
            {
                const int px = static_cast<int>(std::lround(-fz));
                const int pz = static_cast<int>(std::lround(fx));
                setBlockInChunk(chunk, wx + px, crownY + dy, wz + pz, BlockType::PalmLeaves, false);
            }
        }
    }
}

void rasterizeTree(Chunk &chunk, const TreeInstance &tree)
{
    switch (tree.type)
    {
    case TreeArchetype::AncientOak:
        rasterizeAncientOak(chunk, tree);
        break;
    case TreeArchetype::UmbrellaCanopy:
        rasterizeUmbrellaCanopy(chunk, tree);
        break;
    case TreeArchetype::WeepingWillow:
        rasterizeWeepingWillow(chunk, tree);
        break;
    case TreeArchetype::MultiStemBirch:
        rasterizeMultiStemBirch(chunk, tree);
        break;
    case TreeArchetype::GiantPine:
        rasterizeGiantPine(chunk, tree);
        break;
    case TreeArchetype::PalmTree:
        rasterizePalmTree(chunk, tree);
        break;
    }
}

} // namespace

void PlainsVegetation::generateChunk(Chunk &chunk)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    const int chunkMinX = chunk.chunkX * Chunk::SIZE;
    const int chunkMaxX = chunkMinX + Chunk::SIZE - 1;
    const int chunkMinZ = chunk.chunkZ * Chunk::SIZE;
    const int chunkMaxZ = chunkMinZ + Chunk::SIZE - 1;

    const int pad = kMaxTreeCanopyRadius + 2;
    const int minCellX = static_cast<int>(std::floor(
        static_cast<float>(chunkMinX - pad) / kClusterCellSize));
    const int maxCellX = static_cast<int>(std::floor(
        static_cast<float>(chunkMaxX + pad) / kClusterCellSize));
    const int minCellZ = static_cast<int>(std::floor(
        static_cast<float>(chunkMinZ - pad) / kClusterCellSize));
    const int maxCellZ = static_cast<int>(std::floor(
        static_cast<float>(chunkMaxZ + pad) / kClusterCellSize));

    for (int cz = minCellZ; cz <= maxCellZ; ++cz)
    {
        for (int cx = minCellX; cx <= maxCellX; ++cx)
        {
            const ClusterLayout &cluster = getCluster(cx, cz, seedBase);
            if (!cluster.active)
                continue;
            if (cluster.maxX < chunkMinX || cluster.minX > chunkMaxX ||
                cluster.maxZ < chunkMinZ || cluster.minZ > chunkMaxZ)
                continue;

            for (int i = 0; i < cluster.treeCount; ++i)
            {
                const TreeInstance &tree = cluster.trees[i];
                if (!tree.valid)
                    continue;
                if (tree.x + tree.canopyRadius < chunkMinX ||
                    tree.x - tree.canopyRadius > chunkMaxX ||
                    tree.z + tree.canopyRadius < chunkMinZ ||
                    tree.z - tree.canopyRadius > chunkMaxZ)
                    continue;

                rasterizeTree(chunk, tree);
            }
        }
    }
}

TreeLODSample PlainsVegetation::sampleLODColumn(int worldX, int worldZ)
{
    TreeLODSample out{};
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    const int pad = kMaxTreeCanopyRadius + 2;
    const int minCellX = static_cast<int>(std::floor(
        static_cast<float>(worldX - pad) / kClusterCellSize));
    const int maxCellX = static_cast<int>(std::floor(
        static_cast<float>(worldX + pad) / kClusterCellSize));
    const int minCellZ = static_cast<int>(std::floor(
        static_cast<float>(worldZ - pad) / kClusterCellSize));
    const int maxCellZ = static_cast<int>(std::floor(
        static_cast<float>(worldZ + pad) / kClusterCellSize));

    for (int cz = minCellZ; cz <= maxCellZ; ++cz)
    {
        for (int cx = minCellX; cx <= maxCellX; ++cx)
        {
            const ClusterLayout &cluster = getCluster(cx, cz, seedBase);
            if (!cluster.active)
                continue;
            if (worldX < cluster.minX || worldX > cluster.maxX ||
                worldZ < cluster.minZ || worldZ > cluster.maxZ)
                continue;

            for (int i = 0; i < cluster.treeCount; ++i)
            {
                const TreeInstance &tree = cluster.trees[i];
                if (!tree.valid)
                    continue;
                const int dx = worldX - tree.x;
                const int dz = worldZ - tree.z;
                const int R = tree.canopyRadius;
                if (std::abs(dx) > R || std::abs(dz) > R)
                    continue;

                const float dist = std::sqrt(static_cast<float>(dx * dx + dz * dz));
                if (dist > static_cast<float>(R) + 0.35f)
                    continue;

                const int gy = tree.groundY;
                const int H = tree.height;

                // Trunk check
                const float trunkR = (tree.type == TreeArchetype::AncientOak) ? 1.6f : 1.1f;
                if (dist <= trunkR)
                {
                    const int tBot = gy + 1;
                    const int tTop = gy + H;
                    const BlockType logBt = (tree.type == TreeArchetype::MultiStemBirch)
                        ? BlockType::BirchLog
                        : ((tree.type == TreeArchetype::PalmTree)
                               ? BlockType::PalmLog
                               : BlockType::OakLog);
                    if (!out.hasTrunk || tTop > out.trunkTopY)
                    {
                        out.hasTrunk = true;
                        out.trunkBottomY = tBot;
                        out.trunkTopY = tTop;
                        out.trunkBlock = logBt;
                    }
                }

                // Canopy envelope per archetype
                int cBot = 0;
                int cTop = -1;
                BlockType leafBt = BlockType::OakLeaves;
                const float rn = dist / std::max(1.0f, static_cast<float>(R));

                switch (tree.type)
                {
                case TreeArchetype::AncientOak:
                {
                    const int midY = gy + (H * 4) / 5;
                    const float dome = std::sqrt(std::max(0.0f, 1.0f - rn * rn));
                    cBot = midY - static_cast<int>(std::lround(2.0f * dome));
                    cTop = gy + H + static_cast<int>(std::lround(3.5f * dome));
                    leafBt = BlockType::OakLeaves;
                    break;
                }
                case TreeArchetype::UmbrellaCanopy:
                {
                    cBot = gy + H - 1;
                    cTop = gy + H + (rn < 0.72f ? 3 : 2);
                    leafBt = BlockType::BirchLeaves;
                    break;
                }
                case TreeArchetype::WeepingWillow:
                {
                    const float dome = std::sqrt(std::max(0.0f, 1.0f - rn * rn));
                    cTop = gy + H + static_cast<int>(std::lround(3.0f * dome));
                    cBot = (rn > 0.62f) ? (gy + H - 5) : (gy + H - 2);
                    leafBt = (rn > 0.68f) ? BlockType::BirchLeaves : BlockType::OakLeaves;
                    break;
                }
                case TreeArchetype::MultiStemBirch:
                {
                    const float dome = std::sqrt(std::max(0.0f, 1.0f - rn * rn));
                    cBot = gy + (H * 3) / 5;
                    cTop = gy + H + static_cast<int>(std::lround(2.5f * dome));
                    leafBt = BlockType::BirchLeaves;
                    break;
                }
                case TreeArchetype::GiantPine:
                {
                    cBot = gy + 5;
                    cTop = gy + 5 + static_cast<int>(std::lround(
                        static_cast<float>(H - 3) * (1.0f - rn * 0.88f)));
                    leafBt = BlockType::PineLeaves;
                    break;
                }
                case TreeArchetype::PalmTree:
                {
                    cBot = gy + H - 2;
                    cTop = gy + H + 1;
                    leafBt = BlockType::PalmLeaves;
                    break;
                }
                }

                if (cTop >= cBot)
                {
                    if (!out.hasCanopy)
                    {
                        out.hasCanopy = true;
                        out.canopyBottomY = cBot;
                        out.canopyTopY = cTop;
                        out.canopyBlock = leafBt;
                    }
                    else
                    {
                        out.canopyBottomY = std::min(out.canopyBottomY, cBot);
                        if (cTop > out.canopyTopY)
                        {
                            out.canopyTopY = cTop;
                            out.canopyBlock = leafBt;
                        }
                    }
                }
            }
        }
    }

    return out;
}
