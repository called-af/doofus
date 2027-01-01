#include "FrostMountain.h"

#include "ContinentTerrain.h"
#include "TerrainSample.h"
#include "TerrainSampler.h"
#include "RockPalette.h"
#include "VolcanicMountain.h"
#include "../noise/Noise.h"
#include "../noise/FBMNoise.h"
#include "../../core/Setting.h"
#include "../biome/BiomeManager.h"
#include "../climate/ClimateSampler.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <utility>

namespace
{

constexpr int kMaxFrostSpikes = 96;
constexpr int kMaxFrostPeaks = 20;
constexpr int kMaxFrostIcicles = 24;

struct FrostPeakDef
{
    float offsetX = 0.0f;
    float offsetZ = 0.0f;
    float radius = 1.0f;
    float height = 0.0f;
};

struct FrostSpikeDef
{
    float baseX = 0.0f;
    float baseZ = 0.0f;
    float baseY = 0.0f; // first block row above the anchored surface point
    float dirX = 1.0f;
    float dirZ = 0.0f;
    float lean = 0.0f;
    float height = 0.0f;
    float baseRadius = 0.0f;
    float boundRadius = 0.0f;
};

// Hanging icicle under an overhanging shoulder cliff: a plain vertical span
// whose sharp tip points down, no cone intersection needed.
struct FrostIcicleDef
{
    float baseX = 0.0f;
    float baseZ = 0.0f;
    float radius = 1.5f;
    int bottomY = 0;
    int topY = 0;
};

struct FrostLayout
{
    int cellX = 0;
    int cellZ = 0;
    uint32_t seed = 0;
    bool spawned = false;
    float centerX = 0.0f;
    float centerZ = 0.0f;
    float outerRadius = 1.0f;
    float mouthRadius = 8.0f;
    float phaseA = 0.0f;
    float phaseB = 0.0f;
    float armPhase = 0.0f;   // angular phase for the star arms
    float spineAngle = 0.0f; // direction of the multi-summit ridge line
    float spineCurve = 0.0f; // gentle sideways bow of the ridge line
    float cirqueAngle = 0.0f;
    float cirqueHalfWidth = 0.6f;
    float cirqueInner = 100.0f;
    float cirqueOuter = 260.0f;
    float lakeOffset = 0.0f;
    int ridgeCount = 5;
    int peakCount = 0;
    FrostPeakDef peaks[kMaxFrostPeaks];
    int spikeCount = 0;
    FrostSpikeDef spikes[kMaxFrostSpikes];
    int icicleCount = 0;
    FrostIcicleDef icicles[kMaxFrostIcicles];
    float spikeMaxReach = 0.0f;
};

inline uint32_t hashFrostCoords(int x, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline uint32_t hashFrostCoords3D(int x, int y, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(y) * 0x9e3779b1u) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline float hashFrostFloat(int x, int z, uint32_t seed)
{
    return static_cast<float>(hashFrostCoords(x, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

inline float hashFrostFloat3D(int x, int y, int z, uint32_t seed)
{
    return static_cast<float>(hashFrostCoords3D(x, y, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

int sampleRawContinentHeight(int worldX, int worldZ);

inline float smoothstep01(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float wrapAngle(float a)
{
    while (a > 3.14159265359f)
        a -= 6.28318530718f;
    while (a < -3.14159265359f)
        a += 6.28318530718f;
    return a;
}

// ── Neighbour biome materials for the wide frost transition band ────────────
// Mirrors the normal continent surface pattern (top / 3-block veneer / body
// gradient by dominant family) so the frost edge melts into plains, desert or
// mountain rock instead of a hard seam.
BiomeBlend neighborBlend(int worldX, int worldZ)
{
    // Transition-band materials sample this once per Y block; cache the full
    // terrain/climate blend per column instead of re-running it hundreds of
    // times for the same (X,Z) inside one voxel or LOD column.
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local BiomeBlend cached{};
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    if (worldX == cachedX && worldZ == cachedZ && seed == cachedSeed)
        return cached;

    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
    cachedX = worldX;
    cachedZ = worldZ;
    cachedSeed = seed;
    cached = BiomeManager::getBlend(terrain, climate, pDepth);
    return cached;
}

// Transition-band block-mix roll depends only on the world column, not on Y.
// Cache it so the FBM mix noise is evaluated once per column instead of once
// per solid block in the column.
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

    const float white = hashFrostFloat(worldX, worldZ, seed + Salt);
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

BlockType neighborSurfaceBlock(int worldX, int worldZ, int y, int topY)
{
    const BiomeBlend blend = neighborBlend(worldX, worldZ);
    const BiomeFamily family = BiomeManager::blendFamily(blend);
    const float patch = RockPalette::bodyPatch(worldX, worldZ);
    if (family == BiomeFamily::Mountain)
        return RockPalette::mountainTopBlock(worldX, worldZ, y, topY, patch);
    if (family == BiomeFamily::Plains)
        return RockPalette::plainsExposedTopBlock(worldX, worldZ);
    return BiomeManager::blendedTopBlock(blend, worldX, worldZ);
}

BlockType neighborMiddleBlock(int worldX, int worldZ, int y, int topY)
{
    const BiomeBlend blend = neighborBlend(worldX, worldZ);
    const BiomeFamily family = BiomeManager::blendFamily(blend);
    if (family == BiomeFamily::Mountain)
    {
        const float patch = RockPalette::bodyPatch(worldX, worldZ);
        return RockPalette::mountainMiddleBlock(worldX, worldZ, y, topY, patch);
    }
    if (family == BiomeFamily::Plains)
        return RockPalette::plainsMiddleBlock(worldX, worldZ, y);
    return BiomeManager::blendedMiddleBlock(blend, worldX, worldZ);
}

BlockType neighborBodyBlock(int worldX, int worldZ, int y, int topY)
{
    const BiomeBlend blend = neighborBlend(worldX, worldZ);
    const BiomeFamily family = BiomeManager::blendFamily(blend);
    const float patch = RockPalette::bodyPatch(worldX, worldZ);
    if (family == BiomeFamily::Mountain)
        return RockPalette::mountainBodyBlock(worldX, worldZ, y, topY, patch);
    if (family == BiomeFamily::Desert)
        return RockPalette::desertBodyBlock(worldX, worldZ, y, topY, patch);
    return RockPalette::plainsBodyBlock(worldX, worldZ, y, topY, patch);
}

// ── Frost core material banding (top → foot) ───────────────────────────────
// Altitude gradient:
//   0-25%  canyon/talus floor : Spruce, Stone, Schist, sparse snow
//   25-50% lower slope        : Schist, Gneiss, snow patches increasing
//   50-75% mid slope          : Gneiss, FrostStone, banded snow+rock
//   75-100% upper / summit    : Snow, Ice, FrostStone dominant, frequent spikes
inline float frostDither(int wx, int y, int wz, uint32_t salt)
{
    return RockPalette::dither3(wx, y, wz, salt);
}

BlockType frostCoreBlock(int wx, int wz, int y, int topY, float cirque, float canyon)
{
    const float patch = RockPalette::bodyPatch(wx, wz);
    const float d = frostDither(wx, y, wz, 7302u);
    const float frac = std::clamp(
        (static_cast<float>(y) - 40.0f) /
            std::max(1.0f, static_cast<float>(topY) - 40.0f),
        0.0f, 1.0f);

    // 75-100% — heavy snow/ice crown, rock barely visible.
    if (frac >= 0.75f)
    {
        if (cirque > 0.55f)
            return d < 0.60f ? BlockType::Ice : BlockType::Snow;
        if (d < 0.18f)
            return BlockType::Ice;
        if (d < 0.28f)
            return BlockType::FrostStone;
        return BlockType::Snow;
    }

    // 50-75% — banded snow+rock; glacier ice in hollows. More ice than before.
    if (frac >= 0.50f)
    {
        if (cirque > 0.50f)
            return d < 0.50f ? BlockType::Ice : BlockType::Snow;
        if (patch < 0.22f)
            return BlockType::Snow;
        const float band = std::fmod(
            static_cast<float>(y) + d * 6.0f + patch * 10.0f, 12.0f);
        if (band < 2.5f)
            return BlockType::Ice;       // glacier ice replaces frost stone
        if (band < 5.0f)
            return BlockType::FrostStone;
        if (band < 7.0f)
            return BlockType::SummitMarble;
        return d < 0.40f ? BlockType::Snow : BlockType::Gneiss;
    }

    // 25-50% — lower rock slope, snow in crevices, increasing with height.
    if (frac >= 0.25f)
    {
        // Canyon floors at this altitude get more snow/frost.
        if (canyon > 0.6f && d < 0.25f)
            return BlockType::Snow;
        if (d < (0.08f + frac * 0.14f))  // more snow higher up
            return BlockType::Snow;
        if (d > 0.94f)
            return BlockType::Granite;
        return patch > 0.62f ? BlockType::Gneiss : BlockType::Schist;
    }

    // 0-25% — canyon/talus floor: spruce trees, boulders, sparse snow.
    // Canyon areas get spruce canopy; exposed talus gets boulders.
    if (canyon > 0.45f)
    {
        // Deep canyon floor: spruce forest patches
        if (patch > 0.28f && patch < 0.46f)
            return BlockType::PineLeaves; // spruce canopy block
        if (d < 0.08f)
            return BlockType::Snow;
        return patch > 0.65f ? BlockType::Schist : BlockType::Stone;
    }
    if (d < 0.05f)
        return BlockType::Snow;
    if (d < 0.18f)
        return BlockType::Granite;
    return patch > 0.70f ? BlockType::Schist : BlockType::Stone;
}

BlockType frostSurfaceCoreBlock(int wx, int wz, int topY, float cirque, float lake,
                                float canyon)
{
    const float patch = RockPalette::bodyPatch(wx, wz);
    const float d = frostDither(wx, topY, wz, 7311u);
    const float frac = std::clamp(
        (static_cast<float>(topY) - 40.0f) /
            std::max(1.0f, static_cast<float>(topY) - 40.0f),
        0.0f, 1.0f);

    if (lake > 0.25f)
        return BlockType::Ice;
    if (cirque > 0.60f)
        return BlockType::Snow;

    // High altitude: snow/ice dominant.
    if (frac >= 0.75f)
        return d < 0.18f ? BlockType::FrostStone : BlockType::Snow;
    if (frac >= 0.50f)
        return patch < 0.42f ? BlockType::Snow
                              : (d < 0.22f ? BlockType::FrostStone : BlockType::Gneiss);
    if (frac >= 0.25f)
    {
        // Canyon surfaces at mid altitude: snow patches in the gully.
        if (canyon > 0.5f && d < 0.20f)
            return BlockType::Snow;
        return patch > 0.62f ? BlockType::Gneiss : BlockType::Schist;
    }

    // Low altitude canyon floor: spruce canopy with rock and snow patches.
    if (canyon > 0.45f)
    {
        if (patch > 0.26f && patch < 0.44f)
            return BlockType::PineLeaves;  // spruce canopy
        if (d < 0.10f)
            return BlockType::Snow;
        return patch > 0.68f ? BlockType::Schist : BlockType::Stone;
    }

    // Open talus foot: sparse spruce fringe at very low altitude.
    if (frac < 0.20f && patch > 0.30f && patch < 0.36f)
        return BlockType::PineLeaves;
    if (patch < 0.10f)
        return BlockType::Snow;
    return patch > 0.70f ? BlockType::Schist : BlockType::Stone;
}

BlockType frostVeneerCoreBlock(int wx, int wz, int y, int topY, float cirque, float lake,
                               float canyon)
{
    const float patch = RockPalette::bodyPatch(wx, wz);
    const float d = frostDither(wx, y, wz, 7322u);

    if (lake > 0.25f)
        return d < 0.60f ? BlockType::Ice : BlockType::FrostStone;
    if (cirque > 0.60f)
        return d < 0.45f ? BlockType::Ice : BlockType::Snow;

    const float frac = std::clamp(
        (static_cast<float>(topY) - 40.0f) /
            std::max(1.0f, static_cast<float>(topY) - 40.0f),
        0.0f, 1.0f);
    if (frac >= 0.75f)
        return d < 0.35f ? BlockType::FrostStone : BlockType::Snow;
    if (frac >= 0.50f)
        return d < 0.35f ? BlockType::FrostStone
                          : (patch < 0.30f ? BlockType::Snow : BlockType::Gneiss);
    if (frac >= 0.25f)
    {
        if (canyon > 0.5f && d < 0.18f)
            return BlockType::Snow;
        return patch > 0.55f ? BlockType::Gneiss : BlockType::Schist;
    }
    return patch > 0.70f ? BlockType::Schist : BlockType::Stone;
}

int sampleRawContinentHeight(int worldX, int worldZ)
{
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    return ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
}

// Small continent columns near the hell floor are not raised; this also
// guarantees the body slab under an added frost peak exists for every column.
int applyHeightOffset(int rawHeight, float heightOffset)
{
    if (rawHeight <= 40 || heightOffset <= 0.0f)
        return rawHeight;
    const int raised = rawHeight + static_cast<int>(std::lround(heightOffset));
    return std::clamp(raised, 1, Setting::worldHeight - 4);
}

// Union-of-peaks profile.
//   u = distance / peak.radius (0 at summit, 1 at foot).
//   The innermost `flat` fraction of the radius is a small walkable cap; the
//   rest follows (1-u)^exponent, which gives a long, rounded lower flank and
//   naturally steeper upper faces like the reference snow massifs.
float peakUnionOffset(const FrostLayout &layout, float dx, float dz)
{
    float best = 0.0f;
    const float flat = std::clamp(Setting::frostMountainSummitFlatFraction, 0.0f, 0.35f);
    const float expo = Setting::frostMountainSummitExponent;
    for (int i = 0; i < layout.peakCount; ++i)
    {
        const FrostPeakDef &peak = layout.peaks[i];
        const float qx = dx - peak.offsetX;
        const float qz = dz - peak.offsetZ;
        const float dist = std::sqrt(qx * qx + qz * qz);
        const float u = dist / std::max(0.001f, peak.radius);
        if (u >= 1.0f)
            continue;
        float value;
        if (u <= flat)
        {
            value = peak.height;
        }
        else
        {
            const float s = (1.0f - u) / std::max(0.01f, 1.0f - flat);
            value = peak.height * std::pow(std::clamp(s, 0.0f, 1.0f), expo);
        }
        if (value > best)
            best = value;
    }
    return best;
}

// Cirque bowl mask: angular sector × radial band, with a warped boundary so
// the head wall curves naturally instead of forming a perfect disc slice.
float cirqueMaskAt(const FrostLayout &layout, float dist, float ang,
                   int worldX, int worldZ)
{
    const float angDiff = wrapAngle(ang - layout.cirqueAngle);
    const float a = std::clamp(
        1.0f - std::fabs(angDiff) / layout.cirqueHalfWidth, 0.0f, 1.0f);
    if (a <= 0.0f)
        return 0.0f;

    const float warp = Noise::smooth(
        static_cast<float>(worldX) * 0.020f + 31.0f,
        static_cast<float>(worldZ) * 0.020f - 17.0f,
        static_cast<int>(layout.seed + 7221u));
    const float distW = dist + warp * 0.06f * layout.outerRadius;

    const float innerBand = smoothstep01(
        (distW - layout.cirqueInner) / std::max(1.0f, 0.10f * layout.outerRadius));
    const float outerBand = smoothstep01(
        (layout.cirqueOuter - distW) / std::max(1.0f, 0.16f * layout.outerRadius));
    if (innerBand <= 0.0f || outerBand <= 0.0f)
        return 0.0f;

    return smoothstep01(a) * innerBand * outerBand;
}

// Clustered boulder/outcrop field: coarse cluster cells spawn a compact group
// of 2-5 rounded rock mounds (one large main boulder plus smaller satellites).
// Around each boulder, thin radial crack lines are carved through the snow.
// Deterministic from the world column and layout so generation, mesher and
// block queries all agree.
void sampleFrostBoulders(const FrostLayout &layout, int worldX, int worldZ,
                         float &outHeight, float &outMask, float &outCrack)
{
    outHeight = 0.0f;
    outMask = 0.0f;
    outCrack = 0.0f;

    const float cellSize = std::max(8.0f,
        Setting::frostMountainBoulderClusterCellSize);
    const float invCell = 1.0f / cellSize;
    const uint32_t bseed = (layout.seed + 7410u) ^
        (static_cast<uint32_t>(layout.cellX) * 73856093u) ^
        (static_cast<uint32_t>(layout.cellZ) * 19349663u);
    const int cgx0 = static_cast<int>(
        std::floor(static_cast<float>(worldX) * invCell));
    const int cgz0 = static_cast<int>(
        std::floor(static_cast<float>(worldZ) * invCell));

    const float spread = Setting::frostMountainBoulderClusterSpread;
    const float maxRadius = Setting::frostMountainBoulderMaxRadius;
    const float crackReach = Setting::frostMountainBoulderCrackReach;
    const float clusterReach = spread + maxRadius * crackReach + 1.0f;
    const float px = static_cast<float>(worldX) + 0.5f;
    const float pz = static_cast<float>(worldZ) + 0.5f;

    const int minCount = std::max(1, Setting::frostMountainBoulderClusterMinCount);
    const int maxCount = std::max(minCount,
        Setting::frostMountainBoulderClusterMaxCount);

    for (int dz = -1; dz <= 1; ++dz)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int cgx = cgx0 + dx;
            const int cgz = cgz0 + dz;
            const uint32_t ch = hashFrostCoords(cgx, cgz, bseed + 11u);
            const float clusterChance =
                static_cast<float>(ch & 0xFFFFu) / 65536.0f;
            if (clusterChance >= Setting::frostMountainBoulderClusterChance)
                continue;
            const float jitterX =
                0.26f + 0.48f * static_cast<float>((ch >> 16) & 0xFFu) / 256.0f;
            const float jitterZ =
                0.26f + 0.48f * static_cast<float>((ch >> 24) & 0xFFu) / 256.0f;
            const float ccx = (static_cast<float>(cgx) + jitterX) * cellSize;
            const float ccz = (static_cast<float>(cgz) + jitterZ) * cellSize;
            if (std::fabs(px - ccx) > clusterReach ||
                std::fabs(pz - ccz) > clusterReach)
                continue;

            const uint32_t countHash =
                hashFrostCoords(cgx, cgz, bseed + 12u);
            const int count = minCount + static_cast<int>(
                countHash % static_cast<uint32_t>(maxCount - minCount + 1));

            for (int k = 0; k < count; ++k)
            {
                const uint32_t h1 = hashFrostCoords(
                    cgx * 37 + k * 101 + 1, cgz * 41 - k * 67 - 1,
                    bseed + 7413u);
                const uint32_t h2 = hashFrostCoords(
                    cgx * 53 - k * 71 - 1, cgz * 59 + k * 83 + 1,
                    bseed + 7414u);
                const float angle =
                    static_cast<float>(h1 & 0xFFFFu) * (6.28318530718f / 65536.0f);
                const float rad01 = static_cast<float>((h1 >> 16) & 0xFFu) / 256.0f;
                const float h01 = static_cast<float>((h1 >> 24) & 0xFFu) / 256.0f;
                const float dist01 = static_cast<float>(h2 & 0xFFu) / 256.0f;
                const float crackBase =
                    static_cast<float>((h2 >> 8) & 0xFFFFu) *
                        (6.28318530718f / 65536.0f);
                const int crackCount = 2 + static_cast<int>((h2 >> 24) & 0x03u);

                float radius;
                float height;
                if (k == 0)
                {
                    radius = Setting::frostMountainBoulderMinRadius +
                        (Setting::frostMountainBoulderMaxRadius -
                         Setting::frostMountainBoulderMinRadius) *
                            (0.55f + 0.45f * rad01);
                    height = Setting::frostMountainBoulderMinHeight +
                        (Setting::frostMountainBoulderMaxHeight -
                         Setting::frostMountainBoulderMinHeight) *
                            (0.55f + 0.45f * h01);
                }
                else
                {
                    radius = Setting::frostMountainBoulderMinRadius +
                        (Setting::frostMountainBoulderMaxRadius -
                         Setting::frostMountainBoulderMinRadius) *
                            rad01 * 0.85f;
                    height = Setting::frostMountainBoulderMinHeight +
                        (Setting::frostMountainBoulderMaxHeight -
                         Setting::frostMountainBoulderMinHeight) *
                            h01 * 0.85f;
                }
                height = std::min(
                    height, radius * Setting::frostMountainBoulderHeightToRadius);

                float offX = 0.0f;
                float offZ = 0.0f;
                if (k > 0)
                {
                    const float dist = spread * (0.25f + 0.75f * dist01);
                    offX = std::cos(angle) * dist;
                    offZ = std::sin(angle) * dist;
                }
                const float bdx = px - (ccx + offX);
                const float bdz = pz - (ccz + offZ);
                const float d2 = (bdx * bdx + bdz * bdz) / (radius * radius);

                if (d2 < 1.0f)
                {
                    const float prof = smoothstep01(1.0f - std::sqrt(d2));
                    const float h = height * prof;
                    if (h > outHeight)
                        outHeight = h;
                    if (prof > outMask)
                        outMask = prof;
                }

                const float d = std::sqrt(d2);
                if (d > 0.78f && d < crackReach)
                {
                    const float distWorld = d * radius;
                    const float startDist = radius * 0.78f;
                    const float endDist = radius * crackReach;
                    const float lenT = std::clamp(
                        (distWorld - startDist) /
                            std::max(0.01f, endDist - startDist),
                        0.0f, 1.0f);
                    const float lenFade = 1.0f - smoothstep01(lenT);
                    const float halfW = Setting::frostMountainBoulderCrackWidth *
                        (1.0f - 0.35f * lenT);
                    const float ang = std::atan2(bdz, bdx);
                    for (int j = 0; j < crackCount; ++j)
                    {
                        const float rayAng = crackBase +
                            static_cast<float>(j) *
                                (6.28318530718f / static_cast<float>(crackCount)) +
                            0.35f * std::sin(
                                (static_cast<float>(j) + 1.0f) * 2.7f +
                                crackBase * 3.1f);
                        const float da = wrapAngle(ang - rayAng);
                        float perp = std::fabs(distWorld * std::sin(da));
                        perp = std::fabs(perp +
                            0.35f * std::sin(distWorld * 0.85f +
                                             crackBase + static_cast<float>(j) * 1.7f));
                        if (perp >= halfW)
                            continue;
                        const float cross = smoothstep01(
                            1.0f - perp / std::max(0.05f, halfW));
                        const float crack = cross * lenFade;
                        if (crack > outCrack)
                            outCrack = crack;
                    }
                }
            }
        }
    }

    // Solid rock dominates any intersecting crack at the same column.
    if (outMask > 0.05f)
        outCrack = 0.0f;
}

BlockType frostBoulderSurfaceBlock(int wx, int wz, int topY, float boulder)
{
    const float d = frostDither(wx, topY, wz, 7331u);
    // Snow dusting on the low rim and a few flecks on the crown.
    if ((boulder < 0.24f && d > 0.62f) || d > 0.93f)
        return BlockType::Snow;
    if (d < 0.42f)
        return BlockType::Gneiss;
    if (d < 0.68f)
        return BlockType::Schist;
    if (d < 0.86f)
        return BlockType::Granite;
    if (d < 0.96f)
        return BlockType::FrostStone;
    return BlockType::SummitMarble;
}

BlockType frostBoulderVeneerBlock(int wx, int wz, int y, float boulder)
{
    const float d = frostDither(wx, y, wz, 7335u);
    if (boulder < 0.18f && d > 0.70f)
        return BlockType::Snow;
    if (d < 0.40f)
        return BlockType::Gneiss;
    if (d < 0.70f)
        return BlockType::Schist;
    if (d < 0.88f)
        return BlockType::Granite;
    return BlockType::FrostStone;
}

BlockType frostCrackSurfaceBlock(int wx, int wz, int topY, float crack)
{
    const float d = frostDither(wx, topY, wz, 7341u);
    // Exposed rock / blue ice seam inside the fractured snow.
    if (d < 0.38f)
        return BlockType::Gneiss;
    if (d < 0.62f)
        return BlockType::FrostStone;
    if (d < 0.82f)
        return BlockType::Ice;
    if (d < 0.92f)
        return BlockType::Schist;
    return BlockType::Snow;
}

BlockType frostCrackVeneerBlock(int wx, int wz, int y, float crack)
{
    const float d = frostDither(wx, y, wz, 7345u);
    if (d < 0.45f)
        return BlockType::FrostStone;
    if (d < 0.80f)
        return BlockType::Ice;
    return BlockType::Gneiss;
}

// Shared column mask + terrain height offset evaluation. applyCarve=false is
// used to probe the un-carved surface (lake level, spike anchoring reference).
void computeColumnMetrics(const FrostLayout &layout, int worldX, int worldZ,
                          float &outMask, float &outHeightOffset,
                          bool applyCarve = true,
                          float *outCirque = nullptr, float *outLake = nullptr,
                          float *outCanyon = nullptr,
                          float *outBoulder = nullptr,
                          float *outCrack = nullptr)
{
    if (outCirque)
        *outCirque = 0.0f;
    if (outLake)
        *outLake = 0.0f;
    if (outCanyon)
        *outCanyon = 0.0f;
    if (outBoulder)
        *outBoulder = 0.0f;
    if (outCrack)
        *outCrack = 0.0f;

    const float rawDx = static_cast<float>(worldX) - layout.centerX;
    const float rawDz = static_cast<float>(worldZ) - layout.centerZ;

    const float warpX = Noise::smooth(
        (worldX + 173.0f) * 0.0075f, (worldZ - 91.0f) * 0.0075f,
        static_cast<int>(layout.seed + 7202u));
    const float warpZ = Noise::smooth(
        (worldX - 311.0f) * 0.0075f, (worldZ + 77.0f) * 0.0075f,
        static_cast<int>(layout.seed + 7203u));
    const float shape = 0.5f + 0.5f * Noise::smooth(
        (worldX + 59.0f) * 0.010f, (worldZ - 211.0f) * 0.010f,
        static_cast<int>(layout.seed + 7204u));
    const float effOuter = layout.outerRadius * (0.88f + 0.20f * shape);

    const float dx = rawDx + warpX * Setting::frostMountainWarpStrength;
    const float dz = rawDz + warpZ * Setting::frostMountainWarpStrength;
    const float dist = std::sqrt(dx * dx + dz * dz);

    outMask = 0.0f;
    outHeightOffset = 0.0f;
    if (dist >= effOuter)
        return;

    // Wide, smooth transition band so the biome edge blends gradually.
    outMask = smoothstep01(
        (effOuter - dist) / std::max(1.0f, effOuter * Setting::frostMountainBlendWidth));

    float offset = peakUnionOffset(layout, rawDx, rawDz);

    const float ang = std::atan2(dz, dx);

    // ── Star arm + canyon shaping ──────────────────────────────────────────
    // Arms are equally spaced. cos(armAng) = +1 on an arm ridge, -1 in a
    // canyon centre.  armScore = 0 on ridge, 1 deep in canyon.
    const float armAng   = static_cast<float>(Setting::frostMountainArmCount) *
                           (ang - layout.armPhase);
    const float cosArm   = std::cos(armAng);
    const float armScore = (1.0f - cosArm) * 0.5f;

    // Smooth threshold so only the inner canyon band gets carved.
    const float halfW    = Setting::frostMountainCanyonWidth; // 0-1 fraction
    const float canyonT  = smoothstep01((armScore - (1.0f - halfW)) /
                                         std::max(0.01f, halfW));

    // Canyon fades toward the foot so the base fans out gently.
    const float radialFade = smoothstep01(
        (dist / effOuter - Setting::frostMountainCanyonRadialFade) /
        std::max(0.01f, 1.0f - Setting::frostMountainCanyonRadialFade));

    // Small noise warps the canyon edges so they read as natural gullies.
    const float canyonNoise = 0.5f + 0.5f * Noise::smooth(
        (worldX + 77.0f) * 0.014f, (worldZ - 213.0f) * 0.014f,
        static_cast<int>(layout.seed + 7250u));
    const float canyonMask = canyonT * (0.75f + 0.25f * canyonNoise) * radialFade;

    if (outCanyon)
        *outCanyon = canyonMask;

    // Arm ridge: columns on an arm get a small height bonus.
    const float armT         = 1.0f - armScore;
    const float armBonusFade = smoothstep01(dist / effOuter) *
                                smoothstep01(1.0f - dist / effOuter * 0.6f);
    offset += offset * Setting::frostMountainArmStrength * armT * armBonusFade;

    // Canyon carve: depress height between arms.
    if (applyCarve && canyonMask > 0.0f)
    {
        offset *= 1.0f - Setting::frostMountainCanyonDepth * canyonMask;
        if (offset < 0.0f)
            offset = 0.0f;
    }

    // Legacy material-only rock ribs (small additional texture shaping).
    float ridge = 0.0f;
    for (int k = 1; k <= layout.ridgeCount; ++k)
    {
        const float lobe = std::max(0.0f,
            std::cos(static_cast<float>(k) * ang * 0.50f + layout.phaseA));
        ridge = std::max(ridge, std::pow(lobe, 2.5f));
    }
    const float ridgeTaper = smoothstep01(
        (dist - 0.20f * effOuter) / std::max(1.0f, 0.45f * effOuter));
    const float ridgeFactor =
        1.0f + Setting::frostMountainRidgeStrength * ridge * ridgeTaper;

    const float envelope = smoothstep01(
        (effOuter - dist) / std::max(1.0f, effOuter * 0.34f));

    // Rugged micro-relief only where the massif actually rises.
    float rugged = 1.0f;
    if (offset > 1.0f)
    {
        const float rn = 1.0f - std::fabs(Noise::smooth(
            (worldX + 43.0f) * 0.021f, (worldZ - 127.0f) * 0.021f,
            static_cast<int>(layout.seed + 7205u)));
        const float detail = Noise::smooth(
            (worldX - 89.0f) * 0.052f, (worldZ + 193.0f) * 0.052f,
            static_cast<int>(layout.seed + 7206u));
        rugged = 0.86f + 0.26f * rn + 0.08f * detail;
    }

    // Shallow summit mouth bowl.
    if (dist < layout.mouthRadius)
    {
        const float bowl = smoothstep01(1.0f - dist / layout.mouthRadius);
        offset -= Setting::frostMountainMouthDepth * bowl;
        if (offset < 0.0f)
            offset = 0.0f;
    }

    // Cirque bowl carving + flat frozen-lake plane inside its floor. The
    // cirque carve applies smoothly across the whole bowl (not only inside the
    // lake threshold), otherwise the rim drops abruptly where the lake starts.
    const float cirque = cirqueMaskAt(layout, dist, ang, worldX, worldZ);
    if (outCirque)
        *outCirque = cirque;
    float lake = 0.0f;
    if (cirque > Setting::frostMountainLakeStart)
    {
        lake = smoothstep01(
            (cirque - Setting::frostMountainLakeStart) /
                std::max(0.05f, Setting::frostMountainLakeFull -
                                    Setting::frostMountainLakeStart));
    }
    if (applyCarve && cirque > 0.0f)
    {
        offset *= 1.0f - Setting::frostMountainCirqueCarve * cirque;
        if (lake > 0.0f)
            offset = offset * (1.0f - lake) + layout.lakeOffset * lake;
        if (offset < 0.0f)
            offset = 0.0f;
    }
    if (outLake)
        *outLake = lake;

    float finalOffset = offset * envelope * ridgeFactor * rugged;

    // Boulders emerge from the snowy mid/upper slopes and around the snow
    // line, never from the lake / cirque floor. Every gate fades smoothly so
    // boulders do not get sliced in half along hard altitude or cirque lines.
    if (applyCarve)
    {
        const float gateSpan = 15.0f;
        const float altitudeGate = smoothstep01(
            (finalOffset - (Setting::frostMountainBoulderMinOffset - gateSpan)) /
                gateSpan);
        const float maskGate = smoothstep01((outMask - 0.22f) / 0.22f);
        const float lakeGate = 1.0f - smoothstep01((lake - 0.04f) / 0.12f);
        const float cirqueGate = 1.0f - smoothstep01((cirque - 0.45f) / 0.18f);
        const float canyonGate = 1.0f - smoothstep01((canyonMask - 0.55f) / 0.20f);
        const float bGate = altitudeGate * maskGate * lakeGate *
                            cirqueGate * canyonGate;
        if (bGate > 0.0f)
        {
            float boulderH = 0.0f;
            float boulderM = 0.0f;
            float crackM = 0.0f;
            sampleFrostBoulders(layout, worldX, worldZ, boulderH, boulderM, crackM);
            if (boulderM > 0.0f)
            {
                finalOffset += boulderH * bGate;
                if (outBoulder)
                    *outBoulder = boulderM * bGate;
            }
            if (crackM > 0.0f)
            {
                finalOffset -= Setting::frostMountainBoulderCrackDepth *
                               crackM * bGate;
                if (finalOffset < 0.0f)
                    finalOffset = 0.0f;
                if (outCrack)
                    *outCrack = crackM * bGate;
            }
        }
    }

    outHeightOffset = finalOffset;
}

// Intersect a vertical voxel column with a slanted, tapering ice spike.
bool sampleFrostSpikeColumn(const FrostSpikeDef &spike,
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

FrostLayout buildLayout(int cellX, int cellZ, uint32_t seedBase)
{
    FrostLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashFrostFloat(cellX, cellZ, seedBase + salt);
    };

    // Cells touching the spawn area skip the rarity roll so a frost massif is
    // practically guaranteed within ~2 cells of the origin (still gated by the
    // volcanic-separation check below).
    const bool nearOrigin = std::abs(cellX) <= 1 && std::abs(cellZ) <= 1;
    if (cellRand(7101u) >= Setting::frostMountainSpawnChance && !nearOrigin)
        return layout;

    const float cellSize = Setting::frostMountainCellSize;
    const float cellMinX = static_cast<float>(cellX) * cellSize;
    const float cellMinZ = static_cast<float>(cellZ) * cellSize;
    const float baseX = (static_cast<float>(cellX) + 0.5f) * cellSize +
                        Setting::frostMountainCellPhase;
    const float baseZ = (static_cast<float>(cellZ) + 0.5f) * cellSize +
                        Setting::frostMountainCellPhase;

    auto rawHeightAt = [](int wx, int wz)
    {
        return sampleRawContinentHeight(wx, wz);
    };

    // Search only inside this macro cell. Earlier versions also probed a ring
    // around the world origin for every near-origin cell, which could place a
    // layout's centre several cells away from the cell that owns it. Such a
    // layout was then never found by sampleColumn() because it only checks the
    // 3x3 cells around the sampled column, so the massif "spawned" in logs but
    // was invisible in-game.
    const int grid = nearOrigin ? 4 : 2;
    const float inset = cellSize * (nearOrigin ? 0.04f : 0.16f);
    const float span = cellSize - 2.0f * inset;
    const float gridStep = span / static_cast<float>(2 * grid);

    int bestH = 0;
    int bestX = static_cast<int>(std::floor(baseX));
    int bestZ = static_cast<int>(std::floor(baseZ));
    float bestScore = -1.0e9f;

    for (int gx = -grid; gx <= grid; ++gx)
    {
        for (int gz = -grid; gz <= grid; ++gz)
        {
            const int wx = static_cast<int>(std::floor(
                cellMinX + inset + static_cast<float>(gx + grid) * gridStep));
            const int wz = static_cast<int>(std::floor(
                cellMinZ + inset + static_cast<float>(gz + grid) * gridStep));
            const int h = rawHeightAt(wx, wz);
            if (nearOrigin)
            {
                if (h <= 60)
                    continue;
                const float dist = std::sqrt(static_cast<float>(wx * wx + wz * wz));
                if (dist < 300.0f)
                    continue; // never bury the spawn point itself
                // Prefer a decent summit close to the spawn (~520 blocks)
                // over the absolute tallest one far away.
                const float score = static_cast<float>(h) -
                    300.0f * (std::fabs(dist - 520.0f) / 1000.0f);
                if (score > bestScore)
                {
                    bestScore = score;
                    bestH = h;
                    bestX = wx;
                    bestZ = wz;
                }
            }
            else if (h > bestH)
            {
                bestH = h;
                bestX = wx;
                bestZ = wz;
            }
        }
    }

    if (nearOrigin && bestScore <= -1.0e8f)
        return layout;

    // Uphill refinement intentionally skipped for the guaranteed cells: it
    // walks toward the tallest summit and would drag the massif away from the
    // proximity-biased anchor chosen above.
    int step = static_cast<int>(cellSize * 0.075f);
    for (int iteration = 0; !nearOrigin && iteration < 3 && step > 2; ++iteration)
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
                const int maxX = static_cast<int>(std::floor(cellMinX + cellSize - 16.0f));
                const int maxZ = static_cast<int>(std::floor(cellMinZ + cellSize - 16.0f));
                const int wx = std::clamp(bestX + dx * step,
                    static_cast<int>(std::ceil(cellMinX + 16.0f)), maxX);
                const int wz = std::clamp(bestZ + dz * step,
                    static_cast<int>(std::ceil(cellMinZ + 16.0f)), maxZ);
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

    // Frost mountains only grow on tall peaks — taller than volcanic. The
    // guaranteed near-origin cells fall back to the tallest local summit they
    // found so a massif always exists close to spawn; its own peak
    // union still makes it the tallest thing on the horizon.
    const float minHeight = Setting::frostMountainMinHeight -
        (nearOrigin ? 65.0f : 0.0f);
    const bool heightOk = static_cast<float>(bestH) >= minHeight ||
                          (nearOrigin && bestH > 60);
    if (!heightOk)
        return layout;

    // Keep frost massifs away from spawned volcanic mountains. Check the
    // actual chosen anchor (not the cell centre) and use a footprint-safe
    // separation near spawn so a frost peak still exists when volcanos ring
    // the origin (e.g. seed 2345), without the two footprints overlapping.
    const float separation = nearOrigin
        ? 1000.0f
        : Setting::frostMountainMinVolcanicSeparation;
    if (VolcanicMountain::hasSpawnedCenterNear(
            static_cast<float>(bestX), static_cast<float>(bestZ), separation))
        return layout;

    // Resolve radius before the placement checks because the surrounding-biome
    // ring test uses it.
    layout.outerRadius = Setting::frostMountainMinRadius +
        (Setting::frostMountainMaxRadius - Setting::frostMountainMinRadius) *
            cellRand(7102u);

    // Reject massifs anchored too close to the continent edge, or where the
    // continent is so rough/thin that the mountain foot would be cut by holes.
    // We use two independent checks:
    //   1. rawHeightAt probes in 8 directions at ~0.4× outerRadius.  Every
    //      probe must be above a decent floor so the foot stays solid.
    //   2. plateau (TerrainSampler) at the anchor and 4 cardinal probes to
    //      confirm the column is well inside the landmass, not on a thin rim.
    {
        const float probeD = Setting::frostMountainMaxRadius * 0.40f;
        const int probeXZ[8][2] = {
            {1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}
        };
        // Every surrounding probe must have rawHeight >= this value.
        // Near-origin massifs get a slightly lower floor so the guaranteed
        // spawn still works, but it still keeps the foot on solid ground.
        const int minProbeRawH = nearOrigin ? 90 : 110;
        for (auto &off : probeXZ)
        {
            const int px = bestX + static_cast<int>(off[0] * probeD);
            const int pz = bestZ + static_cast<int>(off[1] * probeD);
            if (rawHeightAt(px, pz) < minProbeRawH)
                return layout;
        }

        // Plateau depth check to ensure the anchor is well inland.
        const TerrainSample anchorTerrain = TerrainSampler::sample(bestX, bestZ);
        const float minPlateau = nearOrigin ? 0.58f : 0.68f;
        if (anchorTerrain.plateau < minPlateau)
            return layout;

        // Also sample 4 cardinal probes at 0.5× outerRadius.
        const float platProbeD = Setting::frostMountainMaxRadius * 0.50f;
        const int platOffsets[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
        for (auto &off : platOffsets)
        {
            const int px = bestX + static_cast<int>(off[0] * platProbeD);
            const int pz = bestZ + static_cast<int>(off[1] * platProbeD);
            const TerrainSample pt = TerrainSampler::sample(px, pz);
            const float minProbe = nearOrigin ? 0.40f : 0.52f;
            if (pt.plateau < minProbe)
                return layout;
        }

        // Frost massifs should be surrounded by Mountain or Plains, never by
        // Desert. Check the anchor plus two rings (mid-foot and just outside
        // the transition band) so the whole massif sits in an allowed setting.
        auto isDesertAt = [](int wx, int wz)
        {
            const TerrainSample terrain = TerrainSampler::sample(wx, wz);
            const float raw = (terrain.plateau - Setting::plateauThreshold) /
                              (1.0f - Setting::plateauThreshold);
            const float pRaw = std::clamp(raw, 0.0f, 1.0f);
            const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
            const ClimateSample climate = ClimateSampler::sample(wx, wz);
            const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);
            return BiomeManager::blendFamily(blend) == BiomeFamily::Desert;
        };
        if (isDesertAt(bestX, bestZ))
            return layout;
        const float ringDists[2] = {
            layout.outerRadius * 0.65f,
            layout.outerRadius * 1.15f
        };
        for (float ringD : ringDists)
        {
            for (int a = 0; a < 8; ++a)
            {
                const float ang = static_cast<float>(a) * 0.7853981634f;
                const int px = bestX + static_cast<int>(std::lround(std::cos(ang) * ringD));
                const int pz = bestZ + static_cast<int>(std::lround(std::sin(ang) * ringD));
                if (isDesertAt(px, pz))
                    return layout;
            }
        }
    }

    layout.spawned = true;
    layout.centerX = static_cast<float>(bestX);
    layout.centerZ = static_cast<float>(bestZ);
    // Coordinate log so the rare massif is easy to find in-world.
    std::printf("[FROST] massif spawned at %.0f, %.0f (base peak %d)\n",
                layout.centerX, layout.centerZ, bestH);
    layout.mouthRadius = layout.outerRadius *
        Setting::frostMountainMouthRadiusFactor;
    layout.phaseA = cellRand(7103u) * 6.28318530718f;
    layout.phaseB = cellRand(7104u) * 6.28318530718f;
    layout.armPhase = cellRand(7108u) * 6.28318530718f; // random rotation of star arms
    layout.spineAngle = cellRand(7109u) * 6.28318530718f;
    layout.spineCurve = (cellRand(7110u) - 0.5f) * 2.0f *
                        Setting::frostMountainSpineCurveFactor;
    layout.ridgeCount = std::clamp(Setting::frostMountainRidgeCount, 3, 8);

    // Cirque bowl on one random flank.
    layout.cirqueAngle = cellRand(7105u) * 6.28318530718f;
    layout.cirqueHalfWidth = Setting::frostMountainCirqueHalfWidth *
        (0.85f + 0.30f * cellRand(7106u));
    layout.cirqueInner = layout.outerRadius * Setting::frostMountainCirqueInnerFrac;
    layout.cirqueOuter = layout.outerRadius * Setting::frostMountainCirqueOuterFrac *
        (0.92f + 0.16f * cellRand(7107u));

    // Broad base dome + main cone + jagged multi-peak spine. The dome keeps
    // the foot long and soft, the central cone carries the snow summit, and
    // the stepping shoulders give a craggy alpine / Dragonspine silhouette.
    layout.peakCount = 0;
    layout.peaks[layout.peakCount++] = {
        0.0f, 0.0f,
        layout.outerRadius * Setting::frostMountainBaseDomeRadiusFactor,
        Setting::frostMountainBaseDomeHeight
    };
    layout.peaks[layout.peakCount++] = {
        0.0f, 0.0f,
        layout.outerRadius * Setting::frostMountainCentralPeakRadiusFactor,
        Setting::frostMountainCentralPeakHeight
    };

    {
        const int perSide = std::clamp(Setting::frostMountainSpinePeaksPerSide, 0, 4);
        const int denom = std::max(1, perSide - 1);
        const float sdx = std::cos(layout.spineAngle);
        const float sdz = std::sin(layout.spineAngle);
        const float pdx = -sdz;
        const float pdz = sdx;
        for (int side = -1; side <= 1; side += 2)
        {
            for (int k = 1; k <= perSide; ++k)
            {
                if (layout.peakCount >= kMaxFrostPeaks)
                    break;
                auto spineRand = [&](uint32_t salt)
                {
                    return hashFrostFloat(cellX * 23 + side * 11 + k * 31,
                                          cellZ * 19 - side * 13 - k * 37,
                                          seedBase + salt);
                };
                const float step = (perSide > 1)
                    ? static_cast<float>(k - 1) / static_cast<float>(denom)
                    : 0.0f;
                const float along = layout.outerRadius *
                    (Setting::frostMountainSpineMinOffsetFactor +
                     (Setting::frostMountainSpineMaxOffsetFactor -
                      Setting::frostMountainSpineMinOffsetFactor) *
                         (static_cast<float>(k) / static_cast<float>(perSide))) *
                    (0.88f + 0.24f * spineRand(7111u));
                const float bow = layout.outerRadius * layout.spineCurve *
                    (along / layout.outerRadius) * (along / layout.outerRadius);
                const float heightFactor =
                    (Setting::frostMountainSpineMaxHeightFactor -
                     (Setting::frostMountainSpineMaxHeightFactor -
                      Setting::frostMountainSpineMinHeightFactor) * step) *
                    (0.92f + 0.14f * spineRand(7112u));
                const float radiusFactor =
                    (Setting::frostMountainSpineMaxRadiusFactor -
                     (Setting::frostMountainSpineMaxRadiusFactor -
                      Setting::frostMountainSpineMinRadiusFactor) * step) *
                    (0.92f + 0.16f * spineRand(7113u));
                const float ox = sdx * side * along + pdx * bow;
                const float oz = sdz * side * along + pdz * bow;
                layout.peaks[layout.peakCount++] = {
                    ox, oz,
                    layout.outerRadius * radiusFactor,
                    Setting::frostMountainCentralPeakHeight * heightFactor
                };
            }
        }
    }

    // Randomized talus hills around the foot.
    {
        const int hillCount = Setting::frostMountainMinHills + static_cast<int>(
            std::floor(cellRand(7150u) * static_cast<float>(
                Setting::frostMountainMaxHills - Setting::frostMountainMinHills + 1)));
        for (int h = 0; h < hillCount && layout.peakCount < kMaxFrostPeaks; ++h)
        {
            auto hillRand = [&](uint32_t salt)
            {
                return hashFrostFloat(cellX * 37 + h * 61, cellZ * 29 - h * 43,
                                      seedBase + salt);
            };
            const float angle = hillRand(7151u) * 6.28318530718f;
            const float offset = layout.outerRadius *
                (Setting::frostMountainHillMinOffsetFactor +
                 (Setting::frostMountainHillMaxOffsetFactor -
                  Setting::frostMountainHillMinOffsetFactor) * hillRand(7152u));
            const float radius = layout.outerRadius *
                (Setting::frostMountainHillMinRadiusFactor +
                 (Setting::frostMountainHillMaxRadiusFactor -
                  Setting::frostMountainHillMinRadiusFactor) * hillRand(7153u));
            const float height = Setting::frostMountainHillMinHeight +
                (Setting::frostMountainHillMaxHeight -
                 Setting::frostMountainHillMinHeight) * hillRand(7154u);
            layout.peaks[layout.peakCount++] = {
                std::cos(angle) * offset, std::sin(angle) * offset, radius, height };
        }
    }

    // Frozen-lake level: probe the un-carved cirque centre and drop slightly
    // below it so the lake plane sits inside the bowl.
    {
        const float lakeX = layout.centerX + std::cos(layout.cirqueAngle) *
            (0.5f * (layout.cirqueInner + layout.cirqueOuter));
        const float lakeZ = layout.centerZ + std::sin(layout.cirqueAngle) *
            (0.5f * (layout.cirqueInner + layout.cirqueOuter));
        float probeMask = 0.0f;
        float probeOffset = 0.0f;
        computeColumnMetrics(layout, static_cast<int>(std::floor(lakeX)),
                              static_cast<int>(std::floor(lakeZ)),
                              probeMask, probeOffset, false);
        layout.lakeOffset = probeOffset * 0.92f;
    }

    // ── Ice spike placement ─────────────────────────────────────────────────
    auto addSpike = [&](float bx, float bz, float baseY, float lean,
                        float height, float baseRadius,
                        float dirAngle) -> bool
    {
        if (layout.spikeCount >= kMaxFrostSpikes)
            return false;
        FrostSpikeDef &spike = layout.spikes[layout.spikeCount++];
        spike.baseX = bx;
        spike.baseZ = bz;
        spike.baseY = baseY;
        spike.dirX = std::cos(dirAngle);
        spike.dirZ = std::sin(dirAngle);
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

    // Real (carved) frost surface height at an anchor point, or -1 outside.
    auto surfaceTopAt = [&](float bx, float bz) -> int
    {
        const int ax = static_cast<int>(std::floor(bx));
        const int az = static_cast<int>(std::floor(bz));
        const int rawTop = rawHeightAt(ax, az);
        if (rawTop <= 40)
            return -1;
        float mask = 0.0f;
        float offset = 0.0f;
        computeColumnMetrics(layout, ax, az, mask, offset);
        if (mask <= 0.15f)
            return -1;
        return applyHeightOffset(rawTop, offset);
    };

    auto heightMix = [&](float r)
    {
        return std::pow(std::clamp(r, 0.0f, 1.0f),
                        Setting::frostMountainSpikeHeightBias);
    };

    const float twoPi = 6.28318530718f;

    // Cluster at the cirque head: one giant, several medium, many small, all
    // leaning in random azimuth directions (never toward the summit).
    {
        const float headDist = layout.cirqueInner + 0.08f * layout.outerRadius;

        for (int k = 0; k < Setting::frostMountainGiantSpikeCount &&
             layout.spikeCount < kMaxFrostSpikes; ++k)
        {
            const float angle = layout.cirqueAngle +
                (cellRand(7160u) - 0.5f) * layout.cirqueHalfWidth * 0.6f;
            const float bx = layout.centerX + std::cos(angle) * headDist;
            const float bz = layout.centerZ + std::sin(angle) * headDist;
            const int surf = surfaceTopAt(bx, bz);
            if (surf <= 0)
                continue;
            const float height = Setting::frostMountainGiantSpikeMinHeight +
                (Setting::frostMountainGiantSpikeMaxHeight -
                 Setting::frostMountainGiantSpikeMinHeight) * heightMix(cellRand(7161u));
            const float radius = Setting::frostMountainGiantSpikeMinRadius +
                (Setting::frostMountainGiantSpikeMaxRadius -
                 Setting::frostMountainGiantSpikeMinRadius) * cellRand(7162u);
            const float lean = Setting::frostMountainSpikeMinLean +
                (Setting::frostMountainSpikeMaxLean -
                 Setting::frostMountainSpikeMinLean) * cellRand(7163u);
            addSpike(bx, bz, static_cast<float>(surf), lean, height, radius,
                     cellRand(7164u) * twoPi);
        }

        const int mediumCount = Setting::frostMountainMediumSpikeMinCount +
            static_cast<int>(std::floor(cellRand(7170u) *
                static_cast<float>(Setting::frostMountainMediumSpikeMaxCount -
                    Setting::frostMountainMediumSpikeMinCount + 1)));
        for (int k = 0; k < mediumCount && layout.spikeCount < kMaxFrostSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashFrostFloat(cellX * 17 + k * 31, cellZ * 13 - k * 47,
                                      seedBase + salt);
            };
            const float angle = layout.cirqueAngle +
                (spikeRand(7171u) - 0.5f) * layout.cirqueHalfWidth * 1.3f;
            const float dist = headDist + spikeRand(7172u) * 0.20f * layout.outerRadius;
            const float bx = layout.centerX + std::cos(angle) * dist;
            const float bz = layout.centerZ + std::sin(angle) * dist;
            if (isTooCloseToExistingSpike(bx, bz, 7.0f))
                continue;
            const int surf = surfaceTopAt(bx, bz);
            if (surf <= 0)
                continue;
            const float height = Setting::frostMountainMediumSpikeMinHeight +
                (Setting::frostMountainMediumSpikeMaxHeight -
                 Setting::frostMountainMediumSpikeMinHeight) * heightMix(spikeRand(7173u));
            const float radius = Setting::frostMountainMediumSpikeMinRadius +
                (Setting::frostMountainMediumSpikeMaxRadius -
                 Setting::frostMountainMediumSpikeMinRadius) * spikeRand(7174u);
            const float lean = Setting::frostMountainSpikeMinLean +
                (Setting::frostMountainSpikeMaxLean -
                 Setting::frostMountainSpikeMinLean) * spikeRand(7175u);
            addSpike(bx, bz, static_cast<float>(surf), lean, height, radius,
                     spikeRand(7176u) * twoPi);
        }

        const int smallCount = Setting::frostMountainSmallSpikeMinCount +
            static_cast<int>(std::floor(cellRand(7180u) *
                static_cast<float>(Setting::frostMountainSmallSpikeMaxCount -
                    Setting::frostMountainSmallSpikeMinCount + 1)));
        for (int k = 0; k < smallCount && layout.spikeCount < kMaxFrostSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashFrostFloat(cellX * 29 + k * 37, cellZ * 31 - k * 43,
                                      seedBase + salt);
            };
            const float angle = layout.cirqueAngle +
                (spikeRand(7181u) - 0.5f) * layout.cirqueHalfWidth * 1.8f;
            const float dist = headDist + spikeRand(7182u) * 0.45f * layout.outerRadius;
            const float bx = layout.centerX + std::cos(angle) * dist;
            const float bz = layout.centerZ + std::sin(angle) * dist;
            if (isTooCloseToExistingSpike(bx, bz, 4.0f))
                continue;
            const int surf = surfaceTopAt(bx, bz);
            if (surf <= 0)
                continue;
            const float height = Setting::frostMountainSmallSpikeMinHeight +
                (Setting::frostMountainSmallSpikeMaxHeight -
                 Setting::frostMountainSmallSpikeMinHeight) * heightMix(spikeRand(7183u));
            const float radius = Setting::frostMountainSmallSpikeMinRadius +
                (Setting::frostMountainSmallSpikeMaxRadius -
                 Setting::frostMountainSmallSpikeMinRadius) * spikeRand(7184u);
            const float lean = Setting::frostMountainSpikeMinLean +
                (Setting::frostMountainSpikeMaxLean -
                 Setting::frostMountainSpikeMinLean) * spikeRand(7185u);
            addSpike(bx, bz, static_cast<float>(surf), lean, height, radius,
                     spikeRand(7186u) * twoPi);
        }
    }

    // Serac rows along the broken glacier slope inside the cirque band.
    {
        const int seracCount = Setting::frostMountainSeracMinCount +
            static_cast<int>(std::floor(cellRand(7190u) *
                static_cast<float>(Setting::frostMountainSeracMaxCount -
                    Setting::frostMountainSeracMinCount + 1)));
        for (int k = 0; k < seracCount && layout.spikeCount < kMaxFrostSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashFrostFloat(cellX * 43 - k * 59, cellZ * 37 + k * 61,
                                      seedBase + salt);
            };
            const float angle = layout.cirqueAngle +
                (spikeRand(7191u) - 0.5f) * layout.cirqueHalfWidth * 1.6f;
            const float dist = layout.cirqueInner + 0.30f * layout.outerRadius +
                spikeRand(7192u) * 0.28f * layout.outerRadius;
            const float bx = layout.centerX + std::cos(angle) * dist;
            const float bz = layout.centerZ + std::sin(angle) * dist;
            if (isTooCloseToExistingSpike(bx, bz, 5.0f))
                continue;
            const int surf = surfaceTopAt(bx, bz);
            if (surf <= 0)
                continue;
            const float height = Setting::frostMountainSeracMinHeight +
                (Setting::frostMountainSeracMaxHeight -
                 Setting::frostMountainSeracMinHeight) * heightMix(spikeRand(7193u));
            const float radius = Setting::frostMountainSeracMinRadius +
                (Setting::frostMountainSeracMaxRadius -
                 Setting::frostMountainSeracMinRadius) * spikeRand(7194u);
            const float lean = Setting::frostMountainSpikeMinLean +
                (Setting::frostMountainSpikeMaxLean -
                 Setting::frostMountainSpikeMinLean) * spikeRand(7195u);
            addSpike(bx, bz, static_cast<float>(surf), lean, height, radius,
                     spikeRand(7196u) * twoPi);
        }
    }

    // Hanging icicles under overhanging shoulder cliffs (tip points down).
    {
        const int icicleCount = Setting::frostMountainIcicleMinCount +
            static_cast<int>(std::floor(cellRand(7200u) *
                static_cast<float>(Setting::frostMountainIcicleMaxCount -
                    Setting::frostMountainIcicleMinCount + 1)));
        for (int k = 0; k < icicleCount && layout.icicleCount < kMaxFrostIcicles; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashFrostFloat(cellX * 47 - k * 53, cellZ * 41 + k * 67,
                                      seedBase + salt);
            };
            const float angle = spikeRand(7201u) * twoPi;
            const float dist = layout.outerRadius *
                (0.52f + 0.33f * spikeRand(7202u));
            const float bx = layout.centerX + std::cos(angle) * dist;
            const float bz = layout.centerZ + std::sin(angle) * dist;
            const int surf = surfaceTopAt(bx, bz);
            if (surf <= 0)
                continue;
            const float height = Setting::frostMountainIcicleMinHeight +
                (Setting::frostMountainIcicleMaxHeight -
                 Setting::frostMountainIcicleMinHeight) * spikeRand(7203u);
            const float radius = Setting::frostMountainIcicleMinRadius +
                (Setting::frostMountainIcicleMaxRadius -
                 Setting::frostMountainIcicleMinRadius) * spikeRand(7204u);
            FrostIcicleDef &ic = layout.icicles[layout.icicleCount++];
            ic.baseX = bx;
            ic.baseZ = bz;
            ic.radius = radius;
            ic.topY = surf;
            ic.bottomY = std::max(2, surf - static_cast<int>(std::lround(height)));
        }
    }

    // A few small framing spikes in the foreground talus.
    {
        const int fgCount = Setting::frostMountainForegroundSpikeMinCount +
            static_cast<int>(std::floor(cellRand(7210u) *
                static_cast<float>(Setting::frostMountainForegroundSpikeMaxCount -
                    Setting::frostMountainForegroundSpikeMinCount + 1)));
        for (int k = 0; k < fgCount && layout.spikeCount < kMaxFrostSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashFrostFloat(cellX * 53 - k * 61, cellZ * 43 + k * 71,
                                      seedBase + salt);
            };
            const float angle = spikeRand(7211u) * twoPi;
            const float dist = layout.outerRadius * (0.86f + 0.24f * spikeRand(7212u));
            const float bx = layout.centerX + std::cos(angle) * dist;
            const float bz = layout.centerZ + std::sin(angle) * dist;
            if (isTooCloseToExistingSpike(bx, bz, 5.0f))
                continue;
            const int surf = surfaceTopAt(bx, bz);
            if (surf <= 0)
                continue;
            const float height = Setting::frostMountainForegroundSpikeMinHeight +
                (Setting::frostMountainForegroundSpikeMaxHeight -
                 Setting::frostMountainForegroundSpikeMinHeight) *
                    heightMix(spikeRand(7213u));
            const float radius = Setting::frostMountainForegroundSpikeMinRadius +
                (Setting::frostMountainForegroundSpikeMaxRadius -
                 Setting::frostMountainForegroundSpikeMinRadius) * spikeRand(7214u);
            const float lean = Setting::frostMountainSpikeMinLean +
                (Setting::frostMountainSpikeMaxLean -
                 Setting::frostMountainSpikeMinLean) * spikeRand(7215u);
            addSpike(bx, bz, static_cast<float>(surf), lean, height, radius,
                     spikeRand(7216u) * twoPi);
        }
    }

    // Outer talus spikes: sparse lone pillars scattered at the very foot of
    // the massif (0.90-1.18× outerRadius).  Always at least 2 so there is
    // always something at the base, never more than 5 so they stay sparse.
    {
        const int otCount = Setting::frostMountainOuterTalusSpikeMinCount +
            static_cast<int>(std::floor(cellRand(7220u) *
                static_cast<float>(Setting::frostMountainOuterTalusSpikeMaxCount -
                    Setting::frostMountainOuterTalusSpikeMinCount + 1)));
        int placed = 0;
        for (int k = 0; k < 32 && placed < otCount &&
             layout.spikeCount < kMaxFrostSpikes; ++k)
        {
            auto spikeRand = [&](uint32_t salt)
            {
                return hashFrostFloat(cellX * 59 - k * 67, cellZ * 47 + k * 73,
                                      seedBase + salt);
            };
            const float angle = spikeRand(7221u) * twoPi;
            const float dist = layout.outerRadius *
                (Setting::frostMountainOuterTalusMinDist +
                 (Setting::frostMountainOuterTalusMaxDist -
                  Setting::frostMountainOuterTalusMinDist) * spikeRand(7222u));
            const float bx = layout.centerX + std::cos(angle) * dist;
            const float bz = layout.centerZ + std::sin(angle) * dist;
            // Minimum separation is larger so the outer pillars feel isolated.
            if (isTooCloseToExistingSpike(bx, bz, 14.0f))
                continue;
            const int surf = surfaceTopAt(bx, bz);
            if (surf <= 0)
                continue;
            const float height = Setting::frostMountainOuterTalusSpikeMinHeight +
                (Setting::frostMountainOuterTalusSpikeMaxHeight -
                 Setting::frostMountainOuterTalusSpikeMinHeight) *
                    heightMix(spikeRand(7223u));
            const float radius = Setting::frostMountainOuterTalusSpikeMinRadius +
                (Setting::frostMountainOuterTalusSpikeMaxRadius -
                 Setting::frostMountainOuterTalusSpikeMinRadius) * spikeRand(7224u);
            const float lean = Setting::frostMountainSpikeMinLean +
                (Setting::frostMountainSpikeMaxLean -
                 Setting::frostMountainSpikeMinLean) * spikeRand(7225u);
            addSpike(bx, bz, static_cast<float>(surf), lean, height, radius,
                     spikeRand(7226u) * twoPi);
            ++placed;
        }
    }

    // Cache how far any spike/icicle can reach from the massif centre so
    // sampling columns outside the spike field can skip those loops entirely.
    float maxReach = 0.0f;
    for (int i = 0; i < layout.spikeCount; ++i)
    {
        const FrostSpikeDef &sp = layout.spikes[i];
        const float dx = sp.baseX - layout.centerX;
        const float dz = sp.baseZ - layout.centerZ;
        maxReach = std::max(maxReach, std::sqrt(dx * dx + dz * dz) + sp.boundRadius);
    }
    for (int i = 0; i < layout.icicleCount; ++i)
    {
        const FrostIcicleDef &ic = layout.icicles[i];
        const float dx = ic.baseX - layout.centerX;
        const float dz = ic.baseZ - layout.centerZ;
        maxReach = std::max(maxReach, std::sqrt(dx * dx + dz * dz) + ic.radius + 1.0f);
    }
    layout.spikeMaxReach = maxReach;

    return layout;
}

const FrostLayout &getLayout(int cellX, int cellZ, uint32_t seedBase)
{
    struct Entry
    {
        int cellX = 0;
        int cellZ = 0;
        uint32_t seed = 0;
        bool valid = false;
        FrostLayout layout{};
    };
    constexpr int kSets = 64;
    constexpr int kWays = 4;
    static thread_local Entry cache[kSets][kWays];
    static thread_local unsigned char nextWay[kSets];

    const uint32_t h = hashFrostCoords(cellX, cellZ, seedBase) ^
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

FrostColumnSample FrostMountain::sampleColumn(int worldX, int worldZ)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local FrostColumnSample cached{};
    if (worldX == cachedX && worldZ == cachedZ && cachedSeed == seedBase)
        return cached;

    cachedX = worldX;
    cachedZ = worldZ;
    cachedSeed = seedBase;
    cached = FrostColumnSample{};

    // Volcanic mountains always win where their footprints overlap.
    if (VolcanicMountain::isActiveAt(worldX, worldZ))
        return cached;

    const float cellSize = Setting::frostMountainCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));

    FrostSpikeSpan rawSpans[kMaxFrostSpikes + kMaxFrostIcicles];
    int rawCount = 0;

    // Check 3x3 macro cells so frost mountains never clip at cell borders.
    for (int dcz = -1; dcz <= 1; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const FrostLayout &layout = getLayout(baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;

            const float rawDx = static_cast<float>(worldX) - layout.centerX;
            const float rawDz = static_cast<float>(worldZ) - layout.centerZ;
            const float rawDist2 = rawDx * rawDx + rawDz * rawDz;
            // Exact upper bound: warped radial distance can grow at most by
            // warpStrength * sqrt(2), and the widest effective outer radius is
            // 1.08 * outerRadius (shape noise is 0..1).
            const float searchRadius = layout.outerRadius * 1.08f +
                Setting::frostMountainWarpStrength * 1.4143f + 1.0f;
            if (rawDist2 > searchRadius * searchRadius)
                continue;

            float mask = 0.0f;
            float heightOffset = 0.0f;
            float cirque = 0.0f;
            float lake = 0.0f;
            float canyon = 0.0f;
            float boulder = 0.0f;
            float crack = 0.0f;
            computeColumnMetrics(layout, worldX, worldZ, mask, heightOffset,
                                 true, &cirque, &lake, &canyon, &boulder, &crack);
            cached.mask = std::max(cached.mask, mask);
            cached.heightOffset = std::max(cached.heightOffset, heightOffset);
            cached.cirqueMask = std::max(cached.cirqueMask, cirque);
            cached.lakeMask = std::max(cached.lakeMask, lake);
            cached.canyonMask = std::max(cached.canyonMask, canyon);
            cached.boulderMask = std::max(cached.boulderMask, boulder);
            cached.crackMask = std::max(cached.crackMask, crack);

            if (rawDist2 <= layout.spikeMaxReach * layout.spikeMaxReach)
            {
                for (int k = 0; k < layout.spikeCount; ++k)
                {
                    const FrostSpikeDef &spike = layout.spikes[k];
                    const float sx = static_cast<float>(worldX) - spike.baseX;
                    const float sz = static_cast<float>(worldZ) - spike.baseZ;
                    if (sx * sx + sz * sz > spike.boundRadius * spike.boundRadius)
                        continue;
                    int topY = 0;
                    int bottomY = 0;
                    if (!sampleFrostSpikeColumn(spike, static_cast<float>(worldX),
                                                static_cast<float>(worldZ), topY, bottomY))
                        continue;
                    if (rawCount < kMaxFrostSpikes + kMaxFrostIcicles)
                        rawSpans[rawCount++] = {bottomY, topY, false};
                }

                for (int k = 0; k < layout.icicleCount; ++k)
                {
                    const FrostIcicleDef &ic = layout.icicles[k];
                    const float sx = static_cast<float>(worldX) - ic.baseX;
                    const float sz = static_cast<float>(worldZ) - ic.baseZ;
                    if (sx * sx + sz * sz > (ic.radius + 1.0f) * (ic.radius + 1.0f))
                        continue;
                    if (rawCount < kMaxFrostSpikes + kMaxFrostIcicles)
                        rawSpans[rawCount++] = {ic.bottomY, ic.topY, true};
                }
            }
        }
    }

    if (rawCount > 0)
    {
        std::sort(rawSpans, rawSpans + rawCount,
                 [](const FrostSpikeSpan &a, const FrostSpikeSpan &b)
                 {
                     return a.bottomY < b.bottomY ||
                            (a.bottomY == b.bottomY && a.topY < b.topY);
                 });
        for (int i = 0; i < rawCount; ++i)
        {
            const FrostSpikeSpan &s = rawSpans[i];
            if (cached.spikeSpanCount > 0)
            {
                FrostSpikeSpan &last = cached.spikeSpans[cached.spikeSpanCount - 1];
                if (s.bottomY <= last.topY + 1 && !last.tipDown && !s.tipDown)
                {
                    last.topY = std::max(last.topY, s.topY);
                    continue;
                }
            }
            if (cached.spikeSpanCount < kMaxFrostSpikeSpans)
            {
                cached.spikeSpans[cached.spikeSpanCount++] = s;
            }
            else
            {
                FrostSpikeSpan &last = cached.spikeSpans[kMaxFrostSpikeSpans - 1];
                last.topY = std::max(last.topY, s.topY);
            }
        }
    }

    return cached;
}

bool FrostMountain::mayCoverColumn(int worldX, int worldZ)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    const float cellSize = Setting::frostMountainCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));
    const float maxWarp = Setting::frostMountainWarpStrength * 1.4143f;

    for (int dcz = -1; dcz <= 1; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const FrostLayout &layout = getLayout(baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;
            const float dx = static_cast<float>(worldX) - layout.centerX;
            const float dz = static_cast<float>(worldZ) - layout.centerZ;
            // effOuter <= outerRadius * (0.88 + 0.20) = 1.08 * outerRadius.
            const float maxR = layout.outerRadius * 1.08f + maxWarp + 1.5f;
            if (dx * dx + dz * dz <= maxR * maxR)
                return true;
        }
    }
    return false;
}

bool FrostMountain::isActiveAt(int worldX, int worldZ)
{
    return mayCoverColumn(worldX, worldZ) && getMask(worldX, worldZ) > 0.0f;
}

float FrostMountain::getMask(int worldX, int worldZ)
{
    return sampleColumn(worldX, worldZ).mask;
}

int FrostMountain::applyTerrainHeight(int rawHeight,
                                      const FrostColumnSample &sample)
{
    if (sample.mask <= 0.0f)
        return rawHeight;
    return applyHeightOffset(rawHeight, sample.heightOffset);
}

BlockType FrostMountain::sampleSurfaceBlock(int worldX, int worldZ, int topY,
                                            float mask, float cirque, float lake,
                                            float canyon, float boulder,
                                            float crack)
{
    if (boulder > 0.05f)
        return frostBoulderSurfaceBlock(worldX, worldZ, topY, boulder);
    if (crack > 0.10f)
        return frostCrackSurfaceBlock(worldX, worldZ, topY, crack);
    if (mask <= 0.0f)
        return BlockType::Stone;
    if (mask >= 0.999f)
        return frostSurfaceCoreBlock(worldX, worldZ, topY, cirque, lake, canyon);

    const float roll = transitionRollCached<7315u>(worldX, worldZ);
    if (roll < mask)
        return frostSurfaceCoreBlock(worldX, worldZ, topY, cirque, lake, canyon);
    return neighborSurfaceBlock(worldX, worldZ, topY, topY);
}

BlockType FrostMountain::sampleVeneerBlock(int worldX, int worldZ, int y, int topY,
                                           float mask, float cirque, float lake,
                                           float canyon, float boulder,
                                           float crack)
{
    if (boulder > 0.05f)
        return frostBoulderVeneerBlock(worldX, worldZ, y, boulder);
    if (crack > 0.10f)
        return frostCrackVeneerBlock(worldX, worldZ, y, crack);
    if (mask <= 0.0f)
        return BlockType::Stone;
    if (mask >= 0.999f)
        return frostVeneerCoreBlock(worldX, worldZ, y, topY, cirque, lake, canyon);

    const float roll = transitionRollCached<7317u>(worldX, worldZ);
    if (roll < mask)
        return frostVeneerCoreBlock(worldX, worldZ, y, topY, cirque, lake, canyon);
    return neighborMiddleBlock(worldX, worldZ, y, topY);
}

BlockType FrostMountain::sampleBodyBlock(int worldX, int worldZ, int y, int topY,
                                         float mask, float cirque, float canyon)
{
    if (mask <= 0.0f)
        return BlockType::Stone;
    if (mask >= 0.999f)
        return frostCoreBlock(worldX, worldZ, y, topY, cirque, canyon);

    const float roll = transitionRollCached<7330u>(worldX, worldZ);
    if (roll < mask)
        return frostCoreBlock(worldX, worldZ, y, topY, cirque, canyon);
    return neighborBodyBlock(worldX, worldZ, y, topY);
}

BlockType FrostMountain::sampleSpikeBlock(int worldX, int worldZ, int y,
                                          const FrostSpikeSpan &span)
{
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const float roll = hashFrostFloat3D(worldX, y, worldZ, seed + 7340u);

    if (span.tipDown)
    {
        // Hanging icicle: sharp tip at the bottom, ice body, frost-stone root.
        if (y <= span.bottomY + 1)
            return BlockType::Ice;
        if (y >= span.topY - 1)
            return roll < 0.55f ? BlockType::FrostStone : BlockType::Ice;
        if (roll < 0.55f)
            return BlockType::Ice;
        if (roll < 0.75f)
            return BlockType::FrostStone;
        return BlockType::Ice;
    }

    // Grounded ice spike: sharp ice tip, snowy/frost-stone body, rock root.
    if (y >= span.topY)
        return BlockType::Ice;
    if (y == span.topY - 1 && roll < 0.60f)
        return BlockType::Ice;
    if (y <= span.bottomY + 2)
        return roll < 0.45f ? BlockType::FrostStone : BlockType::Gneiss;
    if (roll < 0.18f)
        return BlockType::Ice;
    if (roll < 0.34f)
        return BlockType::Snow;
    if (roll < 0.70f)
        return BlockType::FrostStone;
    if (roll < 0.80f)
        return BlockType::SummitMarble;
    return BlockType::Gneiss;
}

BlockType FrostMountain::sampleSolidBlock(int worldX, int worldZ, int y)
{
    const FrostColumnSample s = sampleColumn(worldX, worldZ);
    if (const FrostSpikeSpan *span = s.spikeSpanAt(y))
        return sampleSpikeBlock(worldX, worldZ, y, *span);
    if (s.mask > 0.0f)
    {
        // LOD wall generation queries the same column once per Y block.
        // Cache raw/frost surface height per column so terrain noise is not
        // re-sampled hundreds of times for one column.
        static thread_local int cachedX = std::numeric_limits<int>::min();
        static thread_local int cachedZ = std::numeric_limits<int>::min();
        static thread_local uint32_t cachedSeed = 0;
        static thread_local int cachedRawTop = 0;
        static thread_local int cachedFrostTop = 0;
        const uint32_t seed = static_cast<uint32_t>(Setting::seed);
        if (worldX != cachedX || worldZ != cachedZ || seed != cachedSeed)
        {
            cachedX = worldX;
            cachedZ = worldZ;
            cachedSeed = seed;
            const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
            cachedRawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
            cachedFrostTop = cachedRawTop > 0
                ? applyTerrainHeight(cachedRawTop, s)
                : 0;
        }
        if (cachedRawTop > 0)
        {
            const int frostTop = cachedFrostTop;
            if (y > frostTop)
                return BlockType::Air;
            if (y == frostTop)
            {
                if (s.boulderMask > 0.05f)
                    return frostBoulderSurfaceBlock(worldX, worldZ, frostTop,
                                                    s.boulderMask);
                if (s.crackMask > 0.10f)
                    return frostCrackSurfaceBlock(worldX, worldZ, frostTop,
                                                  s.crackMask);
                return frostSurfaceCoreBlock(worldX, worldZ, frostTop,
                                             s.cirqueMask, s.lakeMask, s.canyonMask);
            }
            if (y >= frostTop - 3)
            {
                if (s.boulderMask > 0.05f)
                    return frostBoulderVeneerBlock(worldX, worldZ, y, s.boulderMask);
                if (s.crackMask > 0.10f)
                    return frostCrackVeneerBlock(worldX, worldZ, y, s.crackMask);
                return frostVeneerCoreBlock(worldX, worldZ, y, frostTop,
                                             s.cirqueMask, s.lakeMask, s.canyonMask);
            }
            return frostCoreBlock(worldX, worldZ, y, frostTop, s.cirqueMask, s.canyonMask);
        }
    }
    return BlockType::Stone;
}
