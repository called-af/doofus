#include "ContinentLakes.h"

#include "ContinentTerrain.h"
#include "HellTerrain.h"
#include "TerrainSampler.h"
#include "VolcanicMountain.h"
#include "FrostMountain.h"
#include "DesertSpike.h"
#include "DesertTerrain.h"
#include "../biome/BiomeManager.h"
#include "../climate/ClimateSampler.h"
#include "../noise/Noise.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace
{

struct ContinentalLakeLayout
{
    int cellX = 0;
    int cellZ = 0;
    uint32_t seed = 0;
    bool spawned = false;

    float centerX = 0.0f;
    float centerZ = 0.0f;
    float radius = 0.0f;
    float cosO = 1.0f;
    float sinO = 0.0f;
    float stretchX = 1.25f;
    float stretchZ = 0.85f;
    float phaseA = 0.0f;
    float phaseB = 0.0f;
    float phaseC = 0.0f;

    int centerRawH = 0;
    int rimMinH = 0;
    int targetDepth = 0;
    int waterY = 0;
    int bedY = 0;
    float drop = 0.0f;
};

inline uint32_t hashCoords(int x, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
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

inline float smoothstep01(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

bool blockedByOverlay(int worldX, int worldZ)
{
    if (VolcanicMountain::isActiveAt(worldX, worldZ))
        return true;
    if (FrostMountain::isActiveAt(worldX, worldZ))
        return true;
    if (DesertTerrain::isActiveAt(worldX, worldZ))
        return true;
    if (DesertSpike::isActiveAt(worldX, worldZ))
        return true;
    if (HellTerrain::getPillarExtraHeight(worldX, worldZ) > 0)
        return true;
    return false;
}

bool columnBiomeAllowed(int worldX, int worldZ, const TerrainSample &terrain,
                        bool &outMountain)
{
    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
    if (pDepth <= Setting::continentEdgeZoneDepth)
        return false;

    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
    const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);
    const BiomeFamily family = BiomeManager::blendFamily(blend);
    if (family != BiomeFamily::Mountain && family != BiomeFamily::Plains)
        return false;
    outMountain = (family == BiomeFamily::Mountain);
    return true;
}

float boundaryShape(const ContinentalLakeLayout &layout, float angle)
{
    const float shape = 0.86f +
        0.09f * std::sin(angle * 3.0f + layout.phaseA) +
        0.05f * std::sin(angle * 5.0f + layout.phaseB) +
        0.03f * std::sin(angle * 2.0f + layout.phaseC);
    return std::clamp(shape, 0.68f, 1.0f);
}

const ContinentalLakeLayout &getLayout(int cellX, int cellZ, uint32_t seedBase)
{
    struct Entry
    {
        int cellX = 0;
        int cellZ = 0;
        uint32_t seed = 0;
        bool valid = false;
        ContinentalLakeLayout layout{};
    };
    constexpr int kSets = 64;
    constexpr int kWays = 4;
    static thread_local Entry cache[kSets][kWays];
    static thread_local unsigned char nextWay[kSets];

    const uint32_t h = hashCoords(cellX, cellZ, seedBase) ^
                       (seedBase * 0x9e3779b1u);
    const int setIdx = static_cast<int>(h & (kSets - 1));
    Entry *set = cache[setIdx];
    for (int w = 0; w < kWays; ++w)
    {
        Entry &e = set[w];
        if (e.valid && e.cellX == cellX && e.cellZ == cellZ &&
            e.seed == seedBase)
            return e.layout;
    }

    int way = nextWay[setIdx]++ & (kWays - 1);
    for (int w = 0; w < kWays; ++w)
    {
        if (!set[w].valid)
        {
            way = w;
            break;
        }
    }
    Entry &slot = set[way];
    slot.cellX = cellX;
    slot.cellZ = cellZ;
    slot.seed = seedBase;
    slot.valid = true;

    ContinentalLakeLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    if (cellRand(9501u) >= Setting::continentLakeSpawnChance)
    {
        slot.layout = layout;
        return slot.layout;
    }

    const float cellSize = Setting::continentLakeCellSize;
    const float minRadius = static_cast<float>(Setting::continentLakeMinRadius);
    const float maxRadius = static_cast<float>(Setting::continentLakeMaxRadius);
    float radius = minRadius + (maxRadius - minRadius) * cellRand(9502u);
    const int depthRange = std::max(1, Setting::continentLakeMaxDepth -
                                           Setting::continentLakeMinDepth + 1);
    int targetDepth = Setting::continentLakeMinDepth +
        static_cast<int>(std::floor(cellRand(9503u) * static_cast<float>(depthRange)));
    const float orientAngle = cellRand(9520u) * 6.28318530718f;
    const float cosO = std::cos(orientAngle);
    const float sinO = std::sin(orientAngle);
    const float stretchX = 1.08f + 0.44f * cellRand(9521u);
    const float stretchZ = 0.72f + 0.28f * cellRand(9522u);
    const float phaseA = cellRand(9531u) * 6.28318530718f;
    const float phaseB = cellRand(9532u) * 6.28318530718f;
    const float phaseC = cellRand(9533u) * 6.28318530718f;

    const float margin = std::min(cellSize * 0.45f, maxRadius * 1.15f + 6.0f);
    const float baseX = (static_cast<float>(cellX) + 0.5f) * cellSize;
    const float baseZ = (static_cast<float>(cellZ) + 0.5f) * cellSize;
    const float innerHalf = std::max(1.0f, cellSize * 0.5f - margin);
    const float loX = baseX - innerHalf;
    const float hiX = baseX + innerHalf;
    const float loZ = baseZ - innerHalf;
    const float hiZ = baseZ + innerHalf;

    const int attempts = std::max(1, Setting::continentLakeSiteAttempts);
    // Ring directions: 8 evenly spaced probes around the basin rim. Their
    // heights are also reused for the overlay/biome eligibility check.
    constexpr int kRing = 8;
    const double kTwoPi = 6.28318530717958647692;

    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        const float rx = cellRand(9510u + static_cast<uint32_t>(attempt) * 7u);
        const float rz = cellRand(9511u + static_cast<uint32_t>(attempt) * 7u);
        const int centerX = static_cast<int>(std::floor(loX + (hiX - loX) * rx));
        const int centerZ = static_cast<int>(std::floor(loZ + (hiZ - loZ) * rz));

        const TerrainSample centerTerrain = TerrainSampler::sample(centerX, centerZ);
        const int centerH = ContinentTerrain::sampleHeightAt(centerX, centerZ, centerTerrain);
        if (centerH < Setting::continentLakeMinHeight)
            continue;
        if (blockedByOverlay(centerX, centerZ))
            continue;
        bool centerMountain = false;
        if (!columnBiomeAllowed(centerX, centerZ, centerTerrain, centerMountain))
            continue;

        int rimMin = std::numeric_limits<int>::max();
        int rimSum = 0;
        bool ringValid = true;
        TerrainSample ringTerrain[kRing];
        int ringHeights[kRing];
        for (int k = 0; k < kRing; ++k)
        {
            const double ang = static_cast<double>(k) * kTwoPi / static_cast<double>(kRing);
            const int sx = static_cast<int>(std::lround(
                static_cast<float>(centerX) + std::cos(ang) * radius));
            const int sz = static_cast<int>(std::lround(
                static_cast<float>(centerZ) + std::sin(ang) * radius));
            ringTerrain[k] = TerrainSampler::sample(sx, sz);
            const int h = ContinentTerrain::sampleHeightAt(sx, sz, ringTerrain[k]);
            if (h <= 0)
            {
                ringValid = false;
                break;
            }
            ringHeights[k] = h;
            rimMin = std::min(rimMin, h);
            rimSum += h;
        }
        if (!ringValid)
            continue;

        const int rimAvg = (rimSum + kRing / 2) / kRing;
        if (rimMin < centerH - Setting::continentLakeReliefMargin)
            continue;
        if (rimAvg < centerH + Setting::continentLakeAvgRelief)
            continue;

        // When the natural hollow is deeper/bigger, let the lake grow wider & deeper
        // so big Plains and Mountain basins become real lakes instead of tiny puddles.
        const int hollowRelief = std::max(0, rimAvg - centerH);
        const float reliefBoost = std::clamp(static_cast<float>(hollowRelief) / 14.0f, 0.0f, 1.0f);
        const float maxStretch = std::max(stretchX, stretchZ);
        const float cellMinX = static_cast<float>(cellX) * cellSize;
        const float cellMaxX = cellMinX + cellSize;
        const float cellMinZ = static_cast<float>(cellZ) * cellSize;
        const float cellMaxZ = cellMinZ + cellSize;
        const float distToBorder = std::min(
            std::min(static_cast<float>(centerX) - cellMinX, cellMaxX - static_cast<float>(centerX)),
            std::min(static_cast<float>(centerZ) - cellMinZ, cellMaxZ - static_cast<float>(centerZ))) - 3.0f;
        const float safeMaxR = std::max(minRadius * 0.5f, distToBorder / std::max(0.5f, maxStretch));
        const float effectiveRadius = std::min(
            safeMaxR,
            radius * (1.0f + 0.35f * reliefBoost));
        const int effectiveDepth = std::clamp(
            targetDepth + static_cast<int>(std::lround(4.0f * reliefBoost)),
            Setting::continentLakeMinDepth,
            Setting::continentLakeMaxDepth);
        const float clampedDepth = static_cast<float>(effectiveDepth);

        // Only spawn when the whole rim is free of overlays and stays inside
        // Mountain/Plains so the footprint does not cut through another zone.
        bool ringAllowed = true;
        for (int k = 0; k < kRing; ++k)
        {
            const double ang = static_cast<double>(k) * kTwoPi / static_cast<double>(kRing);
            const int sx = static_cast<int>(std::lround(
                static_cast<float>(centerX) + std::cos(ang) * radius));
            const int sz = static_cast<int>(std::lround(
                static_cast<float>(centerZ) + std::sin(ang) * radius));
            if (blockedByOverlay(sx, sz))
            {
                ringAllowed = false;
                break;
            }
            bool ringMountain = false;
            if (!columnBiomeAllowed(sx, sz, ringTerrain[k], ringMountain))
            {
                ringAllowed = false;
                break;
            }
        }
        if (!ringAllowed)
            continue;

        // Flat water surface always sits at least 2 blocks below the lowest
        // rim point, so surrounding terrain is visibly higher than the lake.
        int waterY = std::min(rimMin - 2, centerH + static_cast<int>(clampedDepth));
        waterY = std::min(waterY, Setting::worldHeight - 2);
        if (waterY <= 1)
            continue;

        // The irregular shoreline (shapedRadius) can bulge outside the coarse
        // rim probes. Verify the terrain just outside the actual footprint is
        // at least as high as the water surface so the lake cannot spill or
        // expose a floating water edge, lowering the level if necessary.
        constexpr int kBoundary = 12;
        int boundaryMin = std::numeric_limits<int>::max();
        bool boundaryValid = true;
        auto shapeAt = [&](double ang)
        {
            return std::clamp(
                0.86f +
                    0.09f * std::sin(static_cast<float>(ang) * 3.0f + phaseA) +
                    0.05f * std::sin(static_cast<float>(ang) * 5.0f + phaseB) +
                    0.03f * std::sin(static_cast<float>(ang) * 2.0f + phaseC),
                0.68f, 1.0f);
        };
        for (int k = 0; k < kBoundary; ++k)
        {
            const double ang = static_cast<double>(k) * kTwoPi /
                               static_cast<double>(kBoundary);
            const float boundaryR = effectiveRadius * shapeAt(ang) + 2.0f;
            const float lx = std::cos(static_cast<float>(ang)) * boundaryR * stretchX;
            const float lz = std::sin(static_cast<float>(ang)) * boundaryR * stretchZ;
            const int sx = static_cast<int>(std::lround(
                static_cast<float>(centerX) + lx * cosO - lz * sinO));
            const int sz = static_cast<int>(std::lround(
                static_cast<float>(centerZ) + lx * sinO + lz * cosO));
            const TerrainSample boundaryTerrain = TerrainSampler::sample(sx, sz);
            const int h = ContinentTerrain::sampleHeightAt(sx, sz, boundaryTerrain);
            if (h <= 0)
            {
                boundaryValid = false;
                break;
            }
            boundaryMin = std::min(boundaryMin, h);
        }
        if (!boundaryValid)
            continue;
        if (boundaryMin < waterY + 1)
            waterY = boundaryMin - 1;
        if (waterY <= 1)
            continue;

        const int bedY = waterY - static_cast<int>(clampedDepth);
        const float drop = std::max(0.0f, static_cast<float>(centerH - bedY));
        if (drop > static_cast<float>(Setting::continentLakeMaxCarve))
            continue;

        layout.centerX = static_cast<float>(centerX);
        layout.centerZ = static_cast<float>(centerZ);
        layout.radius = effectiveRadius;
        layout.cosO = cosO;
        layout.sinO = sinO;
        layout.stretchX = stretchX;
        layout.stretchZ = stretchZ;
        layout.phaseA = phaseA;
        layout.phaseB = phaseB;
        layout.phaseC = phaseC;
        layout.centerRawH = centerH;
        layout.rimMinH = rimMin;
        layout.targetDepth = effectiveDepth;
        layout.waterY = waterY;
        layout.bedY = bedY;
        layout.drop = drop;
        layout.spawned = true;
        break;
    }

    slot.layout = layout;
    return slot.layout;
}

const ContinentalLakeLayout &getMegaLakeLayout(int cellX, int cellZ, uint32_t seedBase)
{
    struct Entry
    {
        int cellX = 0;
        int cellZ = 0;
        uint32_t seed = 0;
        bool valid = false;
        ContinentalLakeLayout layout{};
    };
    constexpr int kSets = 16;
    constexpr int kWays = 4;
    static thread_local Entry cache[kSets][kWays];
    static thread_local unsigned char nextWay[kSets];

    const uint32_t h = (hashCoords(cellX, cellZ, seedBase) ^
                        (seedBase * 0x85ebca6bu)) >> 8;
    const int setIdx = static_cast<int>(h & (kSets - 1));
    Entry *set = cache[setIdx];
    for (int w = 0; w < kWays; ++w)
    {
        Entry &e = set[w];
        if (e.valid && e.cellX == cellX && e.cellZ == cellZ &&
            e.seed == seedBase)
            return e.layout;
    }

    int way = nextWay[setIdx]++ & (kWays - 1);
    for (int w = 0; w < kWays; ++w)
    {
        if (!set[w].valid)
        {
            way = w;
            break;
        }
    }
    Entry &slot = set[way];
    slot.cellX = cellX;
    slot.cellZ = cellZ;
    slot.seed = seedBase;
    slot.valid = true;

    ContinentalLakeLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    if (cellRand(9801u) >= Setting::continentSeaLakeSpawnChance)
    {
        slot.layout = layout;
        return slot.layout;
    }

    const float cellSize = Setting::continentSeaLakeCellSize;
    const float minRadius = static_cast<float>(Setting::continentSeaLakeMinRadius);
    const float maxRadius = static_cast<float>(Setting::continentSeaLakeMaxRadius);
    const float radius = minRadius + (maxRadius - minRadius) * cellRand(9802u);
    const int depthRange = std::max(1, Setting::continentSeaLakeMaxDepth -
                                           Setting::continentSeaLakeMinDepth + 1);
    const int targetDepth = Setting::continentSeaLakeMinDepth +
        static_cast<int>(std::floor(cellRand(9803u) * static_cast<float>(depthRange)));
    const float orientAngle = cellRand(9820u) * 6.28318530718f;
    const float cosO = std::cos(orientAngle);
    const float sinO = std::sin(orientAngle);
    const float stretchX = 1.15f + 0.45f * cellRand(9821u);
    const float stretchZ = 0.72f + 0.28f * cellRand(9822u);
    const float phaseA = cellRand(9831u) * 6.28318530718f;
    const float phaseB = cellRand(9832u) * 6.28318530718f;
    const float phaseC = cellRand(9833u) * 6.28318530718f;

    const float baseX = (static_cast<float>(cellX) + 0.5f) * cellSize;
    const float baseZ = (static_cast<float>(cellZ) + 0.5f) * cellSize;
    const float maxStretch = std::max(stretchX, stretchZ);
    const float margin = std::min(cellSize * 0.42f, radius * maxStretch * 0.55f);
    const float innerHalf = std::max(1.0f, cellSize * 0.5f - margin);
    const float loX = baseX - innerHalf;
    const float hiX = baseX + innerHalf;
    const float loZ = baseZ - innerHalf;
    const float hiZ = baseZ + innerHalf;

    const int attempts = std::max(1, Setting::continentSeaLakeAttempts);
    constexpr int kRing = 12;
    const double kTwoPi = 6.28318530717958647692;

    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        const float rx = cellRand(9810u + static_cast<uint32_t>(attempt) * 7u);
        const float rz = cellRand(9811u + static_cast<uint32_t>(attempt) * 7u);
        const int centerX = static_cast<int>(std::floor(loX + (hiX - loX) * rx));
        const int centerZ = static_cast<int>(std::floor(loZ + (hiZ - loZ) * rz));

        const TerrainSample centerTerrain = TerrainSampler::sample(centerX, centerZ);
        const int centerH = ContinentTerrain::sampleHeightAt(centerX, centerZ, centerTerrain);
        if (centerH < Setting::continentLakeMinHeight)
            continue;
        if (blockedByOverlay(centerX, centerZ))
            continue;
        bool centerMountain = false;
        if (!columnBiomeAllowed(centerX, centerZ, centerTerrain, centerMountain))
            continue;

        // Clamp radius cleanly inside the macro cell so the sea-lake never clips.
        const float cellMinX = static_cast<float>(cellX) * cellSize;
        const float cellMaxX = cellMinX + cellSize;
        const float cellMinZ = static_cast<float>(cellZ) * cellSize;
        const float cellMaxZ = cellMinZ + cellSize;
        const float distToBorder = std::min(
            std::min(static_cast<float>(centerX) - cellMinX, cellMaxX - static_cast<float>(centerX)),
            std::min(static_cast<float>(centerZ) - cellMinZ, cellMaxZ - static_cast<float>(centerZ))) - 6.0f;
        const float safeR = std::min(radius, distToBorder / std::max(0.5f, maxStretch));
        if (safeR < minRadius * 0.72f)
            continue;

        int rimMin = std::numeric_limits<int>::max();
        int rimSum = 0;
        bool ringValid = true;
        for (int k = 0; k < kRing; ++k)
        {
            const double ang = static_cast<double>(k) * kTwoPi / static_cast<double>(kRing);
            const float lx = std::cos(static_cast<float>(ang)) * safeR * stretchX;
            const float lz = std::sin(static_cast<float>(ang)) * safeR * stretchZ;
            const int sx = static_cast<int>(std::lround(
                static_cast<float>(centerX) + lx * cosO - lz * sinO));
            const int sz = static_cast<int>(std::lround(
                static_cast<float>(centerZ) + lx * sinO + lz * cosO));
            const TerrainSample rt = TerrainSampler::sample(sx, sz);
            const int h = ContinentTerrain::sampleHeightAt(sx, sz, rt);
            if (h <= 0 || blockedByOverlay(sx, sz))
            {
                ringValid = false;
                break;
            }
            bool ringMountain = false;
            if (!columnBiomeAllowed(sx, sz, rt, ringMountain))
            {
                ringValid = false;
                break;
            }
            rimMin = std::min(rimMin, h);
            rimSum += h;
        }
        if (!ringValid)
            continue;

        const int rimAvg = (rimSum + kRing / 2) / kRing;
        if (rimMin < centerH - 8)
            continue;
        if (rimAvg - centerH < Setting::continentSeaLakeMinRelief)
            continue;

        int waterY = std::min(rimMin - 2, centerH + targetDepth);
        waterY = std::min(waterY, Setting::worldHeight - 2);
        if (waterY <= 1)
            continue;

        // Verify actual irregular boundary stays above water surface.
        constexpr int kBoundary = 16;
        int boundaryMin = std::numeric_limits<int>::max();
        bool boundaryValid = true;
        auto shapeAt = [&](double ang)
        {
            return std::clamp(
                0.86f +
                    0.09f * std::sin(static_cast<float>(ang) * 3.0f + phaseA) +
                    0.05f * std::sin(static_cast<float>(ang) * 5.0f + phaseB) +
                    0.03f * std::sin(static_cast<float>(ang) * 2.0f + phaseC),
                0.68f, 1.0f);
        };
        for (int k = 0; k < kBoundary; ++k)
        {
            const double ang = static_cast<double>(k) * kTwoPi / static_cast<double>(kBoundary);
            const float boundaryR = safeR * shapeAt(ang) + 2.0f;
            const float lx = std::cos(static_cast<float>(ang)) * boundaryR * stretchX;
            const float lz = std::sin(static_cast<float>(ang)) * boundaryR * stretchZ;
            const int sx = static_cast<int>(std::lround(
                static_cast<float>(centerX) + lx * cosO - lz * sinO));
            const int sz = static_cast<int>(std::lround(
                static_cast<float>(centerZ) + lx * sinO + lz * cosO));
            const TerrainSample bt = TerrainSampler::sample(sx, sz);
            const int h = ContinentTerrain::sampleHeightAt(sx, sz, bt);
            if (h <= 0)
            {
                boundaryValid = false;
                break;
            }
            boundaryMin = std::min(boundaryMin, h);
        }
        if (!boundaryValid)
            continue;
        if (boundaryMin < waterY + 1)
            waterY = boundaryMin - 1;
        if (waterY <= 1)
            continue;

        const int bedY = waterY - targetDepth;
        const float drop = std::max(0.0f, static_cast<float>(centerH - bedY));
        if (drop > static_cast<float>(Setting::continentSeaLakeMaxCarve))
            continue;

        layout.centerX = static_cast<float>(centerX);
        layout.centerZ = static_cast<float>(centerZ);
        layout.radius = safeR;
        layout.cosO = cosO;
        layout.sinO = sinO;
        layout.stretchX = stretchX;
        layout.stretchZ = stretchZ;
        layout.phaseA = phaseA;
        layout.phaseB = phaseB;
        layout.phaseC = phaseC;
        layout.centerRawH = centerH;
        layout.rimMinH = rimMin;
        layout.targetDepth = targetDepth;
        layout.waterY = waterY;
        layout.bedY = bedY;
        layout.drop = drop;
        layout.spawned = true;
        break;
    }

    slot.layout = layout;
    return slot.layout;
}

// Deterministic cluster noise for natural boulder/rock mounds along lake shores.
inline float shoreRockClusterValue(int worldX, int worldZ, uint32_t seed)
{
    const float cLow = Noise::smooth(
        static_cast<float>(worldX) * 0.055f,
        static_cast<float>(worldZ) * 0.055f,
        static_cast<int>(seed + 9721u));
    const float cHi = Noise::smooth(
        static_cast<float>(worldX) * 0.145f,
        static_cast<float>(worldZ) * 0.145f,
        static_cast<int>(seed + 9722u));
    return cLow * 0.65f + cHi * 0.35f;
}

bool tryEvalLakeLayout(const ContinentalLakeLayout &layout, int worldX, int worldZ,
                       const TerrainSample *terrain, int rawHeight,
                       bool overlaysKnownClear,
                       ContinentLakeColumnSample &out)
{
    if (!layout.spawned)
        return false;

    const float dx = static_cast<float>(worldX) - layout.centerX;
    const float dz = static_cast<float>(worldZ) - layout.centerZ;
    const float maxStretch = std::max(layout.stretchX, layout.stretchZ);
    const float maxDist = layout.radius * maxStretch;
    if (std::abs(dx) >= maxDist || std::abs(dz) >= maxDist)
        return false;

    const float lx = (dx * layout.cosO + dz * layout.sinO) / std::max(0.25f, layout.stretchX);
    const float lz = (-dx * layout.sinO + dz * layout.cosO) / std::max(0.25f, layout.stretchZ);
    const float dist = std::sqrt(lx * lx + lz * lz);
    const float angle = std::atan2(lz, lx);
    const float shapedRadius = layout.radius * boundaryShape(layout, angle);
    if (dist >= shapedRadius)
        return false;

    TerrainSample localTerrain{};
    const TerrainSample &ts = terrain ? *terrain : localTerrain;
    if (!terrain)
        localTerrain = TerrainSampler::sample(worldX, worldZ);

    if (!overlaysKnownClear && blockedByOverlay(worldX, worldZ))
        return false;

    int rawH = rawHeight;
    if (rawH <= 0)
        rawH = ContinentTerrain::sampleHeightAt(worldX, worldZ, ts);
    if (rawH <= 0)
        return false;

    const float rn = dist / std::max(1.0f, shapedRadius);
    const float profile = 1.0f - smoothstep01(rn);
    const int carve = static_cast<int>(std::lround(layout.drop * profile));
    int groundTop = std::max(1, rawH - carve);
    if (groundTop > rawH)
        groundTop = rawH;

    constexpr float kShoreBand = 4.0f;
    if (shapedRadius - dist <= kShoreBand && groundTop < layout.waterY)
        groundTop = layout.waterY;

    // Natural boulder/rock clusters along the outer lake shoreline.
    if (rn >= 0.80f)
    {
        const float cluster = shoreRockClusterValue(worldX, worldZ, layout.seed);
        if (cluster > 0.66f)
        {
            const float bumpT = (cluster - 0.66f) / 0.34f;
            const int rockLift = 1 + static_cast<int>(std::floor(bumpT * 2.8f));
            groundTop = std::min(Setting::worldHeight - 2,
                                 std::max(groundTop, layout.waterY) + rockLift);
        }
    }

    const float rawP = std::clamp(
        (ts.plateau - Setting::plateauThreshold) / (1.0f - Setting::plateauThreshold),
        0.0f, 1.0f);
    const float pDepth = rawP * rawP * (3.0f - 2.0f * rawP);
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
    const BiomeBlend blend = BiomeManager::getBlend(ts, climate, pDepth);
    const bool mountain = (BiomeManager::blendFamily(blend) == BiomeFamily::Mountain);

    out.active = true;
    out.rawHeight = rawH;
    out.groundTop = groundTop;
    out.waterTop = layout.waterY;
    out.mask = profile;
    out.mountainFamily = mountain;
    return true;
}

// Finds the single nearest lower lake relative to `hi`'s OWN cell neighborhood.
// Rules:
//   - Target must be strictly lower (waterY diff >= kMinDrop).
//   - Center-to-center distance must be <= kMaxReach so rivers stay local.
//   - kMinDrop prevents rivers between lakes that are nearly the same level.
bool findNearestLowerLake(const ContinentalLakeLayout &hi,
                          uint32_t seedBase,
                          ContinentalLakeLayout &outBest,
                          float &outCenterDist)
{
    // Minimum water-level difference for a river to be warranted.
    constexpr int   kMinDrop   = 8;
    // Maximum center-to-center distance — prevents rivers crossing large hills.
    constexpr float kMaxReach  = 480.0f;

    const float cellSize = Setting::continentLakeCellSize;
    const float seaCellSize = Setting::continentSeaLakeCellSize;
    const int hiCx = static_cast<int>(std::floor(hi.centerX / cellSize));
    const int hiCz = static_cast<int>(std::floor(hi.centerZ / cellSize));
    const int hiScx = static_cast<int>(std::floor(hi.centerX / seaCellSize));
    const int hiScz = static_cast<int>(std::floor(hi.centerZ / seaCellSize));

    bool found = false;
    float bestDistSq = 1e30f;
    const float maxReachSq = kMaxReach * kMaxReach;

    auto consider = [&](const ContinentalLakeLayout &cand)
    {
        if (!cand.spawned)
            return;
        if (cand.centerX == hi.centerX && cand.centerZ == hi.centerZ)
            return;
        // Must be meaningfully lower, not just a tiny step.
        if (hi.waterY - cand.waterY < kMinDrop)
            return;
        const float dx = cand.centerX - hi.centerX;
        const float dz = cand.centerZ - hi.centerZ;
        const float dSq = dx * dx + dz * dz;
        // Too close (overlapping) or too far.
        if (dSq < 144.0f || dSq > maxReachSq || dSq >= bestDistSq)
            return;
        bestDistSq = dSq;
        outBest = cand;
        found = true;
    };

    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
            consider(getMegaLakeLayout(hiScx + dx, hiScz + dz, seedBase));

    for (int dz = -1; dz <= 1; ++dz)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            const ContinentalLakeLayout nb = getLayout(hiCx + dx, hiCz + dz, seedBase);
            if (!nb.spawned)
                continue;
            const int nScx = static_cast<int>(std::floor(nb.centerX / seaCellSize));
            const int nScz = static_cast<int>(std::floor(nb.centerZ / seaCellSize));
            const ContinentalLakeLayout nSea = getMegaLakeLayout(nScx, nScz, seedBase);
            if (nSea.spawned)
            {
                const float sdx = nb.centerX - nSea.centerX;
                const float sdz = nb.centerZ - nSea.centerZ;
                const float minSep = nSea.radius * std::max(nSea.stretchX, nSea.stretchZ) +
                                     nb.radius * std::max(nb.stretchX, nb.stretchZ) * 0.55f;
                if (sdx * sdx + sdz * sdz < minSep * minSep)
                    continue;
            }
            consider(nb);
        }
    }

    if (found)
        outCenterDist = std::sqrt(bestDistSq);
    return found;
}

// River noise cluster for boulders along river banks.
inline float riverRockClusterValue(int worldX, int worldZ, uint32_t seed)
{
    const float cLow = Noise::smooth(
        static_cast<float>(worldX) * 0.048f,
        static_cast<float>(worldZ) * 0.048f,
        static_cast<int>(seed + 9871u));
    const float cMid = Noise::smooth(
        static_cast<float>(worldX) * 0.112f,
        static_cast<float>(worldZ) * 0.112f,
        static_cast<int>(seed + 9872u));
    const float cHi = Noise::smooth(
        static_cast<float>(worldX) * 0.230f,
        static_cast<float>(worldZ) * 0.230f,
        static_cast<int>(seed + 9873u));
    return cLow * 0.50f + cMid * 0.32f + cHi * 0.18f;
}

// Carves a meandering river channel between a higher lake and a lower one.
// Key design rules:
//   1. Terrain feasibility: probe N points along the straight axis. If terrain
//      at any probe is significantly above streamWaterY at that point, the river
//      would have to cut through a hill — skip this pair entirely. This prevents
//      rivers climbing over mountains.
//   2. The river only spawns when the two lakes are close and the lower one is
//      meaningfully lower (enforced in findNearestLowerLake).
//   3. streamWaterY follows the actual terrain drop (smoothstep), so the river
//      surface descends naturally with the slope.
//   4. Waterfall: at a column where rawH is well above streamWaterY the river
//      carves through the step and fills the column with water (cascade face).
//      This only triggers at localised cliff edges, not across whole hills.
//   5. Boulder clusters form on the outer bank from 3-octave cluster noise.

struct ResolvedStreamCandidate
{
    ContinentalLakeLayout hi{};
    ContinentalLakeLayout lo{};
    float vx = 0.0f;
    float vz = 0.0f;
    float dirX = 0.0f;
    float dirZ = 0.0f;
    float segLenSq = 1.0f;
    float tStart = 0.0f;
    float tEnd = 1.0f;
    uint32_t pairSeed = 0;
};

inline float directionalLakeRadius(const ContinentalLakeLayout &lake,
                                   float dirX, float dirZ)
{
    const float lx = (dirX * lake.cosO + dirZ * lake.sinO) / std::max(0.25f, lake.stretchX);
    const float lz = (-dirX * lake.sinO + dirZ * lake.cosO) / std::max(0.25f, lake.stretchZ);
    const float len = std::sqrt(lx * lx + lz * lz);
    if (len < 1e-4f)
        return lake.radius * 0.72f;
    const float ang = std::atan2(lz, lx);
    return (lake.radius * boundaryShape(lake, ang)) / len;
}

// Source lake gathering + nearest lower-lake search + axis feasibility probes
// depend ONLY on the cell, not on the individual column. Caching the resolved
// candidates once per cell removes 9 layout lookups, up to 16 nearest-lake
// searches and 5 terrain probes per column from the hot path.
struct StreamCellCacheEntry
{
    int cellX = 0;
    int cellZ = 0;
    int seaCellX = 0;
    int seaCellZ = 0;
    uint32_t seed = 0;
    bool valid = false;
    ResolvedStreamCandidate streams[16]{};
    int streamCount = 0;
};

const StreamCellCacheEntry &getResolvedStreams(int cellX, int cellZ,
                                               int seaCellX, int seaCellZ,
                                               const ContinentalLakeLayout &seaLayout,
                                               uint32_t seedBase)
{
    constexpr int kSets = 16;
    constexpr int kWays = 4;
    static thread_local StreamCellCacheEntry cache[kSets][kWays];
    static thread_local unsigned char nextWay[kSets];

    const uint32_t h = (hashCoords(cellX, cellZ, seedBase) ^
                        (static_cast<uint32_t>(seaCellX) * 0x9e3779b1u) ^
                        (static_cast<uint32_t>(seaCellZ) * 0x85ebca6bu)) >> 6;
    const int setIdx = static_cast<int>(h & (kSets - 1));
    StreamCellCacheEntry *set = cache[setIdx];
    for (int w = 0; w < kWays; ++w)
    {
        StreamCellCacheEntry &e = set[w];
        if (e.valid && e.cellX == cellX && e.cellZ == cellZ &&
            e.seaCellX == seaCellX && e.seaCellZ == seaCellZ &&
            e.seed == seedBase)
            return e;
    }

    StreamCellCacheEntry entry{};
    entry.cellX = cellX;
    entry.cellZ = cellZ;
    entry.seaCellX = seaCellX;
    entry.seaCellZ = seaCellZ;
    entry.seed = seedBase;
    entry.valid = true;

    const float seaCellSize = Setting::continentSeaLakeCellSize;

    constexpr int   kFeasibilityMargin = 10;
    constexpr int   kFeasibilityProbes = 7;
    constexpr float kMaxEdgeGap        = 260.0f;

    // Gather candidate source lakes (wider neighbourhood so borders are seamless).
    ContinentalLakeLayout sources[16]{};
    int srcCount = 0;
    if (seaLayout.spawned)
        sources[srcCount++] = seaLayout;

    for (int dz = -1; dz <= 1 && srcCount < 16; ++dz)
    {
        for (int dx = -1; dx <= 1 && srcCount < 16; ++dx)
        {
            const ContinentalLakeLayout &nb = getLayout(cellX + dx, cellZ + dz, seedBase);
            if (!nb.spawned)
                continue;
            const int nScx = static_cast<int>(std::floor(nb.centerX / seaCellSize));
            const int nScz = static_cast<int>(std::floor(nb.centerZ / seaCellSize));
            const ContinentalLakeLayout &nSea = getMegaLakeLayout(nScx, nScz, seedBase);
            if (nSea.spawned)
            {
                const float sdx = nb.centerX - nSea.centerX;
                const float sdz = nb.centerZ - nSea.centerZ;
                const float minSep = nSea.radius * std::max(nSea.stretchX, nSea.stretchZ) +
                                     nb.radius * std::max(nb.stretchX, nb.stretchZ) * 0.55f;
                if (sdx * sdx + sdz * sdz < minSep * minSep)
                    continue;
            }
            sources[srcCount++] = nb;
        }
    }

    for (int s = 0; s < srcCount && entry.streamCount < 16; ++s)
    {
        const ContinentalLakeLayout &hi = sources[s];
        ContinentalLakeLayout lo{};
        float centerDist = 0.0f;
        if (!findNearestLowerLake(hi, seedBase, lo, centerDist))
            continue;

        const float vx = lo.centerX - hi.centerX;
        const float vz = lo.centerZ - hi.centerZ;
        const float dirX = vx / centerDist;
        const float dirZ = vz / centerDist;
        const float hiEdgeR = directionalLakeRadius(hi, dirX, dirZ);
        const float loEdgeR = directionalLakeRadius(lo, -dirX, -dirZ);
        if (centerDist - hiEdgeR - loEdgeR > kMaxEdgeGap)
            continue;

        // Terrain feasibility check along the axis (cached per cell).
        const float dropSpanCheck = static_cast<float>(hi.waterY - lo.waterY);
        bool feasible = true;
        for (int p = 1; p < kFeasibilityProbes - 1; ++p)
        {
            const float t = static_cast<float>(p) / static_cast<float>(kFeasibilityProbes - 1);
            const int px = static_cast<int>(std::lround(hi.centerX + vx * t));
            const int pz = static_cast<int>(std::lround(hi.centerZ + vz * t));
            const TerrainSample pTerrain = TerrainSampler::sample(px, pz);
            const int pH = ContinentTerrain::sampleHeightAt(px, pz, pTerrain);
            const float expectedWaterY = static_cast<float>(hi.waterY) -
                                         dropSpanCheck * smoothstep01(t);
            if (pH > static_cast<int>(std::ceil(expectedWaterY)) + kFeasibilityMargin)
            {
                feasible = false;
                break;
            }
        }
        if (!feasible)
            continue;

        ResolvedStreamCandidate cand{};
        cand.hi = hi;
        cand.lo = lo;
        cand.vx = vx;
        cand.vz = vz;
        cand.dirX = dirX;
        cand.dirZ = dirZ;
        cand.segLenSq = vx * vx + vz * vz;
        cand.tStart = std::clamp((hiEdgeR * 0.65f) / centerDist, 0.0f, 0.35f);
        cand.tEnd   = std::clamp(1.0f - (loEdgeR * 0.65f) / centerDist, 0.65f, 1.0f);
        cand.pairSeed = (seedBase + 9750u) ^
            (static_cast<uint32_t>(hi.cellX) * 0x27d4eb2du) ^
            (static_cast<uint32_t>(hi.cellZ) * 0x165667b1u) ^
            (static_cast<uint32_t>(lo.cellX) * 0x9e3779b1u) ^
            (static_cast<uint32_t>(lo.cellZ) * 0x85ebca6bu);
        entry.streams[entry.streamCount++] = cand;
    }

    int way = nextWay[setIdx]++ & (kWays - 1);
    for (int w = 0; w < kWays; ++w)
    {
        if (!set[w].valid)
        {
            way = w;
            break;
        }
    }
    set[way] = entry;
    return set[way];
}

bool tryEvalConnectingStream(int worldX, int worldZ,
                             const ContinentalLakeLayout &seaLayout,
                             int cellX, int cellZ,
                             int seaCellX, int seaCellZ, uint32_t seedBase,
                             const TerrainSample *terrain, int rawHeight,
                             bool overlaysKnownClear,
                             ContinentLakeColumnSample &out)
{
    if (!overlaysKnownClear && blockedByOverlay(worldX, worldZ))
        return false;

    constexpr int   kFeasibilityMargin = 10;
    constexpr float kStreamHalfW       = 6.0f;
    constexpr float kBankW             = 7.0f;
    constexpr int   kWaterfallThresh   = 6;
    constexpr float kBoulderThresh     = 0.60f;
    // Largest possible lateral meander offset from the straight axis:
    // ((0.5 * 20) + (0.5 * 7)) * 1 + 20 = 33.5 blocks. Used for an exact
    // conservative corridor reject before doing gradient/noise queries.
    constexpr float kMaxMeanderOffset  = 34.0f;
    constexpr float kCorridorReach     = kStreamHalfW + kBankW + kMaxMeanderOffset;

    const StreamCellCacheEntry &resolved = getResolvedStreams(
        cellX, cellZ, seaCellX, seaCellZ, seaLayout, seedBase);

    for (int s = 0; s < resolved.streamCount; ++s)
    {
        const ResolvedStreamCandidate &cand = resolved.streams[s];
        const ContinentalLakeLayout &hi = cand.hi;
        const ContinentalLakeLayout &lo = cand.lo;

        const float px = static_cast<float>(worldX) - hi.centerX;
        const float pz = static_cast<float>(worldZ) - hi.centerZ;
        const float proj = (px * cand.vx + pz * cand.vz) / cand.segLenSq;
        if (proj < 0.0f || proj > 1.0f)
            continue;
        if (proj < cand.tStart || proj > cand.tEnd)
            continue;

        // Distance from the straight axis; if it is already outside the widest
        // possible meander corridor this column cannot belong to the stream.
        const float perpX = px - cand.vx * proj;
        const float perpZ = pz - cand.vz * proj;
        if (perpX * perpX + perpZ * perpZ > kCorridorReach * kCorridorReach)
            continue;

        const float dropT = std::clamp((proj - cand.tStart) /
                                           std::max(0.05f, cand.tEnd - cand.tStart),
                                       0.0f, 1.0f);
        const float nx = -cand.dirZ;
        const float nz = cand.dirX;

        // --- Terrain-gradient meander bias ---
        // Sample terrain left/right of the axis. Push river toward the lower side
        // so it naturally follows valleys instead of cutting across ridges.
        const float probeD = 16.0f;
        const int probeXL = static_cast<int>(std::lround(static_cast<float>(worldX) + nx * (-probeD)));
        const int probeZL = static_cast<int>(std::lround(static_cast<float>(worldZ) + nz * (-probeD)));
        const int probeXR = static_cast<int>(std::lround(static_cast<float>(worldX) + nx * probeD));
        const int probeZR = static_cast<int>(std::lround(static_cast<float>(worldZ) + nz * probeD));
        const TerrainSample tsL = TerrainSampler::sample(probeXL, probeZL);
        const TerrainSample tsR = TerrainSampler::sample(probeXR, probeZR);
        const int hL = ContinentTerrain::sampleHeightAt(probeXL, probeZL, tsL);
        const int hR = ContinentTerrain::sampleHeightAt(probeXR, probeZR, tsR);
        // Right higher → push left (negative bias), left higher → push right.
        const float gradientBias = std::clamp(
            static_cast<float>(hR - hL) / 28.0f, -1.0f, 1.0f) * -20.0f;

        // Multi-octave meander: big bends + small wiggles.
        const float env = std::sin(dropT * 3.14159265f);
        const float coarseMeander = Noise::smooth(
            static_cast<float>(worldX) * 0.016f,
            static_cast<float>(worldZ) * 0.016f,
            static_cast<int>(cand.pairSeed));
        const float fineMeander = Noise::smooth(
            static_cast<float>(worldX) * 0.052f,
            static_cast<float>(worldZ) * 0.052f,
            static_cast<int>(cand.pairSeed + 7u));
        const float offset = ((coarseMeander - 0.5f) * 20.0f +
                              (fineMeander   - 0.5f) *  7.0f) * env + gradientBias;

        const float cx = hi.centerX + cand.vx * proj + nx * offset;
        const float cz = hi.centerZ + cand.vz * proj + nz * offset;
        const float ddx = static_cast<float>(worldX) - cx;
        const float ddz = static_cast<float>(worldZ) - cz;
        const float dist = std::sqrt(ddx * ddx + ddz * ddz);
        if (dist > kStreamHalfW + kBankW)
            continue;

        TerrainSample localTerrain{};
        const TerrainSample &ts = terrain ? *terrain : localTerrain;
        if (!terrain)
            localTerrain = TerrainSampler::sample(worldX, worldZ);

        int rawH = rawHeight;
        if (rawH <= 0)
            rawH = ContinentTerrain::sampleHeightAt(worldX, worldZ, ts);
        if (rawH <= 0)
            continue;

        const float dropSpan = static_cast<float>(hi.waterY - lo.waterY);
        const float rawWaterY = static_cast<float>(hi.waterY) - dropSpan * smoothstep01(dropT);
        const int streamWaterY = std::clamp(
            static_cast<int>(std::lround(rawWaterY)),
            lo.waterY, hi.waterY);

        // Per-column terrain guard: if terrain is too high above streamWaterY
        // even here (after the axis is feasible), this specific column is a local
        // ridge bump — carve it only within the waterfall threshold, otherwise skip.
        if (rawH > streamWaterY + kFeasibilityMargin + kWaterfallThresh)
            continue;

        const float rawP = std::clamp(
            (ts.plateau - Setting::plateauThreshold) / (1.0f - Setting::plateauThreshold),
            0.0f, 1.0f);
        const float pDepth = rawP * rawP * (3.0f - 2.0f * rawP);
        const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
        const BiomeBlend blend = BiomeManager::getBlend(ts, climate, pDepth);
        const bool mountain = (BiomeManager::blendFamily(blend) == BiomeFamily::Mountain);

        if (dist <= kStreamHalfW)
        {
            const int depth = (dist < kStreamHalfW * 0.55f) ? 2 : 1;

            // Waterfall: terrain is a local cliff above streamWaterY.
            // We carve the bed and push waterTop to rawH so the column face
            // shows water all the way up the cliff face.
            const bool isWaterfall = (rawH - streamWaterY) >= kWaterfallThresh;

            out.active         = true;
            out.rawHeight      = rawH;
            out.mountainFamily = mountain;
            out.mask           = 0.5f;
            out.groundTop      = std::max(1, streamWaterY - depth);
            out.waterTop       = isWaterfall ? rawH : streamWaterY;
            return true;
        }
        else
        {
            // Bank zone: smoothly grade terrain back to natural height.
            const float bankT = smoothstep01((dist - kStreamHalfW) / kBankW);
            int targetBank = static_cast<int>(std::lround(
                static_cast<float>(streamWaterY + 1) * (1.0f - bankT) +
                static_cast<float>(rawH) * bankT));

            // Boulder clusters on the outer bank.
            if (bankT > 0.30f)
            {
                const float cluster = riverRockClusterValue(worldX, worldZ, cand.pairSeed);
                if (cluster > kBoulderThresh)
                {
                    const float bumpT = (cluster - kBoulderThresh) / (1.0f - kBoulderThresh);
                    const int rockLift = 1 + static_cast<int>(std::floor(bumpT * 2.5f));
                    targetBank = std::min(Setting::worldHeight - 2,
                                         std::max(targetBank, streamWaterY + 1) + rockLift);
                }
            }

            out.active         = true;
            out.rawHeight      = rawH;
            out.waterTop       = -1;
            out.groundTop      = std::clamp(targetBank, 1, Setting::worldHeight - 2);
            out.mask           = 0.1f * (1.0f - bankT);
            out.mountainFamily = mountain;
            return true;
        }
    }
    return false;
}
} // namespace

bool ContinentLakes::isActiveAt(int worldX, int worldZ)
{
    return sampleColumn(worldX, worldZ).active;
}

int ContinentLakes::applyTerrainHeight(int rawHeight,
                                       const ContinentLakeColumnSample &sample)
{
    if (!sample.active)
        return rawHeight;
    return sample.highestSolidTop();
}

ContinentLakeColumnSample ContinentLakes::sampleColumn(int worldX, int worldZ,
                                                       const TerrainSample *terrain,
                                                       int rawHeight,
                                                       bool overlaysKnownClear)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local ContinentLakeColumnSample cached{};
    if (worldX == cachedX && worldZ == cachedZ && seedBase == cachedSeed)
        return cached;

    cachedX = worldX;
    cachedZ = worldZ;
    cachedSeed = seedBase;

    ContinentLakeColumnSample out{};

    // 1. Check Mega Inland Sea-Lake first (huge sea-like lakes in big hollows).
    const float seaCellSize = Setting::continentSeaLakeCellSize;
    const int seaCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / seaCellSize));
    const int seaCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / seaCellSize));
    const ContinentalLakeLayout &seaLayout = getMegaLakeLayout(seaCellX, seaCellZ, seedBase);

    const float cellSize = Setting::continentLakeCellSize;
    const int cellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int cellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));

    ContinentLakeColumnSample lakeOut{};
    bool inLake = tryEvalLakeLayout(seaLayout, worldX, worldZ, terrain, rawHeight,
                                    overlaysKnownClear, lakeOut);
    if (!inLake)
    {
        const ContinentalLakeLayout &layout = getLayout(cellX, cellZ, seedBase);
        bool overlapSea = false;
        if (seaLayout.spawned && layout.spawned)
        {
            const float dx = layout.centerX - seaLayout.centerX;
            const float dz = layout.centerZ - seaLayout.centerZ;
            const float minSep = seaLayout.radius * std::max(seaLayout.stretchX, seaLayout.stretchZ) +
                                 layout.radius * std::max(layout.stretchX, layout.stretchZ) * 0.6f;
            overlapSea = (dx * dx + dz * dz < minSep * minSep);
        }
        if (!overlapSea)
            inLake = tryEvalLakeLayout(layout, worldX, worldZ, terrain, rawHeight,
                                       overlaysKnownClear, lakeOut);
    }

    // If the column is strictly underwater inside a lake, keep the lake water.
    if (inLake && lakeOut.waterTop > lakeOut.groundTop)
    {
        cached = lakeOut;
        return cached;
    }

    // Let connecting streams / waterfalls punch cleanly through the dry shoreline
    // lip of BOTH lakes so water connects continuously from end to end!
    ContinentLakeColumnSample streamOut{};
    if (tryEvalConnectingStream(worldX, worldZ, seaLayout, cellX, cellZ,
                                seaCellX, seaCellZ, seedBase, terrain, rawHeight,
                                overlaysKnownClear, streamOut))
    {
        if (streamOut.waterTop > streamOut.groundTop || !inLake)
        {
            cached = streamOut;
            return cached;
        }
    }

    if (inLake)
        out = lakeOut;

    cached = out;
    return cached;
}

BlockType ContinentLakes::sampleTopBlock(int worldX, int worldZ,
                                         const ContinentLakeColumnSample &sample)
{
    if (!sample.active)
        return BlockType::Stone;

    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const float roll = hashFloat(worldX, worldZ, seed + 9601u);
    const bool inWater = sample.waterTop > sample.groundTop;
    const int depth = inWater ? (sample.waterTop - sample.groundTop) : 0;

    if (inWater)
    {
        if (depth >= 4)
        {
            if (roll < 0.58f) return BlockType::Clay;
            if (roll < 0.74f) return BlockType::MossyStone;
            return BlockType::Sand;
        }
        if (roll < 0.22f) return BlockType::Clay;
        if (roll < 0.38f) return BlockType::MossyStone;
        if (roll < 0.50f && sample.mountainFamily) return BlockType::Granite;
        return BlockType::Sand;
    }

    // Dry shore / carved rim: natural boulder clusters, sandy beach near the
    // waterline, and grassier slopes further up the bank.
    const int aboveWater = (sample.waterTop > 0)
        ? (sample.groundTop - sample.waterTop) : 99;
    if (sample.mask < 0.25f && shoreRockClusterValue(worldX, worldZ, seed) > 0.66f)
    {
        if (roll < 0.38f) return BlockType::Granite;
        if (roll < 0.66f) return BlockType::MossyStone;
        if (roll < 0.84f) return sample.mountainFamily ? BlockType::Schist : BlockType::Stone;
        return BlockType::Gneiss;
    }
    if (aboveWater <= 2)
    {
        if (roll < 0.20f) return BlockType::MossyStone;
        if (roll < 0.34f && sample.mountainFamily) return BlockType::Granite;
        return BlockType::Sand;
    }
    if (sample.mountainFamily)
    {
        if (roll < 0.18f) return BlockType::Schist;
        if (roll < 0.30f) return BlockType::Gneiss;
        return BlockType::Grass;
    }
    if (roll < 0.10f) return BlockType::MossyStone;
    if (roll < 0.18f) return BlockType::Clay;
    return BlockType::Grass;
}

BlockType ContinentLakes::sampleSubBlock(int worldX, int worldZ, int y,
                                         const ContinentLakeColumnSample &sample)
{
    if (!sample.active)
        return BlockType::Stone;

    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const int belowTop = sample.groundTop - y;
    const bool inWater = sample.waterTop > sample.groundTop;
    const int depth = inWater ? (sample.waterTop - sample.groundTop) : 0;
    const float roll = hashFloat(worldX, y * 31 + worldZ, seed + 9611u);

    if (inWater || belowTop <= 1)
    {
        if (depth >= 4)
            return roll < 0.68f ? BlockType::Clay : BlockType::Sand;
        if (roll < 0.24f) return BlockType::Clay;
        if (roll < 0.36f) return BlockType::MossyStone;
        return BlockType::Sand;
    }
    if (sample.mountainFamily)
    {
        if (roll < 0.30f) return BlockType::Schist;
        if (roll < 0.55f) return BlockType::Dirt;
        return BlockType::Granite;
    }
    if (roll < 0.55f) return BlockType::Dirt;
    if (roll < 0.68f) return BlockType::Clay;
    return BlockType::Sand;
}

BlockType ContinentLakes::sampleBlockAt(int worldX, int worldZ, int y,
                                        const ContinentLakeColumnSample &sample)
{
    if (!sample.active)
        return BlockType::Air;
    if (y > sample.highestSolidTop())
        return BlockType::Air;
    if (y > sample.groundTop)
        return BlockType::Air;
    if (y == sample.groundTop)
        return sampleTopBlock(worldX, worldZ, sample);
    if (y >= sample.groundTop - 3)
        return sampleSubBlock(worldX, worldZ, y, sample);
    return BlockType::Stone;
}

LiquidType ContinentLakes::sampleLiquidAt(int worldX, int worldZ, int y,
                                          const ContinentLakeColumnSample &sample)
{
    if (!sample.active)
        return LiquidType::None;
    if (y > sample.groundTop && y <= sample.waterTop)
        return LiquidType::Water;
    return LiquidType::None;
}
