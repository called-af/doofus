#include "VolcanicMountain.h"

#include "ContinentTerrain.h"
#include "TerrainSample.h"
#include "TerrainSampler.h"
#include "RockPalette.h"
#include "../noise/Noise.h"
#include "../noise/FBMNoise.h"
#include "../../core/Setting.h"
#include "../biome/BiomeManager.h"
#include "../climate/ClimateSampler.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace
{

constexpr int kMaxVolcanicSpikes = 96;
constexpr int kMaxVolcanicPeaks = 24;

struct VolcanicPeakDef
{
    float offsetX = 0.0f;
    float offsetZ = 0.0f;
    float radius = 1.0f;
    float height = 0.0f;
};

struct VolcanicSpikeDef
{
    float baseX = 0.0f;
    float baseZ = 0.0f;
    float baseY = 0.0f; // first block row above the anchored surface / wall point
    float dirX = 1.0f;
    float dirZ = 0.0f;
    float lean = 0.0f;
    float height = 0.0f;
    float baseRadius = 0.0f;
    float boundRadius = 0.0f;
};

struct VolcanicLayout
{
    int cellX = 0;
    int cellZ = 0;
    uint32_t seed = 0;
    bool spawned = false;
    float centerX = 0.0f;
    float centerZ = 0.0f;
    float outerRadius = 0.0f;
    float holeRadius = 0.0f;
    float stomachRadius = 0.0f;
    float stomachDomeHeight = 0.0f;
    float phaseA = 0.0f;
    float phaseB = 0.0f;
    int peakCount = 0;
    VolcanicPeakDef peaks[kMaxVolcanicPeaks];
    int spikeCount = 0;
    VolcanicSpikeDef spikes[kMaxVolcanicSpikes];
};

inline uint32_t hashVolcanicCoords(int x, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline uint32_t hashVolcanicCoords3D(int x, int y, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(y) * 0x9e3779b1u) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline float hashVolcanicFloat(int x, int z, uint32_t seed)
{
    return static_cast<float>(hashVolcanicCoords(x, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

inline float hashVolcanicFloat3D(int x, int y, int z, uint32_t seed)
{
    return static_cast<float>(hashVolcanicCoords3D(x, y, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

int sampleRawContinentHeight(int worldX, int worldZ);

// Transition band inside the volcanic footprint uses the surrounding biome's
// random top/middle block (and Stone below surface depth) instead of a fixed
// stone/hell-rock mix.
BlockType sampleBiomeTransitionBlock(int worldX, int worldZ, int y)
{
    // The transition band calls this once per Y block of a column. Cache the
    // column's blend, top height, family and rock patch so terrain/climate
    // noise is not re-evaluated hundreds of times for the same (X,Z).
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local BiomeBlend cachedBlend{};
    static thread_local BiomeFamily cachedFamily = BiomeFamily::Plains;
    static thread_local float cachedPatch = 0.5f;
    static thread_local int cachedTop = 0;
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    if (worldX != cachedX || worldZ != cachedZ || seed != cachedSeed)
    {
        cachedX = worldX;
        cachedZ = worldZ;
        cachedSeed = seed;
        const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
        const float raw = (terrain.plateau - Setting::plateauThreshold) /
                          (1.0f - Setting::plateauThreshold);
        const float pRaw = std::clamp(raw, 0.0f, 1.0f);
        const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
        const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
        cachedBlend = BiomeManager::getBlend(terrain, climate, pDepth);
        cachedFamily = BiomeManager::blendFamily(cachedBlend);
        cachedPatch = RockPalette::bodyPatch(worldX, worldZ);

        // Match the normal biome surface pattern: top block at surface,
        // middle block for 3 blocks below, and Stone deeper underground.
        cachedTop = 0;
        const int rawTop = sampleRawContinentHeight(worldX, worldZ);
        if (rawTop > 0)
        {
            const VolcanicColumnSample volc = VolcanicMountain::sampleColumn(worldX, worldZ);
            cachedTop = VolcanicMountain::applyTerrainHeight(rawTop, volc);
        }
    }

    const int top = cachedTop;
    if (y >= top)
        return BiomeManager::blendedTopBlock(cachedBlend, worldX, worldZ);
    if (y >= top - 3)
        return BiomeManager::blendedMiddleBlock(cachedBlend, worldX, worldZ);
    // Batuan gradasi kasar mengikuti family biome sekitar gunung vulkanik.
    if (cachedFamily == BiomeFamily::Mountain)
        return RockPalette::mountainBodyBlock(worldX, worldZ, y, top, cachedPatch);
    if (cachedFamily == BiomeFamily::Desert)
        return RockPalette::desertBodyBlock(worldX, worldZ, y, top, cachedPatch);
    return RockPalette::plainsBodyBlock(worldX, worldZ, y, top, cachedPatch);
}

// Transition-band block-mix roll depends only on the world column, not on Y.
template <uint32_t Salt>
float transitionRollCached(int worldX, int worldZ)
{
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local float cachedRoll = 0.0f;
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    if (worldX == cachedX && worldZ == cachedZ && seed == cachedSeed)
        return cachedRoll;
    const float white = hashVolcanicFloat(worldX, worldZ, seed + Salt);
    const float cluster = (FBMNoise::generate(
        static_cast<float>(worldX) * Setting::biomeBlendNoiseScale,
        static_cast<float>(worldZ) * Setting::biomeBlendNoiseScale,
        2, 0.5f, 1.0f, static_cast<int>(seed + Salt + 1u)) + 1.0f) * 0.5f;
    cachedX = worldX;
    cachedZ = worldZ;
    cachedSeed = seed;
    cachedRoll = std::clamp(white * 0.72f + cluster * 0.28f, 0.0f, 0.9999f);
    return cachedRoll;
}

BlockType sampleHellRockBlock(int worldX, int worldZ, int y, uint32_t seed)
{
    const float patch = Noise::smooth(
        static_cast<float>(worldX) * 0.055f + static_cast<float>(y) * 0.020f + 17.0f,
        static_cast<float>(worldZ) * 0.055f - static_cast<float>(y) * 0.018f - 31.0f,
        static_cast<int>(seed + 9611u));
    const float detail = hashVolcanicFloat3D(worldX, y, worldZ, seed + 9612u);
    const float value = std::clamp(patch * 0.39f + 0.5f + detail * 0.22f, 0.0f, 1.0f);

    if (value < 0.12f)
        return BlockType::Obsidian;
    if (value < 0.30f)
        return BlockType::Cinder;
    if (value < 0.46f)
        return BlockType::Scoria;
    if (value < 0.62f)
        return BlockType::Ash;
    if (value < 0.74f)
        return BlockType::SulfurStone;
    if (value < 0.84f)
        return BlockType::SmolderRock;
    return BlockType::Basalt;
}

inline float smoothstep01(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Lobed, slightly warped hole footprint shared by carving and spike anchoring.
float holeRadiusAt(float worldX, float worldZ, const VolcanicLayout &layout)
{
    const float dx = worldX - layout.centerX;
    const float dz = worldZ - layout.centerZ;
    const float angle = std::atan2(dz, dx);
    const uint32_t seed = layout.seed;
    const float noise = Noise::smooth(
        (worldX + 137.0f) * 0.055f,
        (worldZ - 83.0f) * 0.055f,
        static_cast<int>(seed + 9601u));
    const float lobes =
        0.10f * std::sin(angle * 3.0f + layout.phaseA) +
        0.06f * std::sin(angle * 5.0f + layout.phaseB);
    const float scale = std::clamp(0.88f + 0.18f * noise + lobes, 0.68f, 1.18f);
    return layout.holeRadius * scale;
}

float stomachRadiusAt(float worldX, float worldZ, const VolcanicLayout &layout)
{
    const float dx = worldX - layout.centerX;
    const float dz = worldZ - layout.centerZ;
    const float angle = std::atan2(dz, dx);
    const uint32_t seed = layout.seed;
    const float noise = Noise::smooth(
        (worldX - 211.0f) * 0.032f,
        (worldZ + 149.0f) * 0.032f,
        static_cast<int>(seed + 9625u));
    const float lobes =
        0.12f * std::sin(angle * 3.0f + layout.phaseB) +
        0.07f * std::sin(angle * 5.0f + layout.phaseA);
    const float scale = std::clamp(0.92f + 0.18f * noise + lobes, 0.72f, 1.24f);
    return layout.stomachRadius * scale;
}

void sampleStomachMetrics(const VolcanicLayout &layout, int worldX, int worldZ,
                          bool &outHasStomach, int &outFloorY, int &outCeilingY)
{
    outHasStomach = false;
    outFloorY = 0;
    outCeilingY = 0;

    const float fx = static_cast<float>(worldX);
    const float fz = static_cast<float>(worldZ);
    const float dx = fx - layout.centerX;
    const float dz = fz - layout.centerZ;
    const float dist = std::sqrt(dx * dx + dz * dz);

    const float stomachR = stomachRadiusAt(fx, fz, layout);
    if (dist >= stomachR)
        return;

    const float holeR = holeRadiusAt(fx, fz, layout);
    const float t = std::clamp((dist - holeR) / std::max(1.0f, stomachR - holeR), 0.0f, 1.0f);
    const float domeCurve = std::sqrt(std::max(0.0f, 1.0f - t * t));

    // Hanging stalactite-like ceiling roughness inside the stomach dome.
    const float stalactiteNoise = 0.5f + 0.5f * Noise::smooth(
        fx * 0.095f, fz * 0.095f, static_cast<int>(layout.seed + 9630u));
    const float stalactiteDetail = hashVolcanicFloat(worldX, worldZ, layout.seed + 9631u);
    const int stalactiteDrop = (stalactiteNoise > 0.58f)
        ? static_cast<int>(std::lround((stalactiteNoise - 0.58f) * 28.0f + stalactiteDetail * 4.0f))
        : static_cast<int>(std::lround(stalactiteNoise * 4.0f));

    // Slight rocky shore rise near the outer cavern wall.
    const float shoreT = std::clamp((t - 0.78f) / 0.22f, 0.0f, 1.0f);
    const int shoreRise = static_cast<int>(std::lround(shoreT * shoreT * 5.0f));

    const int floorY = Setting::volcanicStomachFloorY + shoreRise;
    const int ceilingY = Setting::volcanicStomachFloorY +
        static_cast<int>(std::lround(layout.stomachDomeHeight * domeCurve)) - stalactiteDrop;

    if (ceilingY <= floorY + 4 && dist >= holeR)
        return;

    outHasStomach = true;
    outFloorY = floorY;
    outCeilingY = std::max(floorY + 5, ceilingY);
}

int sampleRawContinentHeight(int worldX, int worldZ)
{
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    return ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
}

// Small continent columns near hell floor are not raised; this also guarantees
// the body slab under an added mountain peak exists for every column.
int applyHeightOffset(int rawHeight, float heightOffset)
{
    if (rawHeight <= 40 || heightOffset <= 0.0f)
        return rawHeight;
    const int raised = rawHeight + static_cast<int>(std::lround(heightOffset));
    return std::clamp(raised, 1, Setting::worldHeight - 4);
}

// Union of several mountain cones: max (not sum) so overlapping peaks merge
// into a connected massif with multiple summits and a dominant central peak.
float peakUnionOffset(const VolcanicLayout &layout, float dx, float dz)
{
    float best = 0.0f;
    for (int i = 0; i < layout.peakCount; ++i)
    {
        const VolcanicPeakDef &peak = layout.peaks[i];
        const float qx = dx - peak.offsetX;
        const float qz = dz - peak.offsetZ;
        const float dist = std::sqrt(qx * qx + qz * qz);
        const float t = 1.0f - dist / peak.radius;
        if (t <= 0.0f)
            continue;
        const float shaped = smoothstep01(t);
        const float value = peak.height * std::pow(shaped, 1.25f);
        if (value > best)
            best = value;
    }
    return best;
}

// Shared column mask + terrain height offset evaluation.
void computeColumnMetrics(const VolcanicLayout &layout, int worldX, int worldZ,
                          float &outMask, float &outHeightOffset)
{
    const float rawDx = static_cast<float>(worldX) - layout.centerX;
    const float rawDz = static_cast<float>(worldZ) - layout.centerZ;

    const float warpX = Noise::smooth(
        (worldX + 173.0f) * 0.008f, (worldZ - 91.0f) * 0.008f,
        static_cast<int>(layout.seed + 9602u));
    const float warpZ = Noise::smooth(
        (worldX - 311.0f) * 0.008f, (worldZ + 77.0f) * 0.008f,
        static_cast<int>(layout.seed + 9603u));
    const float shape = 0.5f + 0.5f * Noise::smooth(
        (worldX + 59.0f) * 0.011f, (worldZ - 211.0f) * 0.011f,
        static_cast<int>(layout.seed + 9604u));
    const float effOuter = layout.outerRadius * (0.86f + 0.22f * shape);

    const float dx = rawDx + warpX * Setting::volcanicMountainWarpStrength;
    const float dz = rawDz + warpZ * Setting::volcanicMountainWarpStrength;
    const float dist = std::sqrt(dx * dx + dz * dz);

    outMask = 0.0f;
    outHeightOffset = 0.0f;
    if (dist >= effOuter)
        return;

    const float coreEdge = effOuter * Setting::volcanicMountainCoreFraction;
    if (dist <= coreEdge)
        outMask = 1.0f;
    else
        outMask = smoothstep01((effOuter - dist) /
                               std::max(1.0f, effOuter - coreEdge));

    const float unionOffset = peakUnionOffset(layout, rawDx, rawDz);
    const float envelope = smoothstep01(
        (effOuter - dist) / std::max(1.0f, effOuter * 0.22f));
    float rugged = 1.0f;
    if (unionOffset > 1.0f)
    {
        const float ridge = 1.0f - std::fabs(Noise::smooth(
            (worldX + 43.0f) * 0.022f, (worldZ - 127.0f) * 0.022f,
            static_cast<int>(layout.seed + 9605u)));
        const float detail = Noise::smooth(
            (worldX - 89.0f) * 0.055f, (worldZ + 193.0f) * 0.055f,
            static_cast<int>(layout.seed + 9606u));
        rugged = 0.84f + 0.28f * ridge + 0.08f * detail;
    }
    outHeightOffset = unionOffset * envelope * rugged;
}

// Intersect a vertical voxel column with a slanted, tapering rock spike.
// The cone base sits at baseY and its axis leans along (dirX, dirZ) toward
// the volcanic mountain mouth.
bool sampleVolcanicSpikeColumn(const VolcanicSpikeDef &spike,
                               float worldX, float worldZ,
                               int &outTopY, int &outBottomY)
{
    const float qx = worldX - spike.baseX;
    const float qz = worldZ - spike.baseZ;
    const float d2 = qx * qx + qz * qz;
    if (d2 > spike.boundRadius * spike.boundRadius)
        return false;

    const float H = spike.height;
    const float R = spike.baseRadius;
    const float lam = spike.lean;
    if (H <= 0.5f || R <= 0.05f)
        return false;

    const float s = qx * spike.dirX + qz * spike.dirZ;
    const float w2 = std::max(0.0f, d2 - s * s);
    const float k = R / H;

    // sqrt((s - lam*t)^2 + w^2) <= R - k*t, t in [0, H].
    const float A = lam * lam - k * k;
    const float B = 2.0f * (R * k - s * lam);
    const float C = s * s + w2 - R * R;

    float tMin = 0.0f;
    float tMax = 0.0f;
    bool any = false;
    auto addInterval = [&](float lo, float hi)
    {
        lo = std::max(lo, 0.0f);
        hi = std::min(hi, H);
        if (lo > hi + 1.0e-4f)
            return;
        if (!any)
        {
            tMin = lo;
            tMax = hi;
            any = true;
        }
        else
        {
            tMin = std::min(tMin, lo);
            tMax = std::max(tMax, hi);
        }
    };

    if (std::fabs(A) < 1.0e-6f)
    {
        if (std::fabs(B) < 1.0e-6f)
        {
            if (C <= 1.0e-4f)
                addInterval(0.0f, H);
        }
        else
        {
            const float root = -C / B;
            if (B > 0.0f)
                addInterval(-1.0e9f, root);
            else
                addInterval(root, 1.0e9f);
        }
    }
    else
    {
        float disc = B * B - 4.0f * A * C;
        if (disc >= -1.0e-5f)
        {
            disc = std::max(0.0f, disc);
            const float rootDisc = std::sqrt(disc);
            float r1 = (-B - rootDisc) / (2.0f * A);
            float r2 = (-B + rootDisc) / (2.0f * A);
            if (r1 > r2)
                std::swap(r1, r2);
            if (A > 0.0f)
                addInterval(r1, r2);
            else
            {
                addInterval(-1.0e9f, r1);
                addInterval(r2, 1.0e9f);
            }
        }
    }

    if (!any)
        return false;

    const int bottomY = static_cast<int>(std::floor(spike.baseY + tMin));
    const int topY = static_cast<int>(std::floor(spike.baseY + tMax));
    if (topY < bottomY || topY <= 0)
        return false;

    outTopY = topY;
    outBottomY = bottomY;
    return true;
}

VolcanicLayout buildLayout(int cellX, int cellZ, uint32_t seedBase)
{
    VolcanicLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashVolcanicFloat(cellX, cellZ, seedBase + salt);
    };

    // Roughly half of the map cells are allowed to host a volcanic mountain.
    // Only cells that actually contain a sufficiently tall peak spawn one.
    if (cellRand(8101u) >= Setting::volcanicMountainSpawnChance)
        return layout;

    const float cellSize = Setting::volcanicMountainCellSize;
    const float baseX = (static_cast<float>(cellX) + 0.5f) * cellSize;
    const float baseZ = (static_cast<float>(cellZ) + 0.5f) * cellSize;

    auto rawHeightAt = [](int wx, int wz)
    {
        return sampleRawContinentHeight(wx, wz);
    };

    int bestH = 0;
    int bestX = static_cast<int>(std::floor(baseX));
    int bestZ = static_cast<int>(std::floor(baseZ));

    // Search a deterministic 5x5 grid inside the cell for the tallest point.
    constexpr int kGrid = 2;
    const float gridStep = cellSize * 0.16f;
    for (int gx = -kGrid; gx <= kGrid; ++gx)
    {
        for (int gz = -kGrid; gz <= kGrid; ++gz)
        {
            const int wx = static_cast<int>(std::floor(baseX + gx * gridStep));
            const int wz = static_cast<int>(std::floor(baseZ + gz * gridStep));
            const int h = rawHeightAt(wx, wz);
            if (h > bestH)
            {
                bestH = h;
                bestX = wx;
                bestZ = wz;
            }
        }
    }

    // Refine onto the local summit so the hole is centred on the peak.
    int step = static_cast<int>(cellSize * 0.075f);
    for (int iteration = 0; iteration < 3 && step > 2; ++iteration)
    {
        int localBestH = bestH;
        int localBestX = bestX;
        int localBestZ = bestZ;
        for (int dz = -1; dz <= 1; ++dz)
        {
            for (int dx = -1; dx <= 1; ++dx)
            {
                if (dx == 0 && dz == 0)
                    continue;
                const int wx = bestX + dx * step;
                const int wz = bestZ + dz * step;
                const int h = rawHeightAt(wx, wz);
                if (h > localBestH)
                {
                    localBestH = h;
                    localBestX = wx;
                    localBestZ = wz;
                }
            }
        }
        if (localBestH > bestH)
        {
            bestH = localBestH;
            bestX = localBestX;
            bestZ = localBestZ;
        }
        else
        {
            step /= 2;
        }
    }

    if (bestH < static_cast<int>(Setting::volcanicMountainMinHeight))
        return layout;

    layout.spawned = true;
    layout.centerX = static_cast<float>(bestX);
    layout.centerZ = static_cast<float>(bestZ);
    layout.outerRadius = Setting::volcanicMountainMinRadius +
        (Setting::volcanicMountainMaxRadius - Setting::volcanicMountainMinRadius) *
            cellRand(8102u);
    layout.holeRadius = Setting::volcanicMountainMinHoleRadius +
        (Setting::volcanicMountainMaxHoleRadius - Setting::volcanicMountainMinHoleRadius) *
            cellRand(8103u);
    layout.stomachRadius = layout.holeRadius * (Setting::volcanicStomachMinRadiusFactor +
        (Setting::volcanicStomachMaxRadiusFactor - Setting::volcanicStomachMinRadiusFactor) *
            cellRand(8160u));
    layout.stomachDomeHeight = Setting::volcanicStomachMinDomeHeight +
        (Setting::volcanicStomachMaxDomeHeight - Setting::volcanicStomachMinDomeHeight) *
            cellRand(8161u);
    layout.phaseA = cellRand(8104u) * 6.28318530718f;
    layout.phaseB = cellRand(8105u) * 6.28318530718f;

    // Union of several mountains: one dominant central peak plus satellite
    // peaks around it, merged by max into a single multi-summit massif.
    layout.peakCount = 0;
    layout.peaks[layout.peakCount++] = {
        0.0f, 0.0f,
        layout.outerRadius * Setting::volcanicMountainCentralPeakRadiusFactor,
        Setting::volcanicMountainCentralPeakHeight
    };
    const int totalPeaks = std::clamp(
        Setting::volcanicMountainPeakCount, 1, kMaxVolcanicPeaks);
    const int satelliteCount = totalPeaks - 1;
    const float satelliteAngleBase = cellRand(8107u) * 6.28318530718f;
    for (int k = 0; k < satelliteCount; ++k)
    {
        auto peakRand = [&](uint32_t salt)
        {
            return hashVolcanicFloat(cellX * 23 - k * 41, cellZ * 19 + k * 53,
                                     seedBase + salt);
        };
        const float angle = satelliteAngleBase +
            (static_cast<float>(k) + 0.15f + 0.70f * peakRand(8120u)) *
                (6.28318530718f / static_cast<float>(std::max(1, satelliteCount)));
        const float offset = layout.outerRadius *
            (Setting::volcanicMountainSatelliteMinOffsetFactor +
             (Setting::volcanicMountainSatelliteMaxOffsetFactor -
              Setting::volcanicMountainSatelliteMinOffsetFactor) * peakRand(8121u));
        const float radius = layout.outerRadius *
            (Setting::volcanicMountainSatelliteMinRadiusFactor +
             (Setting::volcanicMountainSatelliteMaxRadiusFactor -
              Setting::volcanicMountainSatelliteMinRadiusFactor) * peakRand(8122u));
        const float height = Setting::volcanicMountainSatelliteMinHeight +
            (Setting::volcanicMountainSatelliteMaxHeight -
             Setting::volcanicMountainSatelliteMinHeight) * peakRand(8123u);

        layout.peaks[layout.peakCount++] = {
            std::cos(angle) * offset,
            std::sin(angle) * offset,
            radius,
            height
        };
    }

    // Randomized surrounding hills around the volcanic massif (random count & placement).
    {
        const int minHills = Setting::volcanicMountainMinHills;
        const int maxHills = Setting::volcanicMountainMaxHills;
        const int hillCount = minHills + static_cast<int>(
            std::floor(cellRand(8150u) * static_cast<float>(maxHills - minHills + 1)));

        for (int h = 0; h < hillCount && layout.peakCount < kMaxVolcanicPeaks; ++h)
        {
            auto hillRand = [&](uint32_t salt)
            {
                return hashVolcanicFloat(cellX * 37 + h * 61, cellZ * 29 - h * 43,
                                         seedBase + salt);
            };

            bool placedHill = false;
            for (int attempt = 0; attempt < 6 && !placedHill; ++attempt)
            {
                const float angle = hashVolcanicFloat(
                    cellX * 37 + h * 61 + attempt * 13,
                    cellZ * 29 - h * 43 + attempt * 7,
                    seedBase + 8151u) * 6.28318530718f;
                const float offsetFrac = Setting::volcanicMountainHillMinOffsetFactor +
                    (Setting::volcanicMountainHillMaxOffsetFactor -
                     Setting::volcanicMountainHillMinOffsetFactor) *
                    hashVolcanicFloat(cellX * 41 + h * 53 + attempt * 11,
                                      cellZ * 31 - h * 47 - attempt * 9,
                                      seedBase + 8152u);
                const float offset = layout.outerRadius * offsetFrac;
                const float hx = std::cos(angle) * offset;
                const float hz = std::sin(angle) * offset;

                const float radius = layout.outerRadius *
                    (Setting::volcanicMountainHillMinRadiusFactor +
                     (Setting::volcanicMountainHillMaxRadiusFactor -
                      Setting::volcanicMountainHillMinRadiusFactor) * hillRand(8153u));
                const float height = Setting::volcanicMountainHillMinHeight +
                    (Setting::volcanicMountainHillMaxHeight -
                     Setting::volcanicMountainHillMinHeight) * hillRand(8154u);

                // Keep hills somewhat separated so they form distinct ridges/hills.
                bool tooClose = false;
                const float minSep = radius * 0.75f;
                for (int p = 1; p < layout.peakCount; ++p)
                {
                    const float dx = hx - layout.peaks[p].offsetX;
                    const float dz = hz - layout.peaks[p].offsetZ;
                    if (dx * dx + dz * dz < minSep * minSep)
                    {
                        tooClose = true;
                        break;
                    }
                }
                if (tooClose)
                    continue;

                layout.peaks[layout.peakCount++] = { hx, hz, radius, height };
                placedHill = true;
            }
        }
    }

    auto addSpike = [&](float bx, float bz, float baseY,
                        float targetX, float targetZ,
                        float lean, float height, float baseRadius,
                        float angleJitter = 0.0f) -> bool
    {
        if (layout.spikeCount >= kMaxVolcanicSpikes)
            return false;
        const float dx = targetX - bx;
        const float dz = targetZ - bz;
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len < 0.001f)
            return false;

        const float baseAngle = std::atan2(dz, dx) + angleJitter;
        VolcanicSpikeDef &spike = layout.spikes[layout.spikeCount++];
        spike.baseX = bx;
        spike.baseZ = bz;
        spike.baseY = baseY;
        spike.dirX = std::cos(baseAngle);
        spike.dirZ = std::sin(baseAngle);
        spike.lean = lean;
        spike.height = height;
        spike.baseRadius = baseRadius;
        spike.boundRadius = std::max(baseRadius, lean * height) + 1.0f;
        return true;
    };

    auto isTooCloseToExistingSpike = [&](float bx, float bz, float minDist) -> bool
    {
        const float minD2 = minDist * minDist;
        for (int i = 0; i < layout.spikeCount; ++i)
        {
            const float dx = bx - layout.spikes[i].baseX;
            const float dz = bz - layout.spikes[i].baseZ;
            if (dx * dx + dz * dz < minD2)
                return true;
        }
        return false;
    };

    auto computeSupportedBaseY = [&](float bx, float bz, float baseRadius,
                                     int centerSurfaceTop, int &outBaseY) -> bool
    {
        int minSurfaceY = centerSurfaceTop;
        for (int s = 0; s < 8; ++s)
        {
            const float a = static_cast<float>(s) * 0.78539816339f; // pi / 4
            const float sx = bx + std::cos(a) * baseRadius * 0.90f;
            const float sz = bz + std::sin(a) * baseRadius * 0.90f;
            const float holeR = holeRadiusAt(sx, sz, layout);
            const float dx = sx - layout.centerX;
            const float dz = sz - layout.centerZ;
            if (dx * dx + dz * dz < holeR * holeR)
                return false;

            const int ax = static_cast<int>(std::floor(sx));
            const int az = static_cast<int>(std::floor(sz));
            const int rawTop = rawHeightAt(ax, az);
            if (rawTop <= 40)
                return false;

            float mask = 0.0f;
            float offset = 0.0f;
            computeColumnMetrics(layout, ax, az, mask, offset);
            const int surf = applyHeightOffset(rawTop, offset);
            if (surf < minSurfaceY)
                minSurfaceY = surf;
        }
        if (centerSurfaceTop - minSurfaceY > 22)
            return false;
        outBaseY = std::max(42, minSurfaceY - 2);
        return true;
    };

    const float twoPi = 6.28318530718f;

    // ── Scattered inner/slope spikes (random angles & radii, no ring) ─────
    {
        const int spikeCount = std::clamp(
            Setting::volcanicMountainSpikeCount, 0, kMaxVolcanicSpikes);

        for (int k = 0; k < spikeCount && layout.spikeCount < kMaxVolcanicSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashVolcanicFloat(cellX * 17 + k * 31,
                                         cellZ * 13 - k * 47,
                                         seedBase + salt);
            };

            const float heightMix = std::pow(
                std::clamp(spikeRand(8111u), 0.0f, 1.0f),
                Setting::volcanicMountainSpikeHeightBias);
            const float height = Setting::volcanicMountainSpikeMinHeight +
                (Setting::volcanicMountainSpikeMaxHeight -
                 Setting::volcanicMountainSpikeMinHeight) * heightMix;
            const float baseRadius = Setting::volcanicMountainSpikeMinBaseRadius +
                (Setting::volcanicMountainSpikeMaxBaseRadius -
                 Setting::volcanicMountainSpikeMinBaseRadius) * spikeRand(8112u);
            const float lean = Setting::volcanicMountainSpikeMinLean +
                (Setting::volcanicMountainSpikeMaxLean -
                 Setting::volcanicMountainSpikeMinLean) * spikeRand(8113u);

            bool placed = false;
            for (int attempt = 0; attempt < 10 && !placed; ++attempt)
            {
                const float angle = hashVolcanicFloat(
                    cellX * 17 + k * 31 + attempt * 7,
                    cellZ * 13 - k * 47 - attempt * 11,
                    seedBase + 8110u) * twoPi;
                const float radialMix = hashVolcanicFloat(
                    cellX * 23 + k * 37 + attempt * 13,
                    cellZ * 19 - k * 41 + attempt * 5,
                    seedBase + 8114u);

                const float minR = layout.holeRadius + baseRadius + 4.0f;
                const float maxR = std::max(minR + 10.0f, layout.outerRadius * 0.62f);
                const float anchorDist = minR + (maxR - minR) * std::pow(radialMix, 0.75f);

                const float bx = layout.centerX + std::cos(angle) * anchorDist;
                const float bz = layout.centerZ + std::sin(angle) * anchorDist;
                const float holeR = holeRadiusAt(bx, bz, layout);
                if (anchorDist < holeR + baseRadius + 2.0f)
                    continue;
                if (isTooCloseToExistingSpike(bx, bz, baseRadius * 1.6f))
                    continue;

                const int ax = static_cast<int>(std::floor(bx));
                const int az = static_cast<int>(std::floor(bz));
                const int rawTop = rawHeightAt(ax, az);
                if (rawTop <= 40)
                    continue;
                float mask = 0.0f;
                float offset = 0.0f;
                computeColumnMetrics(layout, ax, az, mask, offset);
                if (mask <= 0.0f)
                    continue;

                const int surfaceTop = applyHeightOffset(rawTop, offset);
                int supportedBaseY = 0;
                if (!computeSupportedBaseY(bx, bz, baseRadius, surfaceTop, supportedBaseY))
                    continue;

                const float sink = static_cast<float>(surfaceTop - supportedBaseY);
                const float jitter = (spikeRand(8115u) - 0.5f) * 0.90f;
                placed = addSpike(bx, bz, static_cast<float>(supportedBaseY),
                                  layout.centerX, layout.centerZ,
                                  lean, height + sink, baseRadius, jitter);
            }
        }
    }

    // ── Mouth spikes inside the crater shaft, rooted on the inner wall ──────
    {
        const int mouthCount = std::clamp(
            Setting::volcanicMountainMouthSpikeCount, 0,
            std::max(0, kMaxVolcanicSpikes - layout.spikeCount));

        for (int k = 0; k < mouthCount && layout.spikeCount < kMaxVolcanicSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashVolcanicFloat(cellX * 29 + k * 37,
                                         cellZ * 31 - k * 43,
                                         seedBase + salt);
            };

            const float heightMix = std::pow(
                std::clamp(spikeRand(8131u), 0.0f, 1.0f),
                Setting::volcanicMountainSpikeHeightBias);
            const float height = Setting::volcanicMountainMouthSpikeMinHeight +
                (Setting::volcanicMountainMouthSpikeMaxHeight -
                 Setting::volcanicMountainMouthSpikeMinHeight) * heightMix;
            const float baseRadius = Setting::volcanicMountainMouthSpikeMinBaseRadius +
                (Setting::volcanicMountainMouthSpikeMaxBaseRadius -
                 Setting::volcanicMountainMouthSpikeMinBaseRadius) * spikeRand(8132u);
            const float lean = Setting::volcanicMountainMouthSpikeMinLean +
                (Setting::volcanicMountainMouthSpikeMaxLean -
                 Setting::volcanicMountainMouthSpikeMinLean) * spikeRand(8133u);

            bool placed = false;
            for (int attempt = 0; attempt < 6 && !placed; ++attempt)
            {
                const float angle = hashVolcanicFloat(
                    cellX * 29 + k * 37 + attempt * 17,
                    cellZ * 31 - k * 43 - attempt * 19,
                    seedBase + 8130u) * twoPi;

                float anchorDist = layout.holeRadius + baseRadius * 0.30f;
                float bx = layout.centerX + std::cos(angle) * anchorDist;
                float bz = layout.centerZ + std::sin(angle) * anchorDist;
                for (int pass = 0; pass < 2; ++pass)
                {
                    const float holeR = holeRadiusAt(bx, bz, layout);
                    anchorDist = holeR + baseRadius * 0.30f + spikeRand(8134u) * 3.0f;
                    bx = layout.centerX + std::cos(angle) * anchorDist;
                    bz = layout.centerZ + std::sin(angle) * anchorDist;
                }
                if (isTooCloseToExistingSpike(bx, bz, baseRadius * 1.4f))
                    continue;

                const int ax = static_cast<int>(std::floor(bx));
                const int az = static_cast<int>(std::floor(bz));
                const int rawTop = rawHeightAt(ax, az);
                if (rawTop <= 0)
                    continue;

                float mask = 0.0f;
                float offset = 0.0f;
                computeColumnMetrics(layout, ax, az, mask, offset);
                const int surfaceTop = applyHeightOffset(rawTop, offset);

                const TerrainSample ts = TerrainSampler::sample(ax, az);
                const float rawP = std::clamp(
                    (ts.plateau - Setting::plateauThreshold) /
                        (1.0f - Setting::plateauThreshold), 0.0f, 1.0f);
                const float pDepth = rawP * rawP * (3.0f - 2.0f * rawP);
                const int floorH = ContinentTerrain::computeBaseHeight(ts);
                const int bodyBottom = std::max(
                    ContinentTerrain::minBodyBottomY(floorH),
                    ContinentTerrain::estimateBodyBottom(rawTop, pDepth, ax, az));

                const float depth = 4.0f +
                    spikeRand(8135u) * Setting::volcanicMountainMouthSpikeMaxDepth;
                int baseY = std::max(bodyBottom + 2,
                                     surfaceTop - static_cast<int>(std::lround(depth)));
                if (baseY >= surfaceTop)
                    baseY = std::max(bodyBottom + 2, surfaceTop - 1);

                const float jitter = (spikeRand(8136u) - 0.5f) * 0.70f;
                placed = addSpike(bx, bz, static_cast<float>(baseY),
                                  layout.centerX, layout.centerZ,
                                  lean, height, baseRadius, jitter);
            }
        }
    }

    // ── Scattered outer volcanic spikes (random across slopes, no ring) ─────
    {
        const int perimeterCount = std::clamp(
            Setting::volcanicMountainPerimeterSpikeCount, 0,
            std::max(0, kMaxVolcanicSpikes - layout.spikeCount));

        for (int k = 0; k < perimeterCount && layout.spikeCount < kMaxVolcanicSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashVolcanicFloat(cellX * 43 - k * 59,
                                         cellZ * 37 + k * 61,
                                         seedBase + salt);
            };

            const float heightMix = std::pow(
                std::clamp(spikeRand(8142u), 0.0f, 1.0f),
                Setting::volcanicMountainSpikeHeightBias);
            const float height = Setting::volcanicMountainPerimeterSpikeMinHeight +
                (Setting::volcanicMountainPerimeterSpikeMaxHeight -
                 Setting::volcanicMountainPerimeterSpikeMinHeight) * heightMix;
            const float baseRadius = Setting::volcanicMountainPerimeterSpikeMinBaseRadius +
                (Setting::volcanicMountainPerimeterSpikeMaxBaseRadius -
                 Setting::volcanicMountainPerimeterSpikeMinBaseRadius) * spikeRand(8143u);
            const float lean = Setting::volcanicMountainPerimeterSpikeMinLean +
                (Setting::volcanicMountainPerimeterSpikeMaxLean -
                 Setting::volcanicMountainPerimeterSpikeMinLean) * spikeRand(8144u);

            bool placed = false;
            for (int attempt = 0; attempt < 10 && !placed; ++attempt)
            {
                const float angle = hashVolcanicFloat(
                    cellX * 43 - k * 59 + attempt * 11,
                    cellZ * 37 + k * 61 + attempt * 13,
                    seedBase + 8140u) * twoPi;
                const float radialMix = hashVolcanicFloat(
                    cellX * 47 - k * 53 + attempt * 7,
                    cellZ * 41 + k * 67 - attempt * 5,
                    seedBase + 8141u);

                const float minR = layout.holeRadius + baseRadius + 10.0f;
                const float maxR = std::max(minR + 12.0f, layout.outerRadius * 0.92f);
                float radial = minR + (maxR - minR) * std::sqrt(radialMix);
                float bx = layout.centerX + std::cos(angle) * radial;
                float bz = layout.centerZ + std::sin(angle) * radial;

                // Pull the anchor inward until it lands on actual volcanic ground.
                float mask = 0.0f;
                float offset = 0.0f;
                bool onBiome = false;
                for (int pass = 0; pass < 4; ++pass)
                {
                    const int ax = static_cast<int>(std::floor(bx));
                    const int az = static_cast<int>(std::floor(bz));
                    computeColumnMetrics(layout, ax, az, mask, offset);
                    if (mask > 0.15f && rawHeightAt(ax, az) > 40)
                    {
                        onBiome = true;
                        break;
                    }
                    radial *= 0.82f;
                    bx = layout.centerX + std::cos(angle) * radial;
                    bz = layout.centerZ + std::sin(angle) * radial;
                }
                if (!onBiome)
                    continue;
                if (isTooCloseToExistingSpike(bx, bz, baseRadius * 1.7f))
                    continue;

                const int ax = static_cast<int>(std::floor(bx));
                const int az = static_cast<int>(std::floor(bz));
                const int rawTop = rawHeightAt(ax, az);
                if (rawTop <= 40)
                    continue;
                const int surfaceTop = applyHeightOffset(rawTop, offset);

                int supportedBaseY = 0;
                if (!computeSupportedBaseY(bx, bz, baseRadius, surfaceTop, supportedBaseY))
                    continue;

                const float sink = static_cast<float>(surfaceTop - supportedBaseY);
                const float jitter = (spikeRand(8145u) - 0.5f) * 1.10f;
                placed = addSpike(bx, bz, static_cast<float>(supportedBaseY),
                                  layout.centerX, layout.centerZ,
                                  lean, height + sink, baseRadius, jitter);
            }
        }
    }

    return layout;
}

const VolcanicLayout &getLayout(int cellX, int cellZ, uint32_t seedBase)
{
    // Direct-mapped per-thread cache. A chunk/LOD/overlay scan touches a 3x3
    // neighbourhood of 1100-block macro cells; a tiny ring cache thrashes and
    // rebuilds the costly layout hundreds of times per cold region. Direct
    // mapping keeps lookups O(1) and large enough to retain the neighbourhood.
    struct Entry
    {
        int cellX = 0;
        int cellZ = 0;
        uint32_t seed = 0;
        bool valid = false;
        VolcanicLayout layout{};
    };
    // 4-way set-associative: a direct-mapped cache thrashes whenever two
    // cells of the 3x3 sampling neighbourhood collide, which is catastrophic
    // for expensive layouts. 64 sets x 4 ways keeps lookups O(1) and holds
    // every cell a chunk/LOD scan can touch at once.
    constexpr int kSets = 64;
    constexpr int kWays = 4;
    static thread_local Entry cache[kSets][kWays];
    static thread_local unsigned char nextWay[kSets];

    const uint32_t h = hashVolcanicCoords(cellX, cellZ, seedBase) ^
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
    // Prefer an empty way if one exists.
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
    slot.layout = buildLayout(cellX, cellZ, seedBase);
    return slot.layout;
}

} // namespace

VolcanicColumnSample VolcanicMountain::sampleColumn(int worldX, int worldZ)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local VolcanicColumnSample cached{};
    if (worldX == cachedX && worldZ == cachedZ && cachedSeed == seedBase)
        return cached;

    cachedX = worldX;
    cachedZ = worldZ;
    cachedSeed = seedBase;

    VolcanicColumnSample out{};
    const float cellSize = Setting::volcanicMountainCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));

    VolcanicSpikeSpan rawSpans[kMaxVolcanicSpikes];
    int rawCount = 0;

    // Check 3x3 macro cells so volcanic mountains never get clipped at cell borders.
    for (int dcz = -1; dcz <= 1; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const VolcanicLayout &layout = getLayout(baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;

            const float rawDx = static_cast<float>(worldX) - layout.centerX;
            const float rawDz = static_cast<float>(worldZ) - layout.centerZ;
            const float rawDist2 = rawDx * rawDx + rawDz * rawDz;
            const float searchRadius = layout.outerRadius * 1.35f +
                Setting::volcanicMountainWarpStrength + 48.0f;
            if (rawDist2 > searchRadius * searchRadius)
                continue;

            float mask = 0.0f;
            float heightOffset = 0.0f;
            computeColumnMetrics(layout, worldX, worldZ, mask, heightOffset);
            out.mask = std::max(out.mask, mask);
            out.heightOffset = std::max(out.heightOffset, heightOffset);

            if (rawDist2 < (layout.holeRadius * 1.30f) * (layout.holeRadius * 1.30f))
            {
                const float holeR = holeRadiusAt(static_cast<float>(worldX),
                                                 static_cast<float>(worldZ), layout);
                if (std::sqrt(rawDist2) < holeR)
                    out.hollow = true;
            }

            bool hasStomach = false;
            int sFloor = 0;
            int sCeil = 0;
            sampleStomachMetrics(layout, worldX, worldZ, hasStomach, sFloor, sCeil);
            if (hasStomach)
            {
                if (!out.hasStomach)
                {
                    out.hasStomach = true;
                    out.stomachFloorY = sFloor;
                    out.stomachCeilingY = sCeil;
                }
                else
                {
                    out.stomachFloorY = std::min(out.stomachFloorY, sFloor);
                    out.stomachCeilingY = std::max(out.stomachCeilingY, sCeil);
                }
            }

            for (int k = 0; k < layout.spikeCount; ++k)
            {
                const VolcanicSpikeDef &spike = layout.spikes[k];
                const float sx = static_cast<float>(worldX) - spike.baseX;
                const float sz = static_cast<float>(worldZ) - spike.baseZ;
                if (sx * sx + sz * sz > spike.boundRadius * spike.boundRadius)
                    continue;
                int topY = 0;
                int bottomY = 0;
                if (!sampleVolcanicSpikeColumn(spike, static_cast<float>(worldX),
                                               static_cast<float>(worldZ), topY, bottomY))
                    continue;
                if (rawCount < kMaxVolcanicSpikes)
                    rawSpans[rawCount++] = {bottomY, topY};
            }
        }
    }

    if (rawCount > 0)
    {
        std::sort(rawSpans, rawSpans + rawCount,
                  [](const VolcanicSpikeSpan &a, const VolcanicSpikeSpan &b)
                  {
                      return a.bottomY < b.bottomY ||
                             (a.bottomY == b.bottomY && a.topY < b.topY);
                  });
        for (int i = 0; i < rawCount; ++i)
        {
            const VolcanicSpikeSpan &s = rawSpans[i];
            if (out.spikeSpanCount > 0)
            {
                VolcanicSpikeSpan &last = out.spikeSpans[out.spikeSpanCount - 1];
                if (s.bottomY <= last.topY + 1)
                {
                    last.topY = std::max(last.topY, s.topY);
                    continue;
                }
            }
            if (out.spikeSpanCount < kMaxVolcanicSpikeSpans)
            {
                out.spikeSpans[out.spikeSpanCount++] = s;
            }
            else
            {
                // Extremely rare: merge overflow into the last tracked span.
                VolcanicSpikeSpan &last = out.spikeSpans[kMaxVolcanicSpikeSpans - 1];
                last.topY = std::max(last.topY, s.topY);
            }
        }
    }

    cached = out;
    return cached;
}

bool VolcanicMountain::mayCoverColumn(int worldX, int worldZ)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    const float cellSize = Setting::volcanicMountainCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));
    const float maxWarp = Setting::volcanicMountainWarpStrength * 1.4143f;

    for (int dcz = -1; dcz <= 1; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const VolcanicLayout &layout = getLayout(baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;
            const float dx = static_cast<float>(worldX) - layout.centerX;
            const float dz = static_cast<float>(worldZ) - layout.centerZ;
            // effOuter <= outerRadius * (0.86 + 0.22) = 1.08 * outerRadius.
            const float maxR = layout.outerRadius * 1.08f + maxWarp + 1.5f;
            if (dx * dx + dz * dz <= maxR * maxR)
                return true;
        }
    }
    return false;
}

bool VolcanicMountain::isActiveAt(int worldX, int worldZ)
{
    return mayCoverColumn(worldX, worldZ) && getMask(worldX, worldZ) > 0.0f;
}

float VolcanicMountain::getMask(int worldX, int worldZ)
{
    return sampleColumn(worldX, worldZ).mask;
}

bool VolcanicMountain::isHollow(int worldX, int worldZ)
{
    return sampleColumn(worldX, worldZ).hollow;
}

bool VolcanicMountain::hasSpawnedCenterNear(float worldX, float worldZ, float maxDist)
{
    const float cellSize = Setting::volcanicMountainCellSize;
    const int range = static_cast<int>(
        std::ceil((maxDist + cellSize) / cellSize));
    const int baseCellX = static_cast<int>(std::floor(worldX / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(worldZ / cellSize));
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);

    for (int dz = -range; dz <= range; ++dz)
    {
        for (int dx = -range; dx <= range; ++dx)
        {
            const VolcanicLayout &layout =
                getLayout(baseCellX + dx, baseCellZ + dz, seedBase);
            if (!layout.spawned)
                continue;
            const float ddx = layout.centerX - worldX;
            const float ddz = layout.centerZ - worldZ;
            if (ddx * ddx + ddz * ddz <= maxDist * maxDist)
                return true;
        }
    }
    return false;
}

int VolcanicMountain::applyTerrainHeight(int rawHeight,
                                         const VolcanicColumnSample &sample)
{
    if (sample.mask <= 0.0f)
        return rawHeight;
    return applyHeightOffset(rawHeight, sample.heightOffset);
}

BlockType VolcanicMountain::sampleBodyBlock(int worldX, int worldZ, int y, float mask)
{
    if (mask <= 0.0f)
        return BlockType::Stone;

    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    if (mask >= 0.999f)
        return sampleHellRockBlock(worldX, worldZ, y, seed);

    // Transition band: scatter hell blocks into the surrounding biome's blocks
    // with probability proportional to mask (dense near core, sparse outward).
    const float roll = transitionRollCached<9615u>(worldX, worldZ);

    if (roll < mask)
        return sampleHellRockBlock(worldX, worldZ, y, seed);

    return sampleBiomeTransitionBlock(worldX, worldZ, y);
}

BlockType VolcanicMountain::sampleSpikeBlock(int worldX, int worldZ, int y, int spikeTopY)
{
    // Pure volcanic hell rock: obsidian sharp tip, basalt body with sparse
    // ash/cinder streaks. No lava, stone, grass or dirt.
    if (y >= spikeTopY)
        return BlockType::Obsidian;
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const float roll = hashVolcanicFloat3D(worldX, y, worldZ, seed + 9620u);
    if (y == spikeTopY - 1 && roll < 0.60f)
        return BlockType::Obsidian;
    if (roll < 0.15f)
        return BlockType::Obsidian;
    if (roll < 0.28f)
        return BlockType::SmolderRock;
    if (roll < 0.42f)
        return BlockType::Scoria;
    if (roll < 0.54f)
        return BlockType::Ash;
    if (roll < 0.64f)
        return BlockType::Cinder;
    if (roll < 0.72f)
        return BlockType::SulfurStone;
    return BlockType::Basalt;
}

BlockType VolcanicMountain::sampleSolidBlock(int worldX, int worldZ, int y)
{
    const VolcanicColumnSample s = sampleColumn(worldX, worldZ);
    const VolcanicSpikeSpan *span = s.spikeSpanAt(y);
    if (span)
        return sampleSpikeBlock(worldX, worldZ, y, span->topY);
    if (s.hasStomach)
    {
        if (y == s.stomachFloorY)
        {
            if (sampleStomachFloorLiquid(worldX, worldZ) != LiquidType::None)
                return BlockType::Air;
            return sampleStomachFloorBlock(worldX, worldZ);
        }
        if (y > s.stomachFloorY && y < s.stomachCeilingY)
            return BlockType::Air;
    }
    if (s.hollow)
        return BlockType::Air;
    if (s.mask > 0.0f)
        return sampleBodyBlock(worldX, worldZ, y, s.mask);
    return BlockType::Stone;
}

static float stomachFloorValue(int worldX, int worldZ)
{
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const float crust = 0.5f + 0.5f * FBMNoise::generate(
        static_cast<float>(worldX) * 0.045f,
        static_cast<float>(worldZ) * 0.045f,
        2, 0.5f, 1.0f, static_cast<int>(seed + 9640u));
    const float detail = hashVolcanicFloat(worldX, worldZ, seed + 9641u);
    return crust * 0.80f + detail * 0.20f;
}

BlockType VolcanicMountain::sampleStomachFloorBlock(int worldX, int worldZ)
{
    const float val = stomachFloorValue(worldX, worldZ);
    if (val < 0.70f)
        return BlockType::Obsidian;
    if (val < 0.80f)
        return BlockType::SmolderRock;
    if (val < 0.92f)
        return BlockType::Scoria;
    return BlockType::SulfurStone;
}

LiquidType VolcanicMountain::sampleStomachFloorLiquid(int worldX, int worldZ)
{
    if (stomachFloorValue(worldX, worldZ) < 0.55f)
        return LiquidType::Lava;
    return LiquidType::None;
}
