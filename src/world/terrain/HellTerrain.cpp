#include "HellTerrain.h"

#include "../biome/hell/HellBiome.h"
#include "../noise/CellularNoise.h"
#include "../noise/FBMNoise.h"
#include "../noise/RidgeNoise.h"
#include "TerrainSampler.h"
#include "RockPalette.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

// Dressing hell/volcanic material dengan palet batu baru (skoria, belerang,
// membara) supaya voxel & LOD memilih material identik per posisi dunia.
static inline BlockType dressHellBlock(int worldX, int worldZ, int y, BlockType base)
{
    return RockPalette::hellBodyBlock(
        worldX, worldZ, y, base, RockPalette::bodyPatch(worldX, worldZ));
}
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

static HellLavaVeinBiome s_lavaVeinBiome;
static HellBasaltCragsBiome s_basaltCragsBiome;
static HellAshlandsBiome s_ashlandsBiome;
static HellPillarStoneBiome s_pillarStoneBiome;

namespace
{
constexpr float kRiverWarpScale = 0.0040f;
constexpr float kRiverWarpStrength = 95.0f;
constexpr float kContinentMargin = 0.12f;
constexpr float kContinentAvoidance = 190.0f;

struct RiverSample
{
    float falloff;
    float dist;
    float width;
    float pool;
    float hellMask;
    float continent;
    float plateau;
};

struct PillarColumnSample
{
    float mask = 0.0f;      // 0 = outside Pillar Stone biome, 0..1 = biome intensity
    int extraHeight = 0;    // blocks added above the normal hell floor
    bool crack = false;     // basalt crack, recessed 1 block on top and sides
    bool grassTop = false;  // summit column capped with Grass + Dirt
    bool spike = false;     // column belongs to a jagged base spike (hell rock)
    int spikeBottomOffset = 1; // lowest spike block above the local hell floor
    int pillarIndex = -1;   // selected pillar index for side-vein sampling
    float pillarCenterX = 0.0f;
    float pillarCenterZ = 0.0f;
    float pillarEffectiveRadius = 0.0f;
    float pillarRadialDist = 0.0f;
};

struct PillarDef
{
    float x = 0.0f;
    float z = 0.0f;
    float radius = 0.0f;
};

struct PillarSpikeDef
{
    float baseX = 0.0f;
    float baseZ = 0.0f;
    float dirX = 1.0f;
    float dirZ = 0.0f;
    float lean = 0.0f;
    float height = 0.0f;
    float baseRadius = 0.0f;
    float boundRadius = 0.0f;
};

constexpr int kMaxPillarSpikesPerPillar = 16;

struct PillarLayout
{
    int cellX = 0;
    int cellZ = 0;
    uint32_t seed = 0;
    bool spawned = false;
    bool valid = false;
    float centerX = 0.0f;
    float centerZ = 0.0f;
    float baseRadius = 0.0f;
    int pillarCount = 0;
    PillarDef pillars[16];
};

struct CrackPoint
{
    float x = 0.0f;
    float z = 0.0f;
};

using CrackPolygon = std::vector<CrackPoint>;

struct CrackSegment
{
    float ax = 0.0f;
    float az = 0.0f;
    float bx = 0.0f;
    float bz = 0.0f;
    float halfWidth = 0.0f;
    int order = 1;
};

struct PillarCrackNetwork
{
    bool built = false;
    std::vector<CrackSegment> segments;
};

inline uint32_t hashHellCoords(int x, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline float hashHellFloat(int x, int z, uint32_t seed)
{
    return static_cast<float>(hashHellCoords(x, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

inline uint32_t hashHellCoords3D(int x, int y, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(y) * 0x9e3779b1u) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline float hashHellFloat3D(int x, int y, int z, uint32_t seed)
{
    return static_cast<float>(hashHellCoords3D(x, y, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

// Cellular F1/F2 distances with the X lattice wrapping at periodU. Used to
// draw seamless branching veins around the cylindrical pillar wall.
static void periodicCellular2D(
    float u, float v, int periodU, uint32_t seed, float &outF1, float &outF2)
{
    const int ix = static_cast<int>(std::floor(u));
    const int iv = static_cast<int>(std::floor(v));
    float f1 = 1.0e9f;
    float f2 = 1.0e9f;
    for (int dz = -1; dz <= 1; ++dz)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int cx = ix + dx;
            const int cz = iv + dz;
            int wx = cx % periodU;
            if (wx < 0)
                wx += periodU;
            const float fx = static_cast<float>(cx) + 0.15f +
                0.70f * hashHellFloat(wx, cz, seed);
            const float fz = static_cast<float>(cz) + 0.15f +
                0.70f * hashHellFloat(wx, cz, seed + 7919u);
            const float ddx = fx - u;
            const float ddz = fz - v;
            const float d = std::sqrt(ddx * ddx + ddz * ddz);
            if (d < f1)
            {
                f2 = f1;
                f1 = d;
            }
            else if (d < f2)
            {
                f2 = d;
            }
        }
    }
    outF1 = f1;
    outF2 = f2;
}

// Branching basalt vein on the cylindrical wall: periodic Voronoi cell
// boundaries in (angle, y), domain-warped so veins travel sideways and split.
static bool isPillarSideVein(
    const PillarColumnSample &pillar, float worldX, float worldZ, int y)
{
    if (pillar.pillarIndex < 0)
        return false;
    const float dx = worldX - pillar.pillarCenterX;
    const float dz = worldZ - pillar.pillarCenterZ;
    if (dx * dx + dz * dz <= 1.0e-6f)
        return false;

    const float angle = std::atan2(dz, dx);
    const float cellsAround = static_cast<float>(Setting::hellPillarSideVeinCellsAround);
    const float u = ((angle + 3.1415926535f) / 6.28318530718f) * cellsAround;
    const float v = static_cast<float>(y) / Setting::hellPillarSideVeinCellHeight +
        static_cast<float>(pillar.pillarIndex) * 17.3f;
    const float ph = static_cast<float>(pillar.pillarIndex) * 1.618f;

    const float wu = u +
        0.55f * std::sin(v * 0.53f + angle * 2.0f + ph) +
        0.25f * std::sin(v * 1.37f - angle * 3.0f + ph * 1.7f);
    const float wv = v +
        0.60f * std::sin(angle * 3.0f + ph * 1.3f) +
        0.30f * std::sin(angle * 5.0f - v * 0.41f + ph);

    float f1 = 0.0f;
    float f2 = 0.0f;
    periodicCellular2D(
        wu, wv, Setting::hellPillarSideVeinCellsAround,
        static_cast<uint32_t>(Setting::seed) + 5601u +
            static_cast<uint32_t>(pillar.pillarIndex) * 97u,
        f1, f2);
    return (f2 - f1) <= Setting::hellPillarSideVeinWidth;
}

inline float smooth01(float value)
{
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float hellProvinceMask(float worldX, float worldZ)
{
    const float a = FBMNoise::generate(
        worldX, worldZ, 3, 0.5f, 0.00048f, Setting::seed + 4601);
    const float b = FBMNoise::generate(
        worldX + 4300.0f, worldZ - 2700.0f,
        2, 0.5f, 0.00112f, Setting::seed + 4602);
    const float field = (a * 0.72f + b * 0.28f) * 0.5f + 0.5f;
    return smooth01((field - 0.40f) / 0.22f);
}

inline float continentMaskFromTerrain(const TerrainSample &terrain)
{
    return smooth01(
        (terrain.plateau - (Setting::plateauThreshold - kContinentMargin)) /
        kContinentMargin);
}

inline float continentMask(float worldX, float worldZ)
{
    const TerrainSample terrain = TerrainSampler::sample(
        static_cast<int>(std::lround(worldX)),
        static_cast<int>(std::lround(worldZ)));
    return continentMaskFromTerrain(terrain);
}

// Plateau value of the outer continent foot contour (where the continent
// body first appears in ContinentTerrain::sampleHeightAt). Used to keep the
// sparse hell grass confined to the continent-foot <-> hell transition.
inline float continentFootPlateau()
{
    static const float footPlateau = []() {
        float lo = 0.0f;
        float hi = 1.0f;
        for (int i = 0; i < 24; ++i)
        {
            const float mid = (lo + hi) * 0.5f;
            const float smoothDepth = mid * mid * (3.0f - 2.0f * mid);
            if (smoothDepth < Setting::islandEdgeCutoff)
                lo = mid;
            else
                hi = mid;
        }
        const float raw = (lo + hi) * 0.5f;
        return Setting::plateauThreshold + raw * (1.0f - Setting::plateauThreshold);
    }();
    return footPlateau;
}

inline void warpRiverCoords(float worldX, float worldZ, float &outX, float &outZ)
{
    outX = worldX + FBMNoise::generate(
        worldX * kRiverWarpScale, worldZ * kRiverWarpScale,
        3, 0.5f, 0.5f, Setting::seed + 4101) * kRiverWarpStrength;
    outZ = worldZ + FBMNoise::generate(
        worldX * kRiverWarpScale + 311.0f,
        worldZ * kRiverWarpScale - 177.0f,
        3, 0.5f, 0.5f, Setting::seed + 4155) * kRiverWarpStrength;
}

inline float channelFalloff(float ridge, float bandWidth)
{
    const float t = std::clamp(
        (ridge - (1.0f - bandWidth)) / bandWidth, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

RiverSample sampleRiverNetwork(float worldX, float worldZ)
{
    static thread_local float cachedX = std::numeric_limits<float>::quiet_NaN();
    static thread_local float cachedZ = std::numeric_limits<float>::quiet_NaN();
    static thread_local RiverSample cached{};

    if (worldX == cachedX && worldZ == cachedZ)
        return cached;

    cachedX = worldX;
    cachedZ = worldZ;

    RiverSample sample{};
    sample.hellMask = hellProvinceMask(worldX, worldZ);
    const TerrainSample terrain = TerrainSampler::sample(
        static_cast<int>(std::lround(worldX)),
        static_cast<int>(std::lround(worldZ)));
    sample.plateau = terrain.plateau;
    const float continent = continentMaskFromTerrain(terrain);
    sample.continent = continent;

    float sampleX = worldX;
    float sampleZ = worldZ;
    if (continent > 0.002f)
    {
        constexpr float gradientStep = 28.0f;
        float gradientX = continentMask(worldX + gradientStep, worldZ) -
                          continentMask(worldX - gradientStep, worldZ);
        float gradientZ = continentMask(worldX, worldZ + gradientStep) -
                          continentMask(worldX, worldZ - gradientStep);
        const float length = std::sqrt(gradientX * gradientX + gradientZ * gradientZ);
        if (length > 1e-5f)
        {
            gradientX /= length;
            gradientZ /= length;
            const float push = kContinentAvoidance * continent;
            sampleX += gradientX * push;
            sampleZ += gradientZ * push;
        }
    }

    float wx = 0.0f;
    float wz = 0.0f;
    warpRiverCoords(sampleX, sampleZ, wx, wz);

    const float trunkRidge = RidgeNoise::generate(
        wx, wz, 2, 0.5f, 0.0038f, Setting::seed + 4201);
    const float branchRidge = RidgeNoise::generate(
        wx + 1200.0f, wz - 860.0f,
        3, 0.5f, 0.0079f, Setting::seed + 4301);
    const float creekRidge = RidgeNoise::generate(
        wx - 2400.0f, wz + 1580.0f,
        3, 0.5f, 0.0154f, Setting::seed + 4401);
    const float capRidge = RidgeNoise::generate(
        wx + 3900.0f, wz + 2250.0f,
        2, 0.5f, 0.0290f, Setting::seed + 4451);

    const float widthMod = 0.80f + 0.45f * (
        (FBMNoise::generate(worldX, worldZ, 2, 0.5f, 0.0012f,
                             Setting::seed + 4501) + 1.0f) * 0.5f);

    const float trunk = channelFalloff(trunkRidge, 0.20f);
    const float branch = channelFalloff(branchRidge, 0.16f);
    const float creek = channelFalloff(creekRidge, 0.12f);
    const float cap = channelFalloff(capRidge, 0.10f);

    float best = trunk;
    float bestWidth = 17.0f * widthMod;
    if (branch * 0.88f > best)
    {
        best = branch * 0.88f;
        bestWidth = 11.0f * widthMod;
    }
    if (creek * 0.70f > best)
    {
        best = creek * 0.70f;
        bestWidth = 7.0f * widthMod;
    }
    if (cap * 0.68f > best)
    {
        best = cap * 0.68f;
        bestWidth = 4.5f * widthMod;
    }

    sample.pool = std::clamp(
        trunk * branch * 1.1f + branch * creek * 0.7f,
        0.0f, 1.0f);
    const float rawFalloff = std::clamp(
        std::max(best, sample.pool * 0.85f), 0.0f, 1.0f);
    // The ridge network itself is the source of truth for river existence.
    // Province controls surrounding crust materials, but must not erase rivers.
    float falloff = rawFalloff;
    if (continent > 0.75f)
    {
        falloff *= smooth01((1.0f - continent) / 0.25f);
    }
    sample.falloff = std::clamp(
        falloff, 0.0f, 1.0f);
    sample.width = bestWidth;
    sample.dist = (1.0f - sample.falloff) * std::max(3.0f, sample.width);
    cached = sample;
    return cached;
}

// ── Hell Pillar Stone biome ────────────────────────────────────────────────
// A rare biome placed in coarse macro cells. Only broad/open hell provinces
// with no continent above are eligible; each macro cell rolls a percentage
// chance. Inside the region, one compact cluster of fat, tall stone pillars
// rises above the dynamic hell floor; only the tower footprint belongs to the
// biome (no circular halo/fringe mask).
static float computePillarMask(float worldX, float worldZ,
                               float centerX, float centerZ, float baseRadius)
{
    // Warped, lobed region shape so the biome edge is organic.
    const float warpX = FBMNoise::generate(
        worldX, worldZ, 2, 0.5f, 0.0075f, Setting::seed + 5120);
    const float warpZ = FBMNoise::generate(
        worldX + 1731.0f, worldZ - 947.0f, 2, 0.5f, 0.0075f, Setting::seed + 5121);
    const float dx = (worldX - centerX) + warpX * Setting::hellPillarWarpStrength;
    const float dz = (worldZ - centerZ) + warpZ * Setting::hellPillarWarpStrength;
    const float dist = std::sqrt(dx * dx + dz * dz);

    const float shapeNoise = FBMNoise::generate(
        worldX - 311.0f, worldZ + 733.0f, 2, 0.5f, 0.009f, Setting::seed + 5130) * 0.5f + 0.5f;
    const float effectiveRadius = baseRadius * (0.82f + 0.22f * shapeNoise);
    if (dist >= effectiveRadius)
        return 0.0f;

    // Eligibility: broad hell province (wide underworld) and no continent
    // overhead. Both fields come from the cached river sample.
    const RiverSample river = sampleRiverNetwork(worldX, worldZ);
    const float province = smooth01(
        (river.hellMask - Setting::hellPillarMinProvince) /
        Setting::hellPillarProvinceBlend);
    if (province <= 0.001f)
        return 0.0f;
    // Reject only where the continent body can actually exist overhead.
    const float footPlateau = continentFootPlateau();
    const float continentMargin = Setting::hellPillarContinentMargin;
    const float noContinent = 1.0f - smooth01(
        (river.plateau - (footPlateau - continentMargin)) / continentMargin);
    if (noContinent <= 0.001f)
        return 0.0f;

    const float edgeStart = effectiveRadius * 0.78f;
    const float radial = 1.0f - smooth01(
        (dist - edgeStart) / std::max(1.0f, effectiveRadius - edgeStart));
    const float raw = radial * province * noContinent;
    if (raw < 0.10f)
        return 0.0f;
    return (raw - 0.10f) / 0.90f;
}

// Builds the complete pillar cluster for one macro cell. Cached per cell so
// pillar positions never drift with per-column shape noise (which used to
// clip or pop pillars mid-footprint). Pillar footprints are verified to sit
// fully inside the biome core by testing their outer ring against the mask.
static PillarLayout buildPillarLayout(int cellX, int cellZ, uint32_t seedBase)
{
    PillarLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashHellFloat(cellX, cellZ, seedBase + salt);
    };

    // 1. Percentage spawn roll for this broad-hell macro cell.
    if (cellRand(5101) >= Setting::hellPillarSpawnChance)
        return layout;

    layout.spawned = true;
    const float cellSize = Setting::hellPillarCellSize;
    layout.centerX = (static_cast<float>(cellX) + 0.5f +
                      (cellRand(5102) - 0.5f) * 2.0f * Setting::hellPillarCenterJitter) * cellSize;
    layout.centerZ = (static_cast<float>(cellZ) + 0.5f +
                      (cellRand(5103) - 0.5f) * 2.0f * Setting::hellPillarCenterJitter) * cellSize;
    layout.baseRadius = Setting::hellPillarMinRadius +
        (Setting::hellPillarMaxRadius - Setting::hellPillarMinRadius) * cellRand(5104);

    // Macro cell must be spawned in broad/open hell with a real core.
    if (computePillarMask(layout.centerX, layout.centerZ,
                          layout.centerX, layout.centerZ, layout.baseRadius) <
        Setting::hellPillarCenterMinMask)
    {
        layout.spawned = false;
        return layout;
    }

    constexpr float kTwoPi = 6.28318530718f;
    auto pillarRand = [&](uint32_t baseSalt, int j)
    {
        return hashHellFloat(cellX + j * 131, cellZ - j * 57, seedBase + baseSalt);
    };
    auto layoutRand = [&](int attempt, int slot, int choose, uint32_t salt)
    {
        return hashHellFloat(cellX + attempt * 911 + slot * 131 + choose * 17,
                             cellZ - attempt * 577 - slot * 57 - choose * 29,
                             seedBase + salt);
    };

    const int countRange =
        Setting::hellPillarClusterMaxCount - Setting::hellPillarClusterMinCount + 1;
    const int pillarCount = Setting::hellPillarClusterMinCount +
        std::min(countRange - 1, static_cast<int>(cellRand(5301) * countRange));

    const float minSpacing = Setting::hellPillarMinSpacing;
    const float minSpacing2 = minSpacing * minSpacing;
    const float coreMargin = Setting::hellPillarCoreMask;
    const float cellMinX = static_cast<float>(cellX) * cellSize;
    const float cellMaxX = static_cast<float>(cellX + 1) * cellSize;
    const float cellMinZ = static_cast<float>(cellZ) * cellSize;
    const float cellMaxZ = static_cast<float>(cellZ + 1) * cellSize;

    auto footprintInsideCore = [&](float px, float pz, float radius)
    {
        const float testRadius = radius * 1.24f + 2.0f;
        float minMask = computePillarMask(px, pz, layout.centerX, layout.centerZ,
                                          layout.baseRadius);
        for (int k = 0; k < 8 && minMask >= coreMargin; ++k)
        {
            const float a = static_cast<float>(k) * (kTwoPi / 8.0f);
            minMask = std::min(minMask, computePillarMask(
                px + std::cos(a) * testRadius,
                pz + std::sin(a) * testRadius,
                layout.centerX, layout.centerZ, layout.baseRadius));
        }
        return minMask >= coreMargin;
    };

    // Mixed close/far scatter: each new pillar either tucks near an existing
    // one (100..140 blocks away) or is placed far from every existing pillar
    // (>=145 blocks), so clusters have both tight pairs and wide gaps.
    for (int attempt = 0; attempt < Setting::hellPillarPlacementAttempts; ++attempt)
    {
        PillarLayout candidate{};
        candidate.cellX = cellX;
        candidate.cellZ = cellZ;
        candidate.seed = seedBase;
        candidate.spawned = true;
        candidate.centerX = layout.centerX;
        candidate.centerZ = layout.centerZ;
        candidate.baseRadius = layout.baseRadius;
        candidate.pillarCount = pillarCount;

        const float placementRadius = Setting::hellPillarPlacementRadius *
            (0.97f + 0.03f * layoutRand(attempt, 0, 0, 5303));

        bool allPlaced = true;
        int placed = 0;
        for (int j = 0; j < pillarCount; ++j)
        {
            const float radius = Setting::hellPillarTowerMinRadius +
                (Setting::hellPillarTowerMaxRadius - Setting::hellPillarTowerMinRadius) *
                    (0.30f + 0.70f * std::sqrt(layoutRand(attempt, j, 0, 5330)));
            const float bounds = radius * 1.18f + 2.0f;
            const float closeMax = std::max(minSpacing, Setting::hellPillarCloseMaxDistance);
            const float farMin = std::max(minSpacing, Setting::hellPillarFarMinDistance);
            bool found = false;

            for (int t = 0; t < Setting::hellPillarPlacementTries; ++t)
            {
                float px = 0.0f;
                float pz = 0.0f;
                float requiredSpacing = minSpacing;
                const bool closeCandidate = placed > 0 &&
                    layoutRand(attempt, j, t, 5730) < Setting::hellPillarCloseChance;

                if (closeCandidate)
                {
                    const int anchor = std::min(placed - 1,
                        static_cast<int>(layoutRand(attempt, j, t, 5731) *
                                         static_cast<float>(placed)));
                    const float offsetAngle = layoutRand(attempt, j, t, 5732) * kTwoPi;
                    const float offsetDist = minSpacing +
                        layoutRand(attempt, j, t, 5733) * (closeMax - minSpacing);
                    px = candidate.pillars[anchor].x + std::cos(offsetAngle) * offsetDist;
                    pz = candidate.pillars[anchor].z + std::sin(offsetAngle) * offsetDist;
                    requiredSpacing = minSpacing;

                    const float cdx = px - layout.centerX;
                    const float cdz = pz - layout.centerZ;
                    if (cdx * cdx + cdz * cdz > placementRadius * placementRadius)
                        continue;
                }
                else
                {
                    const float angle = layoutRand(attempt, j, t, 5710) * kTwoPi;
                    const float dist = placementRadius *
                        std::sqrt(layoutRand(attempt, j, t, 5720));
                    px = layout.centerX + std::cos(angle) * dist;
                    pz = layout.centerZ + std::sin(angle) * dist;
                    requiredSpacing = farMin;
                }

                if (px - bounds < cellMinX || px + bounds > cellMaxX ||
                    pz - bounds < cellMinZ || pz + bounds > cellMaxZ)
                    continue;

                bool spaced = true;
                const float required2 = requiredSpacing * requiredSpacing;
                for (int p = 0; p < placed; ++p)
                {
                    const float dx = px - candidate.pillars[p].x;
                    const float dz = pz - candidate.pillars[p].z;
                    if (dx * dx + dz * dz < required2)
                    {
                        spaced = false;
                        break;
                    }
                }
                if (!spaced)
                    continue;

                if (!footprintInsideCore(px, pz, radius))
                    continue;

                candidate.pillars[j] = {px, pz, radius};
                placed = j + 1;
                found = true;
                break;
            }

            if (!found)
            {
                allPlaced = false;
                break;
            }
        }

        if (allPlaced)
        {
            candidate.valid = true;
            return candidate;
        }
    }

    // Could not fit a complete cluster; skip rather than spawn broken towers.
    layout.spawned = false;
    return layout;
}

static float crackPolygonSignedArea(const CrackPolygon &poly)
{
    if (poly.size() < 3)
        return 0.0f;
    float area = 0.0f;
    for (size_t i = 0; i < poly.size(); ++i)
    {
        const CrackPoint &a = poly[i];
        const CrackPoint &b = poly[(i + 1) % poly.size()];
        area += a.x * b.z - b.x * a.z;
    }
    return area * 0.5f;
}

static bool crackPointInsidePolygon(const CrackPolygon &poly, float x, float z)
{
    if (poly.size() < 3)
        return false;
    const float area = crackPolygonSignedArea(poly);
    const float sign = area >= 0.0f ? 1.0f : -1.0f;
    for (size_t i = 0; i < poly.size(); ++i)
    {
        const CrackPoint &a = poly[i];
        const CrackPoint &b = poly[(i + 1) % poly.size()];
        const float cross =
            (b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x);
        if (cross * sign < -1.0e-4f)
            return false;
    }
    return true;
}

static CrackPolygon clipCrackPolygonHalfPlane(
    const CrackPolygon &poly, float nx, float nz, float c)
{
    CrackPolygon out;
    if (poly.empty())
        return out;
    out.reserve(poly.size() + 1);
    for (size_t i = 0; i < poly.size(); ++i)
    {
        const CrackPoint &a = poly[i];
        const CrackPoint &b = poly[(i + 1) % poly.size()];
        const float da = a.x * nx + a.z * nz - c;
        const float db = b.x * nx + b.z * nz - c;
        const bool inA = da <= 0.0f;
        const bool inB = db <= 0.0f;
        if (inA)
            out.push_back(a);
        if (inA != inB)
        {
            const float denom = da - db;
            if (std::fabs(denom) > 1.0e-12f)
            {
                const float t = da / denom;
                out.push_back({
                    a.x + (b.x - a.x) * t,
                    a.z + (b.z - a.z) * t
                });
            }
        }
    }

    if (out.size() > 1)
    {
        CrackPolygon cleaned;
        cleaned.reserve(out.size());
        for (const CrackPoint &p : out)
        {
            if (!cleaned.empty())
            {
                const CrackPoint &q = cleaned.back();
                const float dx = p.x - q.x;
                const float dz = p.z - q.z;
                if (dx * dx + dz * dz <= 1.0e-8f)
                    continue;
            }
            cleaned.push_back(p);
        }
        if (cleaned.size() > 1)
        {
            const CrackPoint &first = cleaned.front();
            const CrackPoint &last = cleaned.back();
            const float dx = first.x - last.x;
            const float dz = first.z - last.z;
            if (dx * dx + dz * dz <= 1.0e-8f)
                cleaned.pop_back();
        }
        out.swap(cleaned);
    }
    return out;
}

static void computeCrackVoronoiCells(
    const CrackPolygon &domain,
    const std::vector<CrackPoint> &seeds,
    std::vector<CrackPolygon> &cells)
{
    cells.clear();
    if (seeds.empty())
    {
        cells.push_back(domain);
        return;
    }

    for (size_t i = 0; i < seeds.size(); ++i)
    {
        CrackPolygon cell = domain;
        const CrackPoint &si = seeds[i];
        const float si2 = si.x * si.x + si.z * si.z;
        for (size_t j = 0; j < seeds.size(); ++j)
        {
            if (i == j)
                continue;
            const CrackPoint &sj = seeds[j];
            const float nx = sj.x - si.x;
            const float nz = sj.z - si.z;
            if (nx * nx + nz * nz <= 1.0e-10f)
                continue;
            const float c =
                (sj.x * sj.x + sj.z * sj.z - si2) * 0.5f;
            cell = clipCrackPolygonHalfPlane(cell, nx, nz, c);
            if (cell.size() < 3)
                break;
        }
        if (cell.size() >= 3 &&
            std::fabs(crackPolygonSignedArea(cell)) > 1.0e-4f)
        {
            cells.push_back(std::move(cell));
        }
    }
}

static float distancePointSegmentSq(
    float px, float pz, float ax, float az, float bx, float bz)
{
    const float vx = bx - ax;
    const float vz = bz - az;
    const float len2 = vx * vx + vz * vz;
    if (len2 <= 1.0e-12f)
    {
        const float dx = px - ax;
        const float dz = pz - az;
        return dx * dx + dz * dz;
    }
    const float t = std::clamp(
        ((px - ax) * vx + (pz - az) * vz) / len2, 0.0f, 1.0f);
    const float qx = ax + vx * t;
    const float qz = az + vz * t;
    const float dx = px - qx;
    const float dz = pz - qz;
    return dx * dx + dz * dz;
}

static bool crackEdgeOnPolygonBoundary(
    const CrackPoint &a, const CrackPoint &b, const CrackPolygon &poly)
{
    if (poly.size() < 2)
        return false;
    const float mx = (a.x + b.x) * 0.5f;
    const float mz = (a.z + b.z) * 0.5f;
    for (size_t i = 0; i < poly.size(); ++i)
    {
        const CrackPoint &p = poly[i];
        const CrackPoint &q = poly[(i + 1) % poly.size()];
        if (distancePointSegmentSq(mx, mz, p.x, p.z, q.x, q.z) <= 4.0e-4f)
            return true;
    }
    return false;
}

static uint64_t crackEdgeKey(const CrackPoint &a, const CrackPoint &b)
{
    auto quantize = [](float value)
    {
        return static_cast<uint32_t>(
            std::clamp(static_cast<int>(std::lround(value * 32.0f)) + 16384,
                       0, 32767));
    };
    uint32_t ax = quantize(a.x);
    uint32_t az = quantize(a.z);
    uint32_t bx = quantize(b.x);
    uint32_t bz = quantize(b.z);
    if (ax > bx || (ax == bx && az > bz))
    {
        std::swap(ax, bx);
        std::swap(az, bz);
    }
    return static_cast<uint64_t>(ax) |
           (static_cast<uint64_t>(az) << 16) |
           (static_cast<uint64_t>(bx) << 32) |
           (static_cast<uint64_t>(bz) << 48);
}

static std::vector<CrackPoint> generateCrackSeedsInPolygon(
    const CrackPolygon &domain, float expectedCount, uint32_t &rng)
{
    std::vector<CrackPoint> points;
    const int target = std::max(1, static_cast<int>(std::lround(expectedCount)));
    points.reserve(static_cast<size_t>(target));
    if (domain.empty())
        return points;

    float minX = domain[0].x;
    float maxX = domain[0].x;
    float minZ = domain[0].z;
    float maxZ = domain[0].z;
    for (const CrackPoint &p : domain)
    {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minZ = std::min(minZ, p.z);
        maxZ = std::max(maxZ, p.z);
    }

    auto next01 = [&rng]()
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(rng >> 8) * (1.0f / 16777216.0f);
    };

    const int maxAttempts = target * 128;
    for (int attempt = 0;
         attempt < maxAttempts && static_cast<int>(points.size()) < target;
         ++attempt)
    {
        const float x = minX + (maxX - minX) * next01();
        const float z = minZ + (maxZ - minZ) * next01();
        if (crackPointInsidePolygon(domain, x, z))
            points.push_back({x, z});
    }
    return points;
}

// Implements the recursive Voronoi desiccation-crack algorithm:
//   RecursiveVoronoi(iteration, points, outerVertices):
//     build Voronoi partition inside outerVertices using the seeds of this
//     order; emit its internal edges as cracks; recurse into every cell with
//     the denser seed list of the next order.
// Each recursive cell is clipped by its parent boundaries, so secondary and
// tertiary cracks terminate on higher-order cracks as T-junctions.
static void partitionRecursiveVoronoiCracks(
    const CrackPolygon &parentCell,
    int iteration,
    int maxIterations,
    const std::vector<std::vector<CrackPoint>> &levelSeeds,
    std::unordered_set<uint64_t> &seenEdges,
    std::vector<CrackSegment> &segments)
{
    if (iteration > maxIterations || parentCell.size() < 3)
        return;
    if (std::fabs(crackPolygonSignedArea(parentCell)) < 0.25f)
        return;

    std::vector<CrackPoint> localSeeds;
    if (iteration >= 1 && iteration <= static_cast<int>(levelSeeds.size()))
    {
        for (const CrackPoint &p : levelSeeds[iteration - 1])
        {
            if (crackPointInsidePolygon(parentCell, p.x, p.z))
                localSeeds.push_back(p);
        }
    }

    std::vector<CrackPolygon> cells;
    computeCrackVoronoiCells(parentCell, localSeeds, cells);
    if (cells.empty())
        return;

    const float relativeWidth = std::max(
        0.20f,
        1.0f - Setting::hellPillarCrackOrderWidthStep *
                   static_cast<float>(iteration - 1));
    const float halfWidth =
        Setting::hellPillarCrackPrimaryHalfWidth * relativeWidth;

    for (const CrackPolygon &cell : cells)
    {
        if (cell.size() < 3)
            continue;
        for (size_t i = 0; i < cell.size(); ++i)
        {
            const CrackPoint &a = cell[i];
            const CrackPoint &b = cell[(i + 1) % cell.size()];
            const float ex = b.x - a.x;
            const float ez = b.z - a.z;
            if (ex * ex + ez * ez < 0.04f)
                continue;
            if (crackEdgeOnPolygonBoundary(a, b, parentCell))
                continue;
            const uint64_t key = crackEdgeKey(a, b);
            if (!seenEdges.insert(key).second)
                continue;
            segments.push_back({
                a.x, a.z, b.x, b.z, halfWidth, iteration
            });
        }
    }

    if (iteration >= maxIterations)
        return;
    for (const CrackPolygon &cell : cells)
    {
        partitionRecursiveVoronoiCracks(
            cell, iteration + 1, maxIterations,
            levelSeeds, seenEdges, segments);
    }
}

static PillarCrackNetwork buildPillarCrackNetwork(
    const PillarDef &pillar, int cellX, int cellZ, int pillarIndex,
    uint32_t seedBase)
{
    PillarCrackNetwork network;
    const uint32_t pillarSeed = hashHellCoords(
        cellX * 131 + pillarIndex * 977,
        cellZ * 57 - pillarIndex * 613,
        seedBase + 5400u);

    constexpr int kDomainSides = 28;
    constexpr float kTwoPi = 6.28318530718f;
    const float domainRadius =
        pillar.radius * Setting::hellPillarCrackDomainScale + 1.5f;
    const float rotation = hashHellFloat(
        cellX + pillarIndex * 37,
        cellZ - pillarIndex * 91,
        seedBase + 5401u) * kTwoPi;

    CrackPolygon domain;
    domain.reserve(kDomainSides);
    for (int k = 0; k < kDomainSides; ++k)
    {
        const float angle =
            rotation + static_cast<float>(k) *
                           (kTwoPi / static_cast<float>(kDomainSides));
        domain.push_back({
            std::cos(angle) * domainRadius,
            std::sin(angle) * domainRadius
        });
    }

    const float domainArea = std::fabs(crackPolygonSignedArea(domain));
    const int iterations = std::max(1, Setting::hellPillarCrackIterations);
    std::vector<std::vector<CrackPoint>> levelSeeds(
        static_cast<size_t>(iterations));

    uint32_t rng = pillarSeed | 1u;
    float density = Setting::hellPillarCrackPrimaryDensity;
    for (int level = 0; level < iterations; ++level)
    {
        levelSeeds[level] = generateCrackSeedsInPolygon(
            domain, density * domainArea, rng);
        density *= Setting::hellPillarCrackDensityMultiplier;
    }

    std::unordered_set<uint64_t> seenEdges;
    seenEdges.reserve(256);
    partitionRecursiveVoronoiCracks(
        domain, 1, iterations, levelSeeds, seenEdges, network.segments);
    network.built = true;
    return network;
}

struct PillarCrackHit
{
    int order = 0;
};

// True when the crack segment crosses the unit cell centered at (cx, cz).
// Used in addition to the distance width so thin cracks never break into
// dotted gaps when they run diagonally across the voxel grid.
static bool crackSegmentHitsCell(
    float ax, float az, float bx, float bz, float cx, float cz)
{
    const float minX = cx - 0.5f;
    const float maxX = cx + 0.5f;
    const float minZ = cz - 0.5f;
    const float maxZ = cz + 0.5f;
    const float segX = bx - ax;
    const float segZ = bz - az;
    float t0 = 0.0f;
    float t1 = 1.0f;

    auto clipAxis = [&](float p, float q) -> bool
    {
        if (std::fabs(p) <= 1.0e-9f)
            return q >= 0.0f;
        const float r = q / p;
        if (p < 0.0f)
        {
            if (r > t1)
                return false;
            if (r > t0)
                t0 = r;
        }
        else
        {
            if (r < t0)
                return false;
            if (r < t1)
                t1 = r;
        }
        return true;
    };

    return clipAxis(-segX, ax - minX) &&
           clipAxis(segX, maxX - ax) &&
           clipAxis(-segZ, az - minZ) &&
           clipAxis(segZ, maxZ - az) &&
           t0 <= t1;
}

// Warp world-space query coordinates with fractal noise so straight Voronoi
// edges become jagged fracture lines. The warp is continuous, so junctions
// remain connected across segments and pillars.
static PillarCrackHit evaluatePillarCrack(
    const PillarCrackNetwork &network, float worldX, float worldZ,
    float dx, float dz)
{
    const float warpX =
        FBMNoise::generate(
            worldX, worldZ, 2, 0.55f,
            Setting::hellPillarCrackWarpScale,
            Setting::seed + 5407) * Setting::hellPillarCrackWarpAmplitude +
        FBMNoise::generate(
            worldX + 137.0f, worldZ - 91.0f, 2, 0.5f,
            Setting::hellPillarCrackWarpDetailScale,
            Setting::seed + 5408) * Setting::hellPillarCrackWarpDetailAmplitude;
    const float warpZ =
        FBMNoise::generate(
            worldX + 311.0f, worldZ + 173.0f, 2, 0.55f,
            Setting::hellPillarCrackWarpScale,
            Setting::seed + 5409) * Setting::hellPillarCrackWarpAmplitude +
        FBMNoise::generate(
            worldX - 59.0f, worldZ + 223.0f, 2, 0.5f,
            Setting::hellPillarCrackWarpDetailScale,
            Setting::seed + 5410) * Setting::hellPillarCrackWarpDetailAmplitude;

    const float wx = dx + warpX;
    const float wz = dz + warpZ;

    PillarCrackHit hit;
    float bestRatioSq = 1.0e9f;
    for (const CrackSegment &segment : network.segments)
    {
        const float distSq = distancePointSegmentSq(
            wx, wz, segment.ax, segment.az, segment.bx, segment.bz);
        const float invWidth = 1.0f / std::max(0.01f, segment.halfWidth);
        const float ratioSq = distSq * invWidth * invWidth;
        const bool onSegment = ratioSq <= 1.0f ||
            crackSegmentHitsCell(
                segment.ax, segment.az, segment.bx, segment.bz, wx, wz);
        if (onSegment && ratioSq < bestRatioSq)
        {
            bestRatioSq = ratioSq;
            hit.order = segment.order;
        }
    }
    return hit;
}

static float estimatePillarSummitExtra(
    const PillarDef &pillar, int j, int cellX, int cellZ,
    uint32_t seedBase, float clusterHeightBias)
{
    auto pillarRand = [&](uint32_t baseSalt)
    {
        return hashHellFloat(cellX + j * 131, cellZ - j * 57, seedBase + baseSalt);
    };
    const float heightRank = std::pow(
        std::clamp(pillarRand(5350), 0.0f, 1.0f), 1.15f);
    const float ledgeLevels = Setting::hellPillarLedgeMinLevels +
        (Setting::hellPillarLedgeMaxLevels - Setting::hellPillarLedgeMinLevels) *
            pillarRand(5370);
    const float ledgeStep = Setting::hellPillarLedgeMinStep +
        (Setting::hellPillarLedgeMaxStep - Setting::hellPillarLedgeMinStep) *
            pillarRand(5371);
    const float towerFloor =
        static_cast<float>(Setting::hellPillarMinHeight) + ledgeLevels * ledgeStep;
    const float towerCeil =
        std::max(towerFloor, static_cast<float>(Setting::hellPillarMaxHeight));
    const float scaledHeight =
        (towerFloor + (towerCeil - towerFloor) * heightRank) * clusterHeightBias;
    const float broad = FBMNoise::generate(
        pillar.x - 67.0f + pillar.x * 0.53f,
        pillar.z + 91.0f - pillar.z * 0.47f,
        2, 0.5f, 0.022f, Setting::seed + 5192 + j * 13) * 0.5f + 0.5f;
    const float topNoise = FBMNoise::generate(
        pillar.x + 13.0f, pillar.z - 7.0f, 3, 0.55f, 0.065f,
        Setting::seed + 5190 + j * 17);
    const float topRidge = RidgeNoise::generate(
        pillar.x - 9.0f, pillar.z + 5.0f, 2, 0.5f, 0.04f,
        Setting::seed + 5191 + j * 19);
    const float topDetail =
        (topNoise * Setting::hellPillarTopRoughness +
         (topRidge - 0.35f) * Setting::hellPillarTopRoughness);
    return scaledHeight * (0.88f + 0.22f * broad) + topDetail;
}

// Intersect a vertical voxel column with one slanted, tapering rock spike.
// The spike is a right circular cone whose base circle (radius R) sits on the
// hell floor at (baseX, baseZ) and whose axis leans along (dirX, dirZ) by
// `lean` blocks horizontally per block of height.  A vertical line can cut
// the cone in a floating interval, which gives the overhanging, needle-like
// silhouette seen in the reference instead of a plain vertical pyramid.
static bool samplePillarSpikeColumn(const PillarSpikeDef &spike,
                                    float worldX, float worldZ,
                                    int &outTopOffset, int &outBottomOffset)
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

    // sqrt((s - lam*t)^2 + w^2) <= R - k*t  for t in [0, H].
    // Squaring is equivalent here because R - k*t >= 0 on [0, H].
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

    // Block row k (above the local floor) spans roughly t in [k-1, k].
    const int bottomOffset = std::max(1, static_cast<int>(std::ceil(tMin)));
    const int topOffset = static_cast<int>(std::floor(tMax + 1.0e-3f));
    if (topOffset < bottomOffset || topOffset <= 0)
        return false;

    outTopOffset = topOffset;
    outBottomOffset = bottomOffset;
    return true;
}

PillarColumnSample samplePillarColumn(float worldX, float worldZ)
{
    static thread_local float cachedX = std::numeric_limits<float>::quiet_NaN();
    static thread_local float cachedZ = std::numeric_limits<float>::quiet_NaN();
    static thread_local PillarColumnSample cached{};

    if (worldX == cachedX && worldZ == cachedZ)
        return cached;

    cachedX = worldX;
    cachedZ = worldZ;
    PillarColumnSample out{};

    const float cellSize = Setting::hellPillarCellSize;
    const int cellX = static_cast<int>(std::floor(worldX / cellSize));
    const int cellZ = static_cast<int>(std::floor(worldZ / cellSize));
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);

    static thread_local PillarLayout cachedLayout{};
    static thread_local bool hasCachedLayout = false;
    static thread_local PillarCrackNetwork crackNetworks[16];
    static thread_local float pillarSummitExtras[16] = {};
    static thread_local PillarSpikeDef pillarSpikes[16][kMaxPillarSpikesPerPillar];
    static thread_local int pillarSpikeCounts[16] = {};
    static thread_local float pillarSpikeReach[16] = {};
    bool layoutChanged = false;
    if (!hasCachedLayout || cachedLayout.cellX != cellX ||
        cachedLayout.cellZ != cellZ || cachedLayout.seed != seedBase)
    {
        cachedLayout = buildPillarLayout(cellX, cellZ, seedBase);
        hasCachedLayout = true;
        layoutChanged = true;
        for (PillarCrackNetwork &network : crackNetworks)
        {
            network.built = false;
            network.segments.clear();
        }
        for (int j = 0; j < 16; ++j)
        {
            pillarSpikeCounts[j] = 0;
            pillarSpikeReach[j] = 0.0f;
        }
    }
    const PillarLayout &layout = cachedLayout;

    if (!layout.spawned)
    {
        cached = out;
        return cached;
    }

    auto pillarRand = [&](uint32_t baseSalt, int j)
    {
        return hashHellFloat(cellX + j * 131, cellZ - j * 57, seedBase + baseSalt);
    };

    const float clusterHeightBias =
        0.95f + 0.10f * hashHellFloat(cellX, cellZ, seedBase + 5306);

    if (layoutChanged)
    {
        for (int j = 0; j < layout.pillarCount; ++j)
        {
            pillarSummitExtras[j] = estimatePillarSummitExtra(
                layout.pillars[j], j, cellX, cellZ, seedBase, clusterHeightBias);
        }

        // Precompute the outward-leaning rock thorns clustered around every
        // pillar foot.  Built once per cell, then only cheap circle rejects
        // and a quadratic cone intersection run per nearby column.
        const int spikeCount = std::clamp(
            Setting::hellPillarSpikeCount, 0, kMaxPillarSpikesPerPillar);
        auto spikeRand = [&](int j, int k, uint32_t salt)
        {
            return hashHellFloat(cellX + j * 131 + k * 37,
                                 cellZ - j * 57 + k * 53,
                                 seedBase + salt);
        };
        const float twoPi = 6.28318530718f;
        for (int j = 0; j < layout.pillarCount; ++j)
        {
            pillarSpikeCounts[j] = spikeCount;
            pillarSpikeReach[j] = 0.0f;
            if (spikeCount <= 0)
                continue;

            const PillarDef &def = layout.pillars[j];
            const float angleOffset = pillarRand(5601u, j) * twoPi;
            const float sector = twoPi / static_cast<float>(spikeCount);
            for (int k = 0; k < spikeCount; ++k)
            {
                PillarSpikeDef &spike = pillarSpikes[j][k];
                const float angle = angleOffset +
                    (static_cast<float>(k) + 0.12f +
                     0.76f * spikeRand(j, k, 5600u)) * sector;
                const float anchorDist = def.radius *
                    (Setting::hellPillarSpikeAnchorMin +
                     (Setting::hellPillarSpikeAnchorMax -
                      Setting::hellPillarSpikeAnchorMin) *
                         spikeRand(j, k, 5602u));
                spike.baseX = def.x + std::cos(angle) * anchorDist;
                spike.baseZ = def.z + std::sin(angle) * anchorDist;

                const float leanAngle = angle +
                    (spikeRand(j, k, 5604u) - 0.5f) * 0.85f;
                spike.dirX = std::cos(leanAngle);
                spike.dirZ = std::sin(leanAngle);
                spike.lean = Setting::hellPillarSpikeMinLean +
                    (Setting::hellPillarSpikeMaxLean -
                     Setting::hellPillarSpikeMinLean) *
                        spikeRand(j, k, 5605u);

                const float heightMix = std::pow(
                    std::clamp(spikeRand(j, k, 5606u), 0.0f, 1.0f),
                    Setting::hellPillarSpikeHeightBias);
                spike.height = Setting::hellPillarSpikeMinHeight +
                    (Setting::hellPillarSpikeMaxHeight -
                     Setting::hellPillarSpikeMinHeight) * heightMix;
                spike.baseRadius = Setting::hellPillarSpikeMinBaseRadius +
                    (Setting::hellPillarSpikeMaxBaseRadius -
                     Setting::hellPillarSpikeMinBaseRadius) *
                        spikeRand(j, k, 5608u);
                spike.boundRadius = std::max(
                    spike.baseRadius, spike.lean * spike.height) + 1.0f;
                pillarSpikeReach[j] = std::max(
                    pillarSpikeReach[j], anchorDist + spike.boundRadius);
            }
        }
    }

    float bestInside = 0.0f;
    int bestExtra = 0;
    bool bestCrack = false;
    bool bestGrassTop = false;
    int bestPillarIndex = -1;
    float bestCenterX = 0.0f;
    float bestCenterZ = 0.0f;
    float bestEffectiveRadius = 0.0f;
    float bestRadialDist = 0.0f;

    // Only actual pillar columns belong to the biome now. Non-tower columns
    // return mask 0, so no circular biome halo / outcrop ring is left around
    // the cluster.
    for (int j = 0; j < layout.pillarCount; ++j)
    {
        const PillarDef &towerDef = layout.pillars[j];
        const float px = towerDef.x;
        const float pz = towerDef.z;
        const float radius = towerDef.radius;

        const float dx = worldX - px;
        const float dz = worldZ - pz;
        const float dist2 = dx * dx + dz * dz;
        const float maxFootprint = radius * 1.30f;
        if (dist2 > maxFootprint * maxFootprint)
            continue;

        const float dist = std::sqrt(dist2);

        // Rough, lobed footprint: broad noise bulges + angular ridges.
        const float roughNoise = FBMNoise::generate(
            worldX + px * 0.71f + 70.0f,
            worldZ - pz * 0.63f - 20.0f,
            3, 0.55f, 0.060f, Setting::seed + 5340 + j * 41);
        const float angleWorld = std::atan2(dz, dx);
        const float lobes =
            0.55f * std::sin(angleWorld * 3.0f + pillarRand(5345, j) * 6.2831853f) +
            0.30f * std::sin(angleWorld * 5.0f + pillarRand(5346, j) * 6.2831853f);
        const float radiusScale = std::clamp(1.0f +
            Setting::hellPillarFootprintRoughness * roughNoise + 0.10f * lobes,
            0.90f, 1.18f);
        const float effectiveTowerRadius = radius * radiusScale;

        // Recursive Voronoi desiccation-crack network, generated once per
        // pillar and then queried for this column. Primary, secondary, and
        // tertiary cracks have progressively thinner widths.
        PillarCrackNetwork &crackNetwork = crackNetworks[j];
        if (!crackNetwork.built)
        {
            crackNetwork = buildPillarCrackNetwork(
                towerDef, cellX, cellZ, j, seedBase);
        }
        const PillarCrackHit crackHit = evaluatePillarCrack(
            crackNetwork, worldX, worldZ, dx, dz);
        const bool onCrack = crackHit.order > 0;

        // Cut a real 1-block groove into the pillar face (both the side wall
        // via footprint radius and the top via height below).
        const float groove = onCrack
            ? std::max(0.0f, Setting::hellPillarCrackDepth)
            : 0.0f;
        const float inside = effectiveTowerRadius - groove - dist;
        if (inside <= bestInside)
            continue;

        const float cliff = smooth01(std::clamp((inside - 0.5f) / 2.2f, 0.0f, 1.0f));
        if (cliff <= 0.0f)
            continue;

        const float heightRank = std::pow(
            std::clamp(pillarRand(5350, j), 0.0f, 1.0f), 1.15f);

        // Irregular terraces/ledges on the pillar wall: 3-4 steps of 4-8
        // blocks, with noise-warped band edges and angular variation so they
        // read as broken natural benches instead of concentric rings.
        const float ledgeLevels = Setting::hellPillarLedgeMinLevels +
            (Setting::hellPillarLedgeMaxLevels - Setting::hellPillarLedgeMinLevels) *
                pillarRand(5370, j);
        const float ledgeStep = Setting::hellPillarLedgeMinStep +
            (Setting::hellPillarLedgeMaxStep - Setting::hellPillarLedgeMinStep) *
                pillarRand(5371, j);
        const float maxLedgeDrop = ledgeLevels * ledgeStep;
        const float towerFloor = static_cast<float>(Setting::hellPillarMinHeight) + maxLedgeDrop;
        const float towerCeil = std::max(towerFloor, static_cast<float>(Setting::hellPillarMaxHeight));
        const float towerHeight = towerFloor + (towerCeil - towerFloor) * heightRank;
        const float scaledHeight = towerHeight * clusterHeightBias;

        const float coreT = std::clamp(
            inside / std::max(1.0f, effectiveTowerRadius * 0.55f), 0.0f, 1.0f);
        const float topBroad = FBMNoise::generate(
            worldX - 67.0f + px * 0.53f,
            worldZ + 91.0f - pz * 0.47f,
            2, 0.5f, 0.022f, Setting::seed + 5192 + j * 13) * 0.5f + 0.5f;
        const float topNoise = FBMNoise::generate(
            worldX + 13.0f, worldZ - 7.0f, 3, 0.55f, 0.065f,
            Setting::seed + 5190 + j * 17);
        const float topRidge = RidgeNoise::generate(
            worldX - 9.0f, worldZ + 5.0f, 2, 0.5f, 0.04f,
            Setting::seed + 5191 + j * 19);

        const float ledgeWarp = FBMNoise::generate(
            worldX + px * 0.73f + 61.0f,
            worldZ - pz * 0.69f - 113.0f,
            2, 0.55f, 0.042f, Setting::seed + 5374 + j * 53) * 0.95f +
            0.24f * std::sin(angleWorld * 3.0f + pillarRand(5376, j) * 6.2831853f) +
            0.16f * std::sin(angleWorld * 5.0f + pillarRand(5377, j) * 6.2831853f);
        const float rNorm = std::clamp(
            dist / std::max(1.0f, effectiveTowerRadius), 0.0f, 1.0f);
        const float ledgeField = std::clamp(
            (1.0f - rNorm) * ledgeLevels + ledgeWarp,
            0.0f, ledgeLevels - 0.0001f);
        const float ledgeTier = std::floor(ledgeField);
        const float ledgeFrac = ledgeField - ledgeTier;
        const float ledgeRamp = smooth01(std::clamp(
            (ledgeFrac - 0.55f) / 0.45f, 0.0f, 1.0f));
        const float ledgeDrop =
            (ledgeLevels - (ledgeTier + ledgeRamp)) * ledgeStep;

        const float dome = 0.93f + 0.07f * smooth01(coreT);
        const float topDetail =
            (topNoise * Setting::hellPillarTopRoughness +
             (topRidge - 0.35f) * Setting::hellPillarTopRoughness) *
            (0.45f + 0.55f * coreT);
        const float broadMod = 0.88f + 0.22f * topBroad;

        const float rawHeight =
            (scaledHeight * dome * broadMod + topDetail) * cliff - ledgeDrop * cliff;

        int pillarHeight = static_cast<int>(std::floor(rawHeight));
        const int crackDepth = std::max(
            1, static_cast<int>(std::round(Setting::hellPillarCrackDepth)));
        if (cliff >= 0.999f)
        {
            const int minFull = Setting::hellPillarMinHeight;
            pillarHeight = std::max(pillarHeight, minFull + 1);
            if (onCrack)
                pillarHeight = std::max(minFull, pillarHeight - crackDepth);
        }
        else
        {
            pillarHeight = std::max(pillarHeight, 1);
            if (onCrack && pillarHeight > 1)
                pillarHeight = std::max(1, pillarHeight - crackDepth);
        }

        bestInside = inside;
        bestExtra = std::max(0, pillarHeight);
        bestCrack = onCrack && bestExtra > 0;
        bestGrassTop = !onCrack && bestExtra > 0 &&
            static_cast<float>(bestExtra) >=
                pillarSummitExtras[j] - Setting::hellPillarGrassTopDepth;
        bestPillarIndex = j;
        bestCenterX = px;
        bestCenterZ = pz;
        bestEffectiveRadius = effectiveTowerRadius;
        bestRadialDist = dist;
    }

    bool bestIsSpike = false;
    int bestSpikeBottom = 1;
    if (bestExtra <= 0)
    {
        int bestSpikeTop = 0;
        for (int j = 0; j < layout.pillarCount; ++j)
        {
            const float reach = pillarSpikeReach[j];
            if (reach <= 0.0f)
                continue;
            const float dx = worldX - layout.pillars[j].x;
            const float dz = worldZ - layout.pillars[j].z;
            if (dx * dx + dz * dz > reach * reach)
                continue;

            const int count = pillarSpikeCounts[j];
            for (int k = 0; k < count; ++k)
            {
                int topOffset = 0;
                int bottomOffset = 0;
                if (!samplePillarSpikeColumn(pillarSpikes[j][k], worldX, worldZ,
                                             topOffset, bottomOffset))
                    continue;
                if (topOffset <= bestSpikeTop)
                    continue;

                bestSpikeTop = topOffset;
                bestSpikeBottom = bottomOffset;
                bestIsSpike = true;
                bestPillarIndex = j;
                bestCenterX = layout.pillars[j].x;
                bestCenterZ = layout.pillars[j].z;
                bestEffectiveRadius = layout.pillars[j].radius;
                bestRadialDist = std::sqrt(dx * dx + dz * dz);
            }
        }
        if (bestIsSpike)
            bestExtra = bestSpikeTop;
    }

    out.mask = bestExtra > 0 ? 1.0f : 0.0f;
    out.extraHeight = std::max(0, bestExtra);
    out.crack = bestExtra > 0 && !bestIsSpike && bestCrack;
    out.grassTop = bestExtra > 0 && !bestIsSpike && bestGrassTop;
    out.spike = bestExtra > 0 && bestIsSpike;
    out.spikeBottomOffset = bestIsSpike ? std::max(1, bestSpikeBottom) : 1;
    out.pillarIndex = bestPillarIndex;
    out.pillarCenterX = bestCenterX;
    out.pillarCenterZ = bestCenterZ;
    out.pillarEffectiveRadius = bestEffectiveRadius;
    out.pillarRadialDist = bestRadialDist;
    cached = out;
    return cached;
}
}

static float getNearestBranchInfo(float worldX, float worldZ, float &outWidth)
{
    const RiverSample sample = sampleRiverNetwork(worldX, worldZ);
    outWidth = sample.width;
    return sample.dist;
}

static float getMaterialTransitionRatio(float worldX, float worldZ, float canyonRatio)
{
    float branchWidth = 30.0f;
    const float nearestDist = getNearestBranchInfo(worldX, worldZ, branchWidth);
    const float transitionWidth = branchWidth + 10.0f;
    if (nearestDist >= transitionWidth)
        return canyonRatio;

    const float norm = nearestDist / transitionWidth;
    const float transitionRatio = 1.0f - (norm * norm * (3.0f - 2.0f * norm));
    return std::max(canyonRatio, transitionRatio);
}

static int sampleHellBankHeight(int worldX, int worldZ)
{
    const float hillNoise1 = FBMNoise::generate(
        worldX * Setting::baseHillScale1,
        worldZ * Setting::baseHillScale1,
        3, 0.5f, 0.5f, Setting::seed + 901);
    const float hillNoise2 = FBMNoise::generate(
        (worldX + 128.0f) * Setting::baseHillScale2,
        (worldZ + 192.0f) * Setting::baseHillScale2,
        2, 0.5f, 0.5f, Setting::seed + 902);
    const float hillField = std::clamp(
        (hillNoise1 * 0.72f + hillNoise2 * 0.28f) * 0.5f + 0.5f,
        0.0f, 1.0f);
    return Setting::hellFloorBaseY + static_cast<int>(std::round(
        std::pow(hillField, 1.3f) * static_cast<float>(Setting::baseHillHeight)));
}

float HellTerrain::getSpineX(float worldZ)
{
    float bestX = 0.0f;
    float bestRatio = -1.0f;
    for (int x = -640; x <= 640; x += 4)
    {
        const float ratio = sampleRiverNetwork(static_cast<float>(x), worldZ).falloff;
        if (ratio > bestRatio)
        {
            bestRatio = ratio;
            bestX = static_cast<float>(x);
        }
    }
    return bestX;
}

float HellTerrain::getCanyonDepthRatio(float worldX, float worldZ)
{
    return sampleRiverNetwork(worldX, worldZ).falloff;
}

float HellTerrain::getHellProvince(float worldX, float worldZ)
{
    return sampleRiverNetwork(worldX, worldZ).hellMask;
}

float HellTerrain::getPillarBiomeMask(float worldX, float worldZ)
{
    return samplePillarColumn(worldX, worldZ).mask;
}

int HellTerrain::getPillarExtraHeight(float worldX, float worldZ)
{
    return samplePillarColumn(worldX, worldZ).extraHeight;
}

float HellTerrain::getCrackIntensity(float worldX, float worldZ, float canyonRatio)
{
    if (canyonRatio <= 0.12f)
        return 0.0f;

    float warpX = FBMNoise::generate(worldX * Setting::hellCrackWarpScale, worldZ * Setting::hellCrackWarpScale, 3, 0.55f, 0.5f, Setting::seed + 311) * Setting::hellCrackWarpStrength;
    float warpZ = FBMNoise::generate(worldX * Setting::hellCrackWarpScale + 250.0f, worldZ * Setting::hellCrackWarpScale + 250.0f, 3, 0.55f, 0.5f, Setting::seed + 411) * Setting::hellCrackWarpStrength;

    float wx = worldX + warpX;
    float wz = worldZ + warpZ;
    float branchWidth = 30.0f;
    const float distToSpine = getNearestBranchInfo(worldX, worldZ, branchWidth);
    float centerBias = 1.0f - std::clamp(distToSpine / (branchWidth * 0.95f), 0.0f, 1.0f);
    float centerRiver = std::pow(std::max(0.0f, centerBias), 1.6f);

    float laneA = RidgeNoise::generate(wx * 0.09f + 90.0f, wz * 0.09f + 40.0f, 3, 0.55f, 0.08f, Setting::seed + 721);
    float laneB = RidgeNoise::generate((wx + 180.0f) * 0.12f, (wz + 90.0f) * 0.12f, 3, 0.55f, 0.08f, Setting::seed + 822);
    float laneC = RidgeNoise::generate((wx + 360.0f) * 0.15f, (wz + 180.0f) * 0.15f, 3, 0.55f, 0.08f, Setting::seed + 923);
    float branchLanes = std::max(0.0f, laneA * 0.62f + laneB * 0.58f + laneC * 0.52f - 0.22f) * 1.6f;

    CellularSample cell = CellularNoise::generate(wx * Setting::hellCrackScale, wz * Setting::hellCrackScale, Setting::seed + 622);
    float edgeDist = cell.f2 - cell.f1;
    float voronoiVein = 1.0f - std::clamp(edgeDist / Setting::hellCrackWidth, 0.0f, 1.0f);
    voronoiVein = voronoiVein * voronoiVein * (3.0f - 2.0f * voronoiVein);

    float ridgeVein1 = RidgeNoise::generate(wx * 0.06f + 120.0f, wz * 0.06f + 120.0f, 3, 0.55f, 0.04f, Setting::seed + 733);
    float ridgeVein2 = RidgeNoise::generate(wx * 0.13f + 340.0f, wz * 0.13f + 340.0f, 2, 0.50f, 0.05f, Setting::seed + 844);
    float vascularBranch = std::max(0.0f, (ridgeVein1 * 0.78f + ridgeVein2 * 0.68f) - 0.22f) * 1.6f;

    float fineCracks = RidgeNoise::generate(wx * 0.18f + 70.0f, wz * 0.18f + 70.0f, 2, 0.5f, 0.06f, Setting::seed + 955);
    float capillaries = std::max(0.0f, fineCracks - 0.42f) * 1.5f;

    float basinField = std::max(0.0f, centerRiver * 1.5f + branchLanes * 0.6f + vascularBranch * 0.45f + capillaries * 0.25f - 0.25f) * 1.5f;
    float crackValue = std::max(voronoiVein * 0.9f, std::max(vascularBranch * 0.95f, std::max(branchLanes, basinField)));

    float canyonMod = std::clamp((canyonRatio - 0.08f) / 0.42f, 0.0f, 1.0f);
    return std::clamp(crackValue * canyonMod + centerRiver * 0.1f, 0.0f, 1.0f);
}

static int sampleBaseHellFloorHeight(int worldX, int worldZ)
{
    float canyonRatio = HellTerrain::getCanyonDepthRatio(static_cast<float>(worldX), static_cast<float>(worldZ));
    const int floorY = Setting::hellCanyonFloorY;
    int baseFloorY = sampleHellBankHeight(worldX, worldZ);

    // Small undulating hills on the base hell floor, fading out near the canyon rim.
    // This adds variation to the underworld bedrock without disturbing the main canyon profile.
    const int leftBankY = sampleHellBankHeight(worldX - 64, worldZ);
    const int rightBankY = sampleHellBankHeight(worldX + 64, worldZ);
    const int bankHeight = (leftBankY + rightBankY) / 2;
    const int adaptiveDrop = 2 + static_cast<int>(canyonRatio * 8.0f);
    baseFloorY = std::min(baseFloorY, bankHeight - adaptiveDrop);
    const int adaptiveFloorY = std::max(floorY, bankHeight - 14);

    if (canyonRatio > 0.0f)
    {
        baseFloorY = std::max(floorY, static_cast<int>(baseFloorY - canyonRatio * (baseFloorY - floorY)));
    }

    if (canyonRatio > 0.12f)
    {
        const float crackIntensity = HellTerrain::getCrackIntensity(static_cast<float>(worldX), static_cast<float>(worldZ), canyonRatio);

        float branchWidth = 30.0f;
        const float distToSpine = getNearestBranchInfo(
            static_cast<float>(worldX), static_cast<float>(worldZ), branchWidth);
        const float centerBias = 1.0f - std::clamp(
            distToSpine / (branchWidth * 0.95f), 0.0f, 1.0f);

        const float poolNoise = FBMNoise::generate(
            (worldX + 78.0f) * 0.018f,
            (worldZ + 143.0f) * 0.018f,
            4, 0.55f, 0.5f, Setting::seed + 881);
        const float mergedCenter = std::clamp(centerBias * 1.3f + crackIntensity * 0.9f + poolNoise * 0.7f - 0.55f, 0.0f, 1.0f);

        if (crackIntensity >= 0.36f && canyonRatio > 0.12f && mergedCenter > 0.42f)
        {
            const int poolDepth = static_cast<int>((mergedCenter - 0.42f) * 30.0f + 5.0f + centerBias * 5.0f);
            baseFloorY = std::max(adaptiveFloorY, baseFloorY - poolDepth);
        }

        if (crackIntensity >= 0.62f)
        {
            baseFloorY = std::max(adaptiveFloorY, baseFloorY - 2);
        }
        else if (crackIntensity >= 0.42f)
        {
            baseFloorY = std::max(adaptiveFloorY, baseFloorY - 1);
        }

        if (canyonRatio > 0.35f && crackIntensity < 0.25f)
        {
            const float spikeNoise = RidgeNoise::generate(
                worldX * Setting::hellSpikeNoiseScale, worldZ * Setting::hellSpikeNoiseScale, 2, 0.5f, 0.05f, Setting::seed + 666);
            if (spikeNoise > 0.58f)
            {
                int spikeHeight = baseFloorY + static_cast<int>((spikeNoise - 0.58f) * 45.0f);
                spikeHeight = std::min(spikeHeight, Setting::hellCanyonRimY - 4);
                if (spikeHeight > baseFloorY)
                    baseFloorY = spikeHeight;
            }
        }
    }

    return baseFloorY;
}

int HellTerrain::sampleBaseFloorHeight(int worldX, int worldZ)
{
    return sampleBaseHellFloorHeight(worldX, worldZ);
}

int HellTerrain::sampleFloorHeight(int worldX, int worldZ)
{
    // Floor height keeps following the underlying hell biome. Pillar Stone
    // only adds its stone towers/outcrops above that dynamic floor.
    int baseFloorY = sampleBaseHellFloorHeight(worldX, worldZ);
    const PillarColumnSample pillar = samplePillarColumn(
        static_cast<float>(worldX), static_cast<float>(worldZ));
    if (pillar.mask > 0.0f && pillar.extraHeight > 0)
    {
        baseFloorY = std::min(Chunk::HEIGHT - 2, baseFloorY + pillar.extraHeight);
    }
    return baseFloorY;
}

static BlockType spikeRockMaterial(int worldX, int worldZ, int y, int topY)
{
    // Pure volcanic hell rock, no lava/stone/soil. Obsidian forms the sharp
    // dark tips while the body is basalt with sparse ash/cinder streaks.
    if (y >= topY)
        return BlockType::Obsidian;
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const float roll = hashHellFloat3D(worldX, y, worldZ, seed + 5510u);
    if (y == topY - 1 && roll < 0.60f)
        return BlockType::Obsidian;
    if (roll < 0.15f)
        return BlockType::Obsidian;
    if (roll < 0.25f)
        return BlockType::Ash;
    if (roll < 0.35f)
        return BlockType::Cinder;
    return BlockType::Basalt;
}

static BlockType pillarBlockMaterial(const PillarColumnSample &pillar,
                                     int worldX, int worldZ, int y,
                                     int baseFloorY, int topY)
{
    if (y < baseFloorY || y > topY)
        return BlockType::Air;

    if (pillar.spike)
    {
        if (y - baseFloorY < pillar.spikeBottomOffset)
            return BlockType::Air;
        return spikeRockMaterial(worldX, worldZ, y, topY);
    }

    // Palet patch per kolom untuk gradasi batu menara (dibaca juga body pass).
    const float rockPatch = RockPalette::bodyPatch(worldX, worldZ);

    // Summit cap overrides the body material.
    if (y == topY)
    {
        if (pillar.crack)
            return dressHellBlock(worldX, worldZ, y, BlockType::Basalt);
        return pillar.grassTop
            ? BlockType::Grass
            : RockPalette::mountainTopBlock(worldX, worldZ, y, topY, rockPatch);
    }
    if (pillar.grassTop && !pillar.crack &&
        y >= topY - Setting::hellPillarDirtDepth)
    {
        return BlockType::Dirt;
    }

    const float baseTransitionHeight = Setting::hellPillarBaseTransitionHeight *
        (0.75f + 0.50f * hashHellFloat(worldX, worldZ,
                                       static_cast<uint32_t>(Setting::seed) + 5483));
    const bool sideVeinCandidate = pillar.pillarIndex >= 0 &&
        (pillar.pillarEffectiveRadius - pillar.pillarRadialDist) <=
            Setting::hellPillarSideVeinShell;
    const float fromBase = static_cast<float>(y - baseFloorY);
    if (fromBase < baseTransitionHeight)
    {
        const float t = std::clamp(
            fromBase / std::max(1.0f, baseTransitionHeight), 0.0f, 1.0f);
        const float hellChance = (1.0f - smooth01(t)) * 0.90f;
        const float roll = hashHellFloat3D(
            worldX, y, worldZ,
            static_cast<uint32_t>(Setting::seed) + 5480);
        if (roll < hellChance)
        {
            const float pick = hashHellFloat3D(
                worldX, y, worldZ,
                static_cast<uint32_t>(Setting::seed) + 5481);
            if (pick < 0.34f)
                return BlockType::Basalt;
            if (pick < 0.52f)
                return BlockType::Obsidian;
            if (pick < 0.66f)
                return BlockType::Ash;
            if (pick < 0.76f)
                return BlockType::Cinder;
            if (pick < 0.88f)
                return BlockType::Scoria;
            return BlockType::SulfurStone;
        }
        return RockPalette::mountainBodyBlock(worldX, worldZ, y, topY, rockPatch);
    }
    if (sideVeinCandidate &&
        isPillarSideVein(pillar, static_cast<float>(worldX),
                         static_cast<float>(worldZ), y))
    {
        return dressHellBlock(worldX, worldZ, y, BlockType::Basalt);
    }
    return RockPalette::mountainBodyBlock(worldX, worldZ, y, topY, rockPatch);
}

BlockType HellTerrain::samplePillarBlockAt(int worldX, int worldZ, int y,
                                           int baseFloorY)
{
    const PillarColumnSample pillar = samplePillarColumn(
        static_cast<float>(worldX), static_cast<float>(worldZ));
    if (pillar.mask <= 0.0f || pillar.extraHeight <= 0)
        return BlockType::Air;
    const int topY = std::min(Chunk::HEIGHT - 2, baseFloorY + pillar.extraHeight);
    return pillarBlockMaterial(pillar, worldX, worldZ, y, baseFloorY, topY);
}

// ── Hash koordinat deterministik untuk per-block random dither di Hell ─────
static inline float hellBlockDither(int worldX, int worldZ, uint32_t seedOffset)
{
    return hashHellFloat(worldX, worldZ, static_cast<uint32_t>(Setting::seed) + seedOffset);
}

static inline float getHellDitherHash(int worldX, int worldZ)
{
    const float white = hellBlockDither(worldX, worldZ, 6666);
    const float noise = (FBMNoise::generate(
        worldX * 0.045f, worldZ * 0.045f,
        3, 0.55f, 1.0f, Setting::seed + 7777) + 1.0f) * 0.5f;
    return std::clamp(white * 0.35f + noise * 0.65f, 0.0f, 0.9999f);
}

// Sparse grass only along the transition strip at the continent foot.
// Inside that strip grass is capped at hellGrassMaxCoverage (3%), so the
// remaining 97% stays basalt/obsidian/ash/cinder/lava. The early dither
// reject keeps the terrain/plateau sample off most columns.
static bool isHellGrassSpot(int worldX, int worldZ)
{
    const float dither = hellBlockDither(worldX, worldZ, 9192);
    if (dither >= Setting::hellGrassMaxCoverage)
        return false;

    const RiverSample river = sampleRiverNetwork(
        static_cast<float>(worldX), static_cast<float>(worldZ));
    const float footDist = std::abs(river.plateau - continentFootPlateau());
    if (footDist >= Setting::hellGrassTransitionHalfWidth)
        return false;

    const float bandT = 1.0f - footDist / Setting::hellGrassTransitionHalfWidth;
    const float bandWeight = 0.55f + 0.45f * smooth01(bandT);

    const float patch = FBMNoise::generate(
        static_cast<float>(worldX) + 733.0f,
        static_cast<float>(worldZ) - 419.0f,
        2, 0.55f, Setting::hellGrassPatchScale, Setting::seed + 9101) * 0.5f + 0.5f;
    const float clump = 0.55f + 0.45f * smooth01(
        (patch - Setting::hellGrassPatchThreshold) /
        (1.0f - Setting::hellGrassPatchThreshold));

    return dither < Setting::hellGrassMaxCoverage * bandWeight * clump;
}

struct HellSurfaceInfo {
    BlockType solid;
    bool lava;
};

static HellSurfaceInfo computeHellSurface(int worldX, int worldZ, float canyonRatio, float crackIntensity)
{
    // Pillar Stone towers/outcrops: Stone with Basalt patches/cracks.
    // Non-tower columns fall through to the dynamic underlying hell biome.
    const PillarColumnSample pillar = samplePillarColumn(
        static_cast<float>(worldX), static_cast<float>(worldZ));
    if (pillar.extraHeight > 0)
    {
        if (pillar.spike)
            return {BlockType::Obsidian, false};
        if (pillar.crack)
            return {BlockType::Basalt, false};
        return {pillar.grassTop ? BlockType::Grass : BlockType::Stone, false};
    }

    // Grass is allowed sparingly on solid hell floor surfaces, never on lava
    // or cinder.
    auto finish = [&](BlockType material) -> BlockType
    {
        if (material == BlockType::Cinder)
            return material;
        return isHellGrassSpot(worldX, worldZ) ? BlockType::Grass : material;
    };

    const float materialRatio = getMaterialTransitionRatio(
        static_cast<float>(worldX), static_cast<float>(worldZ), canyonRatio);
    const float hash = getHellDitherHash(worldX, worldZ);
    const float canyonBlend = std::clamp(
        materialRatio / 0.50f, 0.0f, 1.0f);
    const float smoothCanyonBlend = canyonBlend * canyonBlend * (3.0f - 2.0f * canyonBlend);

    // Break up long uniform river strips while keeping the material changes gradual.
    const float materialVariation = FBMNoise::generate(
        (worldX + 420.0f) * 0.045f,
        (worldZ - 180.0f) * 0.045f,
        3, 0.55f, 0.5f, Setting::seed + 1212);
    const float horizontalPatch = (FBMNoise::generate(
        (worldX - 260.0f) * 0.045f,
        (worldZ + 310.0f) * 0.045f,
        3, 0.55f, 0.5f, Setting::seed + 1313) + 1.0f) * 0.5f;
    const float edgeMaterialLift = smoothCanyonBlend * 0.32f;
    const float localCrack = std::clamp(
        crackIntensity + edgeMaterialLift + materialVariation * 0.12f * smoothCanyonBlend +
            (horizontalPatch - 0.5f) * 0.18f * smoothCanyonBlend,
        0.0f, 1.0f);

    // The closest threshold gap is 0.16; 0.078 gives a 0.156-wide band
    // without overlapping the next material boundary.
    const float blendDelta = 0.078f;

    // Thin volcanic fissures break the river crust into visible rock cracks.
    // They only appear where a real lava vein already exists, avoiding random
    // lava touching the outer biome.
    const float rockFissure = RidgeNoise::generate(
        worldX * 0.115f + 180.0f,
        worldZ * 0.115f - 90.0f,
        2, 0.5f, 0.055f, Setting::seed + 1661);
    const float fissureBoost = (materialRatio > 0.24f && rockFissure > 0.70f)
        ? 0.15f
        : 0.0f;

    const CellularSample raftCell = CellularNoise::generate(
        (worldX + 1450.0f) * 0.013f,
        (worldZ - 720.0f) * 0.013f,
        Setting::seed + 2424);
    const float raftCore = std::clamp(
        (raftCell.f2 - raftCell.f1) / 0.55f, 0.0f, 1.0f);
    const float raftNoise = (FBMNoise::generate(
        (worldX + 930.0f) * 0.030f,
        (worldZ - 450.0f) * 0.030f,
        4, 0.55f, 0.5f, Setting::seed + 2525) + 1.0f) * 0.5f;
    float raftMask = std::clamp(
        (raftCore * 0.65f + raftNoise * 0.55f - 0.52f) / 0.38f,
        0.0f, 1.0f);
    raftMask = raftMask * raftMask * (3.0f - 2.0f * raftMask);

    const float raftCrackLine = RidgeNoise::generate(
        worldX * 0.155f - 610.0f,
        worldZ * 0.155f + 275.0f,
        3, 0.5f, 0.05f, Setting::seed + 2626);
    const float seep = std::clamp(
        (raftCrackLine - 0.68f) / 0.22f, 0.0f, 1.0f);
    raftMask *= 1.0f - seep * 0.85f;

    // Rakit hanya mengukir tepian, tidak menutup inti sungai.
    const float raftDepth = 0.20f + 0.18f * raftCore;
    const float raftCarve = raftMask * raftDepth *
                            std::clamp(materialRatio / 0.30f, 0.0f, 1.0f);
    const float riverCore = smooth01(
        (canyonRatio - 0.30f) / 0.35f);
    const float blendedCrack = std::clamp(
        std::max(localCrack + fissureBoost - raftCarve, riverCore * 0.90f),
        0.0f, 1.0f);

    // Narrow solid-rock fissures in the river center. These stay dark and
    // volcanic instead of becoming another open lava strip.
    const float volcanicRockCrack = RidgeNoise::generate(
        worldX * 0.17f + 520.0f,
        worldZ * 0.17f - 260.0f,
        2, 0.5f, 0.045f, Setting::seed + 1772);
    if (canyonRatio > 0.35f && volcanicRockCrack > 0.76f &&
        blendedCrack < Setting::hellLavaCrackThreshold - blendDelta)
    {
        return {finish((hash < 0.72f) ? BlockType::Obsidian : BlockType::Ash), false};
    }

    // 1. Transisi Cinder <-> Lava di pusat rekahan magma
    const float tLava = Setting::hellLavaCrackThreshold;
    if (blendedCrack >= tLava + blendDelta)
        return {BlockType::Obsidian, true};
    if (blendedCrack >= tLava - blendDelta)
    {
        float t = (blendedCrack - (tLava - blendDelta)) / (2.0f * blendDelta);
        float p = t * t * (3.0f - 2.0f * t); // smoothstep
        return {(hash < p) ? BlockType::Obsidian : BlockType::Cinder,
                hash < p};
    }

    // 2. Transisi Obsidian <-> Cinder di tepian rekahan lava
    const float tCinder = Setting::hellCinderThreshold;
    if (blendedCrack >= tCinder + blendDelta)
        return {BlockType::Cinder, false};
    if (blendedCrack >= tCinder - blendDelta)
    {
        float t = (blendedCrack - (tCinder - blendDelta)) / (2.0f * blendDelta);
        float p = t * t * (3.0f - 2.0f * t);
        return {finish((hash < p) ? BlockType::Cinder : BlockType::Obsidian), false};
    }

    // 3. Transisi Ash <-> Obsidian di area kerak lava yang mendingin
    const float tObsidian = Setting::hellObsidianThreshold;
    if (blendedCrack >= tObsidian + blendDelta)
        return {finish(BlockType::Obsidian), false};
    if (blendedCrack >= tObsidian - blendDelta)
    {
        float t = (blendedCrack - (tObsidian - blendDelta)) / (2.0f * blendDelta);
        float p = t * t * (3.0f - 2.0f * t);
        return {finish((hash < p) ? BlockType::Obsidian : BlockType::Ash), false};
    }

    // 4. Transisi Basalt <-> Ash di batas dataran abu vulkanik
    const float tAsh = Setting::hellAshThreshold;
    if (blendedCrack >= tAsh + blendDelta)
        return {finish(BlockType::Ash), false};
    if (blendedCrack >= tAsh - blendDelta)
    {
        float t = (blendedCrack - (tAsh - blendDelta)) / (2.0f * blendDelta);
        float p = t * t * (3.0f - 2.0f * t);
        return {finish((hash < p) ? BlockType::Ash : BlockType::Basalt), false};
    }

    // 5. Kerak luar basalt
    return {finish(BlockType::Basalt), false};
}

BlockType HellTerrain::sampleSurfaceBlock(int worldX, int worldZ, float canyonRatio, float crackIntensity)
{
    const HellSurfaceInfo info = computeHellSurface(worldX, worldZ, canyonRatio, crackIntensity);
    return info.solid;
}

LiquidType HellTerrain::sampleSurfaceLiquid(int worldX, int worldZ, float canyonRatio, float crackIntensity)
{
    const HellSurfaceInfo info = computeHellSurface(worldX, worldZ, canyonRatio, crackIntensity);
    return info.lava ? LiquidType::Lava : LiquidType::None;
}

LiquidType HellTerrain::sampleLiquidAt(int worldX, int worldZ, int y)
{
    const int baseFloorY = sampleBaseHellFloorHeight(worldX, worldZ);
    if (y != baseFloorY)
        return LiquidType::None;

    // Pillar columns replace the dynamic hell floor with solid stone.
    const PillarColumnSample pillar = samplePillarColumn(
        static_cast<float>(worldX), static_cast<float>(worldZ));
    if (pillar.mask > 0.0f && pillar.extraHeight > 0)
        return LiquidType::None;

    float canyonRatio = getCanyonDepthRatio(static_cast<float>(worldX), static_cast<float>(worldZ));
    float crackIntensity = getCrackIntensity(static_cast<float>(worldX), static_cast<float>(worldZ), canyonRatio);
    return sampleSurfaceLiquid(worldX, worldZ, canyonRatio, crackIntensity);
}

BlockType HellTerrain::sampleBlock(int worldX, int worldZ, int surfaceHeight)
{
    float canyonRatio = getCanyonDepthRatio(static_cast<float>(worldX), static_cast<float>(worldZ));
    float crackIntensity = getCrackIntensity(static_cast<float>(worldX), static_cast<float>(worldZ), canyonRatio);
    return dressHellBlock(worldX, worldZ, surfaceHeight,
                          sampleSurfaceBlock(worldX, worldZ, canyonRatio, crackIntensity));
}

Biome* HellTerrain::getBiome(int worldX, int worldZ)
{
    if (getPillarBiomeMask(static_cast<float>(worldX), static_cast<float>(worldZ)) > 0.0f)
        return &s_pillarStoneBiome;

    float canyonRatio = getCanyonDepthRatio(static_cast<float>(worldX), static_cast<float>(worldZ));
    float crackIntensity = getCrackIntensity(static_cast<float>(worldX), static_cast<float>(worldZ), canyonRatio);
    if (crackIntensity >= Setting::hellCinderThreshold)
        return &s_lavaVeinBiome;
    if (crackIntensity >= Setting::hellAshThreshold)
        return &s_ashlandsBiome;
    return &s_basaltCragsBiome;
}

void HellTerrain::generateColumnBase(Chunk &chunk, int x, int z, int worldX, int worldZ,
                                     int floorH, float canyonRatio, float crackIntensity,
                                     int &outBaseFloorY)
{
    (void)floorH;
    const PillarColumnSample pillar = samplePillarColumn(
        static_cast<float>(worldX), static_cast<float>(worldZ));

    // Always build the underlying dynamic hell floor first. Pillars only add
    // stone on top, so the biome floor follows the hell biome beneath it.
    int baseFloorY = sampleBaseHellFloorHeight(worldX, worldZ);

    const float materialRatio = getMaterialTransitionRatio(
        static_cast<float>(worldX), static_cast<float>(worldZ), canyonRatio);

    // The whole hell floor uses dynamic volcanic materials. Previously
    // non-canyon/non-basalt columns fell back to Stone, which generateSurface
    // then replaced with the normal biome top block (grass everywhere).
    const HellSurfaceInfo surfaceInfo = computeHellSurface(
        worldX, worldZ, materialRatio, crackIntensity);
    const BlockType surfaceMaterial = surfaceInfo.solid;
    const bool surfaceIsLava = surfaceInfo.lava;
    for (int y = 0; y <= baseFloorY; ++y)
    {
        const int depthFromSurface = baseFloorY - y;

        // Always keep a basalt -> ash/obsidian -> lava stack under a
        // fissure, so normal stone never borders exposed lava directly.
        if (depthFromSurface >= 3)
            chunk.blocks[x][y][z] = dressHellBlock(worldX, worldZ, y, BlockType::Basalt);
        else if (surfaceIsLava)
        {
            if (depthFromSurface == 0)
            {
                // The liquid surface lives in liquid storage, not blocks.
                chunk.blocks[x][y][z] = BlockType::Air;
                chunk.setLiquidSource(x, y, z, LiquidType::Lava);
            }
            else if (depthFromSurface == 1)
                chunk.blocks[x][y][z] = dressHellBlock(worldX, worldZ, y, BlockType::Obsidian);
            else
                chunk.blocks[x][y][z] = dressHellBlock(worldX, worldZ, y, BlockType::Ash);
        }
        else if (depthFromSurface == 0)
            chunk.blocks[x][y][z] = surfaceMaterial;
        else if (depthFromSurface == 1 &&
                 (surfaceMaterial == BlockType::Obsidian || surfaceMaterial == BlockType::Cinder))
            chunk.blocks[x][y][z] = dressHellBlock(worldX, worldZ, y, BlockType::Obsidian);
        else
            chunk.blocks[x][y][z] = dressHellBlock(worldX, worldZ, y, BlockType::Basalt);
    }

    // Spires and Jagged Crags on solid crust plates are already folded into
    // sampleBaseHellFloorHeight(), which raised baseFloorY before the fill
    // loop above. Do not add the spike height a second time here: generation
    // and sampleFloorHeight() must agree on the exact hell floor height.

    // Hell Pillar Stone towers: solid stone from the underlying dynamic floor
    // upward. Crack columns are pure basalt veins recessed by one block; the
    // lower section transitions from stone into volcanic rock, and the
    // topmost block of the non-crack surface is Grass. Base spikes only write
    // their cone intersection, leaving air under any leaning overhang.
    if (pillar.mask > 0.0f && pillar.extraHeight > 0)
    {
        const int topY = std::min(Chunk::HEIGHT - 2, baseFloorY + pillar.extraHeight);
        for (int y = baseFloorY; y <= topY; ++y)
        {
            const BlockType material = pillarBlockMaterial(
                pillar, worldX, worldZ, y, baseFloorY, topY);
            if (material != BlockType::Air)
                chunk.blocks[x][y][z] = material;
        }
        baseFloorY = topY;
    }

    outBaseFloorY = baseFloorY;
}

void HellTerrain::generateColumnSurface(Chunk &chunk, int x, int z, int y, int worldX, int worldZ,
                                        float canyonRatio, float crackIntensity)
{
    chunk.blocks[x][y][z] = dressHellBlock(
        worldX, worldZ, y,
        sampleSurfaceBlock(worldX, worldZ, canyonRatio, crackIntensity));
}
