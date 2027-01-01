#include "DesertSpike.h"

#include "ContinentTerrain.h"
#include "TerrainSample.h"
#include "TerrainSampler.h"
#include "VolcanicMountain.h"
#include "../biome/BiomeManager.h"
#include "../climate/ClimateSampler.h"
#include "../noise/FBMNoise.h"
#include "../noise/Noise.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

namespace
{

constexpr int kMaxDesertSpikes = 64;
constexpr int kMaxDesertMounds = 32;

struct DesertMoundDef
{
    float offsetX = 0.0f;
    float offsetZ = 0.0f;
    float radius = 1.0f;
    float height = 0.0f;
    bool isBoulder = false;
};

struct DesertSpikeDef
{
    float baseX = 0.0f;
    float baseZ = 0.0f;
    float baseY = 0.0f;
    float dirX = 1.0f;
    float dirZ = 0.0f;
    float lean = 0.0f;
    float height = 0.0f;
    float baseRadius = 0.0f;
    float boundRadius = 0.0f;
    float curveAmp = 0.0f;
    float curveFreq = 0.05f;
    float phaseA = 0.0f;
    float phaseB = 0.0f;
    float taperPower = 1.2f;
    float fatBottom = 0.0f;
    bool hasHoles = false;
    uint32_t spikeSeed = 0;
};

struct DesertSpikeLayout
{
    int cellX = 0;
    int cellZ = 0;
    uint32_t seed = 0;
    bool spawned = false;
    float centerX = 0.0f;
    float centerZ = 0.0f;
    float outerRadius = 0.0f;
    int moundCount = 0;
    DesertMoundDef mounds[kMaxDesertMounds];
    int spikeCount = 0;
    DesertSpikeDef spikes[kMaxDesertSpikes];
};

inline uint32_t hashDesertCoords(int x, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline uint32_t hashDesertCoords3D(int x, int y, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(y) * 0x9e3779b1u) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline float hashDesertFloat(int x, int z, uint32_t seed)
{
    return static_cast<float>(hashDesertCoords(x, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

inline float hashDesertFloat3D(int x, int y, int z, uint32_t seed)
{
    return static_cast<float>(hashDesertCoords3D(x, y, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

inline float smoothstep01(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float sampleDesertWeight(int worldX, int worldZ, int &outRawH)
{
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    outRawH = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
    if (outRawH <= 40)
        return 0.0f;

    if (VolcanicMountain::isActiveAt(worldX, worldZ))
        return 0.0f;

    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pDepth = smoothstep01(raw);
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
    const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);

    for (int i = 0; i < blend.count; ++i)
    {
        if (blend.biomes[i] && std::strcmp(blend.biomes[i]->getName(), "Desert") == 0)
            return blend.weights[i];
    }
    return 0.0f;
}

void computeMoundMetrics(const DesertSpikeLayout &layout, float rawDx, float rawDz,
                         float &outHeightOffset, float &outBoulderMask)
{
    float bestH = 0.0f;
    float bestBoulder = 0.0f;
    for (int i = 0; i < layout.moundCount; ++i)
    {
        const DesertMoundDef &m = layout.mounds[i];
        const float qx = rawDx - m.offsetX;
        const float qz = rawDz - m.offsetZ;
        const float dist = std::sqrt(qx * qx + qz * qz);
        const float t = 1.0f - dist / m.radius;
        if (t <= 0.0f)
            continue;
        const float shaped = smoothstep01(t);
        const float val = m.height * (m.isBoulder ? std::pow(shaped, 0.85f) : std::pow(shaped, 1.3f));
        if (val > bestH)
            bestH = val;
        if (m.isBoulder)
            bestBoulder = std::max(bestBoulder, shaped);
    }
    outHeightOffset = bestH;
    outBoulderMask = bestBoulder;
}

void computeColumnMetrics(const DesertSpikeLayout &layout, int worldX, int worldZ,
                          float &outMask, float &outHeightOffset, float &outRockMask,
                          float &outTransition)
{
    const float rawDx = static_cast<float>(worldX) - layout.centerX;
    const float rawDz = static_cast<float>(worldZ) - layout.centerZ;

    const float warpX = Noise::smooth(
        (worldX + 211.0f) * 0.011f, (worldZ - 137.0f) * 0.011f,
        static_cast<int>(layout.seed + 7102u));
    const float warpZ = Noise::smooth(
        (worldX - 173.0f) * 0.011f, (worldZ + 97.0f) * 0.011f,
        static_cast<int>(layout.seed + 7103u));
    const float shape = 0.5f + 0.5f * Noise::smooth(
        (worldX + 41.0f) * 0.014f, (worldZ - 181.0f) * 0.014f,
        static_cast<int>(layout.seed + 7104u));
    const float effOuter = layout.outerRadius * (0.85f + 0.24f * shape);

    const float dx = rawDx + warpX * Setting::desertSpikeWarpStrength;
    const float dz = rawDz + warpZ * Setting::desertSpikeWarpStrength;
    const float dist = std::sqrt(dx * dx + dz * dz);

    outMask = 0.0f;
    outHeightOffset = 0.0f;
    outRockMask = 0.0f;
    outTransition = 0.0f;
    if (dist >= effOuter)
        return;

    const float coreEdge = effOuter * 0.65f;
    if (dist <= coreEdge)
    {
        outMask = 1.0f;
        outTransition = 0.0f;
    }
    else
    {
        const float outerT = (dist - coreEdge) / std::max(1.0f, effOuter - coreEdge);
        outMask = smoothstep01(1.0f - outerT);
        outTransition = std::clamp(outerT, 0.0f, 1.0f);
    }

    float moundH = 0.0f;
    float boulderMask = 0.0f;
    computeMoundMetrics(layout, rawDx, rawDz, moundH, boulderMask);

    // Subtle dune/rocky floor undulation inside the biome.
    const float floorWave = (0.5f + 0.5f * Noise::smooth(
        static_cast<float>(worldX) * 0.025f,
        static_cast<float>(worldZ) * 0.025f,
        static_cast<int>(layout.seed + 7105u))) * 5.0f;

    const float envelope = smoothstep01((effOuter - dist) / std::max(1.0f, effOuter * 0.25f));
    outHeightOffset = (moundH + floorWave) * envelope;

    // Rocky patches & boulders (basalt + stone) scattered on the floor and mounds.
    const float rockNoise = 0.5f + 0.5f * FBMNoise::generate(
        static_cast<float>(worldX) * 0.038f,
        static_cast<float>(worldZ) * 0.038f,
        2, 0.5f, 1.0f, static_cast<int>(layout.seed + 7106u));
    outRockMask = std::clamp(std::max(boulderMask, (rockNoise - 0.54f) * 2.4f), 0.0f, 1.0f) * outMask;
}

void sampleDesertSpikeColumn(const DesertSpikeDef &spike,
                             float worldX, float worldZ,
                             uint32_t seedBase,
                             DesertSpikeSpan *outSpans,
                             int &outCount, int maxSpans)
{
    const float qx = worldX - spike.baseX;
    const float qz = worldZ - spike.baseZ;
    const float d2 = qx * qx + qz * qz;
    if (d2 > spike.boundRadius * spike.boundRadius)
        return;

    const float H = spike.height;
    const float R = spike.baseRadius;
    if (H <= 0.5f || R <= 0.05f)
        return;

    const int maxT = static_cast<int>(std::ceil(H));
    const int baseYInt = static_cast<int>(std::floor(spike.baseY));
    const int cragSeed = static_cast<int>(seedBase + spike.spikeSeed + 7400u);
    const int holeSeed = static_cast<int>(seedBase + spike.spikeSeed + 7450u);

    bool inSpan = false;
    int spanStart = 0;
    int prevY = 0;

    for (int iy = 0; iy <= maxT; ++iy)
    {
        const float t = static_cast<float>(iy);
        const float tNorm = std::clamp(t / H, 0.0f, 1.0f);

        // Meandering / bending spine so the spire is never a rigid straight cone.
        const float bendScale = smoothstep01(tNorm * 2.2f);
        const float cx = spike.baseX + spike.dirX * spike.lean * t +
            spike.curveAmp * bendScale * std::sin(t * spike.curveFreq + spike.phaseA);
        const float cz = spike.baseZ + spike.dirZ * spike.lean * t +
            spike.curveAmp * bendScale * std::cos(t * spike.curveFreq * 0.83f + spike.phaseB);

        const float dx = worldX - cx;
        const float dz = worldZ - cz;
        const float dist2 = dx * dx + dz * dz;

        // Taper profile + optional fat bulbous bottom.
        float profile = std::pow(1.0f - tNorm, spike.taperPower);
        if (spike.fatBottom > 0.0f)
        {
            const float u = (tNorm - 0.10f) / 0.16f;
            profile += spike.fatBottom * std::exp(-u * u);
        }

        // Craggy rocky cross-section so the spire looks jagged and organic.
        const float crag = 0.82f + 0.34f * Noise::smooth(
            worldX * 0.11f + t * 0.045f,
            worldZ * 0.11f - t * 0.045f,
            cragSeed);
        const float r = R * profile * crag;

        bool solid = (r > 0.15f) && (dist2 <= r * r);

        // Optional natural holes / arches carved through thick lower-mid sections.
        if (solid && spike.hasHoles && tNorm > 0.07f && tNorm < 0.58f && r > 3.5f)
        {
            const float holeN = 0.5f + 0.5f * Noise::smooth(
                worldX * 0.075f + t * 0.055f,
                worldZ * 0.075f - t * 0.055f,
                holeSeed);
            const float holeBand = Noise::smooth(
                t * 0.09f + spike.phaseA,
                (dx + dz) * 0.06f,
                holeSeed + 17);
            if (holeN > 0.66f && holeBand > 0.15f)
                solid = false;
        }

        const int wy = baseYInt + iy;
        if (wy <= 0)
            continue;

        if (solid)
        {
            if (!inSpan)
            {
                inSpan = true;
                spanStart = wy;
            }
            prevY = wy;
        }
        else if (inSpan)
        {
            if (outCount < maxSpans)
                outSpans[outCount++] = {spanStart, prevY};
            inSpan = false;
        }
    }

    if (inSpan && outCount < maxSpans)
        outSpans[outCount++] = {spanStart, prevY};
}

DesertSpikeLayout buildLayout(int cellX, int cellZ, uint32_t seedBase)
{
    DesertSpikeLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashDesertFloat(cellX, cellZ, seedBase + salt);
    };

    if (cellRand(7201u) >= Setting::desertSpikeSpawnChance)
        return layout;

    const float cellSize = Setting::desertSpikeCellSize;
    const float outerRadius = Setting::desertSpikeMinRadius +
        (Setting::desertSpikeMaxRadius - Setting::desertSpikeMinRadius) * cellRand(7204u);

    // Rule: Desert Spike can ONLY spawn if surrounded by wide Desert.
    // Search a 5x5 grid inside the cell for the best wide-desert center.
    const float twoPi = 6.28318530718f;
    float cx = 0.0f;
    float cz = 0.0f;
    float bestScore = -1.0f;
    for (int gx = 0; gx < 5; ++gx)
    {
        for (int gz = 0; gz < 5; ++gz)
        {
            const float tryX = (static_cast<float>(cellX) + 0.12f + 0.19f * static_cast<float>(gx)) * cellSize;
            const float tryZ = (static_cast<float>(cellZ) + 0.12f + 0.19f * static_cast<float>(gz)) * cellSize;

            int centerH = 0;
            const float centerW = sampleDesertWeight(
                static_cast<int>(std::floor(tryX)),
                static_cast<int>(std::floor(tryZ)), centerH);
            if (centerH <= 42 || centerW < 0.45f)
                continue;

            bool ringOk = true;
            float avgRingW = centerW;
            for (int ring = 0; ring < 2 && ringOk; ++ring)
            {
                const float r = outerRadius * (ring == 0 ? 0.50f : 0.85f);
                const float minReq = (ring == 0) ? 0.20f : 0.05f;
                const int minPassCount = (ring == 0) ? 6 : 5;
                int passCount = 0;
                for (int s = 0; s < 8; ++s)
                {
                    const float a = static_cast<float>(s) * (twoPi / 8.0f);
                    const int wx = static_cast<int>(std::floor(tryX + std::cos(a) * r));
                    const int wz = static_cast<int>(std::floor(tryZ + std::sin(a) * r));
                    int h = 0;
                    const float w = sampleDesertWeight(wx, wz, h);
                    if (h <= 40)
                    {
                        ringOk = false;
                        break;
                    }
                    if (w >= minReq)
                        ++passCount;
                    avgRingW += w;
                }
                if (passCount < minPassCount)
                    ringOk = false;
            }

            if (ringOk && avgRingW > bestScore)
            {
                bestScore = avgRingW;
                cx = tryX;
                cz = tryZ;
            }
        }
    }
    if (bestScore < 0.0f)
        return layout;

    layout.spawned = true;
    layout.centerX = cx;
    layout.centerZ = cz;
    layout.outerRadius = outerRadius;

    // ── Rocky mounds & boulders around the desert spike basin ───────────────
    {
        const int moundCount = 8 + static_cast<int>(std::floor(cellRand(7210u) * 8.0f));
        for (int m = 0; m < moundCount && layout.moundCount < kMaxDesertMounds; ++m)
        {
            auto mRand = [&](uint32_t salt)
            {
                return hashDesertFloat(cellX * 19 + m * 31, cellZ * 23 - m * 41, seedBase + salt);
            };
            const float angle = mRand(7211u) * twoPi;
            const float dist = outerRadius * (0.12f + 0.72f * std::sqrt(mRand(7212u)));
            const float radius = outerRadius * (0.12f + 0.18f * mRand(7213u));
            const float height = 8.0f + mRand(7214u) * 20.0f;
            layout.mounds[layout.moundCount++] = {
                std::cos(angle) * dist, std::sin(angle) * dist, radius, height, false
            };
        }

        const int boulderCount = 10 + static_cast<int>(std::floor(cellRand(7220u) * 8.0f));
        for (int b = 0; b < boulderCount && layout.moundCount < kMaxDesertMounds; ++b)
        {
            auto bRand = [&](uint32_t salt)
            {
                return hashDesertFloat(cellX * 29 - b * 37, cellZ * 31 + b * 43, seedBase + salt);
            };
            const float angle = bRand(7221u) * twoPi;
            const float dist = outerRadius * (0.10f + 0.80f * std::sqrt(bRand(7222u)));
            const float radius = 4.5f + bRand(7223u) * 6.5f;
            const float height = 3.5f + bRand(7224u) * 6.0f;
            layout.mounds[layout.moundCount++] = {
                std::cos(angle) * dist, std::sin(angle) * dist, radius, height, true
            };
        }
    }

    auto addSpike = [&](float bx, float bz, float baseY,
                        float dirAngle, float lean, float height, float baseRadius,
                        float curveAmp, float curveFreq, float phaseA, float phaseB,
                        float taperPower, float fatBottom, bool hasHoles,
                        uint32_t spikeSeed) -> bool
    {
        if (layout.spikeCount >= kMaxDesertSpikes)
            return false;
        DesertSpikeDef &sp = layout.spikes[layout.spikeCount++];
        sp.baseX = bx;
        sp.baseZ = bz;
        sp.baseY = baseY;
        sp.dirX = std::cos(dirAngle);
        sp.dirZ = std::sin(dirAngle);
        sp.lean = lean;
        sp.height = height;
        sp.baseRadius = baseRadius;
        sp.curveAmp = curveAmp;
        sp.curveFreq = curveFreq;
        sp.phaseA = phaseA;
        sp.phaseB = phaseB;
        sp.taperPower = taperPower;
        sp.fatBottom = fatBottom;
        sp.hasHoles = hasHoles;
        sp.spikeSeed = spikeSeed;
        sp.boundRadius = baseRadius * (1.35f + fatBottom) + lean * height + curveAmp + 2.0f;
        return true;
    };

    auto isTooCloseToExisting = [&](float bx, float bz, float minDist) -> bool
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

    auto surfaceHeightAt = [&](int wx, int wz) -> int
    {
        const TerrainSample ts = TerrainSampler::sample(wx, wz);
        const int rawTop = ContinentTerrain::sampleHeightAt(wx, wz, ts);
        if (rawTop <= 40)
            return rawTop;
        float mask = 0.0f;
        float offset = 0.0f;
        float rockMask = 0.0f;
        float transition = 0.0f;
        computeColumnMetrics(layout, wx, wz, mask, offset, rockMask, transition);
        return std::clamp(rawTop + static_cast<int>(std::lround(offset)), 1, Setting::worldHeight - 4);
    };

    auto computeSupportedBaseY = [&](float bx, float bz, float baseRadius,
                                     int centerTop, int &outBaseY) -> bool
    {
        int minSurf = centerTop;
        for (int s = 0; s < 8; ++s)
        {
            const float a = static_cast<float>(s) * 0.78539816339f;
            const int ax = static_cast<int>(std::floor(bx + std::cos(a) * baseRadius * 0.90f));
            const int az = static_cast<int>(std::floor(bz + std::sin(a) * baseRadius * 0.90f));
            const int surf = surfaceHeightAt(ax, az);
            if (surf <= 40)
                return false;
            if (surf < minSurf)
                minSurf = surf;
        }
        if (centerTop - minSurf > 18)
            return false;
        outBaseY = std::max(42, minSurf - 2);
        return true;
    };

    // ── Tall, nearly-vertical craggy desert spires (like desert_spike.jpeg) ─
    const int spireCount = Setting::desertSpikeMinCount + static_cast<int>(
        std::floor(cellRand(7230u) * static_cast<float>(
            Setting::desertSpikeMaxCount - Setting::desertSpikeMinCount + 1)));

    for (int k = 0; k < spireCount && layout.spikeCount < kMaxDesertSpikes; ++k)
    {
        auto spRand = [&](uint32_t salt)
        {
            return hashDesertFloat(cellX * 37 + k * 53, cellZ * 41 - k * 59, seedBase + salt);
        };

        const float heightMix = std::pow(spRand(7231u), 1.15f);
        const float height = Setting::desertSpikeMinHeight +
            (Setting::desertSpikeMaxHeight - Setting::desertSpikeMinHeight) * heightMix;
        const float baseRadius = Setting::desertSpikeMinBaseRadius +
            (Setting::desertSpikeMaxBaseRadius - Setting::desertSpikeMinBaseRadius) * spRand(7232u);
        const float lean = Setting::desertSpikeMinLean +
            (Setting::desertSpikeMaxLean - Setting::desertSpikeMinLean) * spRand(7233u);

        bool placed = false;
        for (int attempt = 0; attempt < 10 && !placed; ++attempt)
        {
            const float angle = hashDesertFloat(
                cellX * 37 + k * 53 + attempt * 7,
                cellZ * 41 - k * 59 + attempt * 11,
                seedBase + 7234u) * twoPi;
            const float rFrac = std::sqrt(hashDesertFloat(
                cellX * 43 + k * 47 + attempt * 13,
                cellZ * 29 - k * 61 - attempt * 5,
                seedBase + 7235u));
            const float radial = outerRadius * (0.08f + 0.68f * rFrac);
            const float bx = cx + std::cos(angle) * radial;
            const float bz = cz + std::sin(angle) * radial;

            if (isTooCloseToExisting(bx, bz, baseRadius * 2.1f))
                continue;

            const int ax = static_cast<int>(std::floor(bx));
            const int az = static_cast<int>(std::floor(bz));
            float mask = 0.0f;
            float offset = 0.0f;
            float rockMask = 0.0f;
            float transition = 0.0f;
            computeColumnMetrics(layout, ax, az, mask, offset, rockMask, transition);
            if (mask < 0.35f)
                continue;

            const int centerTop = surfaceHeightAt(ax, az);
            if (centerTop <= 40)
                continue;

            int supportedBaseY = 0;
            if (!computeSupportedBaseY(bx, bz, baseRadius, centerTop, supportedBaseY))
                continue;

            const float sink = static_cast<float>(centerTop - supportedBaseY);
            const float tiltAngle = spRand(7236u) * twoPi;
            const float curveAmp = (0.18f + 0.45f * spRand(7242u)) * baseRadius;
            const float curveFreq = 0.030f + 0.035f * spRand(7243u);
            const float phaseA = spRand(7244u) * twoPi;
            const float phaseB = spRand(7245u) * twoPi;
            const float taperPower = 1.10f + 0.70f * spRand(7246u);
            const float fatBottom = (spRand(7247u) < 0.55f) ? (0.25f + 0.45f * spRand(7248u)) : 0.0f;
            const bool hasHoles = (spRand(7249u) < 0.45f);
            const uint32_t spSeed = static_cast<uint32_t>(k * 97 + cellX * 31 + cellZ * 53);

            placed = addSpike(bx, bz, static_cast<float>(supportedBaseY),
                              tiltAngle, lean, height + sink, baseRadius,
                              curveAmp, curveFreq, phaseA, phaseB,
                              taperPower, fatBottom, hasHoles, spSeed);

            // Add 1-2 tight rocky shoulder buttresses at the base for craggy silhouette.
            if (placed && spRand(7237u) < 0.75f && layout.spikeCount < kMaxDesertSpikes)
            {
                const float subAngle = spRand(7238u) * twoPi;
                const float subDist = baseRadius * (0.45f + 0.30f * spRand(7239u));
                const float sx = bx + std::cos(subAngle) * subDist;
                const float sz = bz + std::sin(subAngle) * subDist;
                const float subR = baseRadius * (0.50f + 0.25f * spRand(7240u));
                const float subH = (height + sink) * (0.35f + 0.25f * spRand(7241u));
                addSpike(sx, sz, static_cast<float>(supportedBaseY),
                         subAngle, lean * 0.8f, subH, subR,
                         curveAmp * 0.6f, curveFreq, phaseB, phaseA,
                         1.25f, fatBottom * 0.5f, false, spSeed + 11u);
            }
        }
    }

    return layout;
}

const DesertSpikeLayout &getLayout(int cellX, int cellZ, uint32_t seedBase)
{
    struct Entry
    {
        int cellX = 0;
        int cellZ = 0;
        uint32_t seed = 0;
        bool valid = false;
        DesertSpikeLayout layout{};
    };
    constexpr int kSets = 64;
    constexpr int kWays = 4;
    static thread_local Entry cache[kSets][kWays];
    static thread_local unsigned char nextWay[kSets];

    const uint32_t h = hashDesertCoords(cellX, cellZ, seedBase) ^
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
    slot.layout = buildLayout(cellX, cellZ, seedBase);
    return slot.layout;
}

} // namespace

DesertSpikeColumnSample DesertSpike::sampleColumn(int worldX, int worldZ)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local DesertSpikeColumnSample cached{};
    if (worldX == cachedX && worldZ == cachedZ && cachedSeed == seedBase)
        return cached;

    cachedX = worldX;
    cachedZ = worldZ;
    cachedSeed = seedBase;

    DesertSpikeColumnSample out{};
    const float cellSize = Setting::desertSpikeCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));

    DesertSpikeSpan rawSpans[kMaxDesertSpikes];
    int rawCount = 0;

    for (int dcz = -1; dcz <= 1; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const DesertSpikeLayout &layout = getLayout(baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;

            const float rawDx = static_cast<float>(worldX) - layout.centerX;
            const float rawDz = static_cast<float>(worldZ) - layout.centerZ;
            const float rawDist2 = rawDx * rawDx + rawDz * rawDz;
            const float searchRadius = layout.outerRadius * 1.35f +
                Setting::desertSpikeWarpStrength + 32.0f;
            if (rawDist2 > searchRadius * searchRadius)
                continue;

            float mask = 0.0f;
            float heightOffset = 0.0f;
            float rockMask = 0.0f;
            float transition = 0.0f;
            computeColumnMetrics(layout, worldX, worldZ, mask, heightOffset, rockMask, transition);
            out.mask = std::max(out.mask, mask);
            out.heightOffset = std::max(out.heightOffset, heightOffset);
            out.rockMask = std::max(out.rockMask, rockMask);
            out.transition = std::max(out.transition, transition);

            for (int k = 0; k < layout.spikeCount; ++k)
            {
                const DesertSpikeDef &spike = layout.spikes[k];
                const float sx = static_cast<float>(worldX) - spike.baseX;
                const float sz = static_cast<float>(worldZ) - spike.baseZ;
                if (sx * sx + sz * sz > spike.boundRadius * spike.boundRadius)
                    continue;
                sampleDesertSpikeColumn(spike, static_cast<float>(worldX),
                                        static_cast<float>(worldZ), seedBase,
                                        rawSpans, rawCount, kMaxDesertSpikes);
            }
        }
    }

    if (rawCount > 0)
    {
        std::sort(rawSpans, rawSpans + rawCount,
                  [](const DesertSpikeSpan &a, const DesertSpikeSpan &b)
                  {
                      return a.bottomY < b.bottomY ||
                             (a.bottomY == b.bottomY && a.topY < b.topY);
                  });
        for (int i = 0; i < rawCount; ++i)
        {
            const DesertSpikeSpan &s = rawSpans[i];
            if (out.spikeSpanCount > 0)
            {
                DesertSpikeSpan &last = out.spikeSpans[out.spikeSpanCount - 1];
                if (s.bottomY <= last.topY + 1)
                {
                    last.topY = std::max(last.topY, s.topY);
                    continue;
                }
            }
            if (out.spikeSpanCount < kMaxDesertSpikeSpans)
            {
                out.spikeSpans[out.spikeSpanCount++] = s;
            }
            else
            {
                DesertSpikeSpan &last = out.spikeSpans[kMaxDesertSpikeSpans - 1];
                last.topY = std::max(last.topY, s.topY);
            }
        }
    }

    cached = out;
    return cached;
}

bool DesertSpike::isActiveAt(int worldX, int worldZ)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    const float cellSize = Setting::desertSpikeCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));
    const float maxWarp = Setting::desertSpikeWarpStrength * 1.4143f;

    bool mayCover = false;
    for (int dcz = -1; dcz <= 1 && !mayCover; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const DesertSpikeLayout &layout = getLayout(baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;
            const float dx = static_cast<float>(worldX) - layout.centerX;
            const float dz = static_cast<float>(worldZ) - layout.centerZ;
            const float maxR = layout.outerRadius * 1.10f + maxWarp + 2.0f;
            if (dx * dx + dz * dz <= maxR * maxR)
            {
                mayCover = true;
                break;
            }
        }
    }
    if (!mayCover)
        return false;
    return sampleColumn(worldX, worldZ).mask > 0.0f;
}

float DesertSpike::getMask(int worldX, int worldZ)
{
    return sampleColumn(worldX, worldZ).mask;
}

int DesertSpike::applyTerrainHeight(int rawHeight, const DesertSpikeColumnSample &sample)
{
    if (rawHeight <= 40 || sample.heightOffset <= 0.0f)
        return rawHeight;
    const int raised = rawHeight + static_cast<int>(std::lround(sample.heightOffset));
    return std::clamp(raised, 1, Setting::worldHeight - 4);
}

BlockType DesertSpike::sampleBodyBlock(int worldX, int worldZ, int y, int topY,
                                       float mask, float rockMask,
                                       float transition)
{
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    if (y < topY - 3)
        return BlockType::Stone;

    // Rocky outcrops, boulders, and basalt/stone scatter mixed with desert sand.
    const float white = hashDesertFloat(worldX, worldZ, seed + 7301u);
    const float patch = 0.5f + 0.5f * Noise::smooth(
        static_cast<float>(worldX) * 0.065f,
        static_cast<float>(worldZ) * 0.065f,
        static_cast<int>(seed + 7302u));
    const float rockRoll = std::clamp(white * 0.45f + patch * 0.55f, 0.0f, 1.0f);
    const float rockThreshold = std::clamp(rockMask * 0.85f + mask * 0.12f, 0.0f, 0.92f);

    BlockType block = BlockType::Sand;
    if (rockRoll < rockThreshold)
    {
        const float detail = hashDesertFloat3D(worldX, y, worldZ, seed + 7303u);
        if (detail < 0.36f)
            block = BlockType::Siltstone;
        else if (detail < 0.60f)
            block = BlockType::Laterite;
        else if (detail < 0.78f)
            block = BlockType::Gypsum;
        else if (detail < 0.92f)
            block = BlockType::BandedSandstone;
        else
            block = BlockType::Granite;
    }

    // Outer skirt transitions to the actual neighboring biome materials so the
    // Desert Spike overlay does not end in a hard sand/rock seam.
    if (transition > 0.0f)
    {
        const float blendT = smoothstep01(transition);
        const float edgeWhite = hashDesertFloat(worldX, worldZ, seed + 7321u);
        const float edgeCluster = 0.5f + 0.5f * Noise::smooth(
            static_cast<float>(worldX) * 0.085f,
            static_cast<float>(worldZ) * 0.085f,
            static_cast<int>(seed + 7322u));
        const float dither = std::clamp(edgeWhite * 0.65f + edgeCluster * 0.35f,
                                        0.0f, 0.9999f);
        if (dither < blendT)
        {
            const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
            const float raw = (terrain.plateau - Setting::plateauThreshold) /
                              (1.0f - Setting::plateauThreshold);
            const float pRaw = std::clamp(raw, 0.0f, 1.0f);
            const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
            const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
            const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);
            block = (y == topY)
                ? BiomeManager::blendedTopBlock(blend, worldX, worldZ)
                : BiomeManager::blendedMiddleBlock(blend, worldX, worldZ);
        }
    }

    return block;
}

BlockType DesertSpike::sampleSpikeBlock(int worldX, int worldZ, int y,
                                        int spikeBottomY, int spikeTopY)
{
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const int spanH = std::max(1, spikeTopY - spikeBottomY);
    const float hFrac = std::clamp(
        static_cast<float>(y - spikeBottomY) / static_cast<float>(spanH), 0.0f, 1.0f);

    const float strata = 0.5f + 0.5f * Noise::smooth(
        static_cast<float>(worldX) * 0.08f + static_cast<float>(y) * 0.04f,
        static_cast<float>(worldZ) * 0.08f - static_cast<float>(y) * 0.03f,
        static_cast<int>(seed + 7310u));
    const float roll = hashDesertFloat3D(worldX, y, worldZ, seed + 7311u);
    const float val = std::clamp(strata * 0.55f + roll * 0.45f, 0.0f, 1.0f);

    // Lower ~30% rocky base: laterit & lanau (menyatu dengan strata gurun).
    if (hFrac < 0.30f)
    {
        if (val < 0.42f)
            return BlockType::Laterite;
        if (val < 0.72f)
            return BlockType::Siltstone;
        if (val < 0.90f)
            return BlockType::BandedSandstone;
        return BlockType::Basalt;
    }

    // Transition 30%..44%: campuran batu gurun & pasir.
    if (hFrac < 0.44f)
    {
        if (val < 0.30f)
            return BlockType::Laterite;
        if (val < 0.52f)
            return BlockType::Siltstone;
        if (val < 0.70f)
            return BlockType::Gypsum;
        return BlockType::Sand;
    }

    // Upper ~56% spire: dominant Sand with earthy Gypsum & Siltstone streaks.
    if (val < 0.70f)
        return BlockType::Sand;
    if (val < 0.84f)
        return BlockType::Gypsum;
    if (val < 0.94f)
        return BlockType::Siltstone;
    return BlockType::BandedSandstone;
}
