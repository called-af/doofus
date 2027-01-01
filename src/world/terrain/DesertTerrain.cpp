#include "DesertTerrain.h"

#include "ContinentTerrain.h"
#include "HellTerrain.h"
#include "TerrainSample.h"
#include "TerrainSampler.h"
#include "VolcanicMountain.h"
#include "../biome/BiomeManager.h"
#include "../climate/ClimateSampler.h"
#include "../noise/Noise.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace
{

constexpr int kMaxOasisLakes = 3;
constexpr int kMaxOasisPools = 28;
constexpr int kMaxMesaButtes = 8;
constexpr int kMaxBadlandsFins = 8;
constexpr int kMaxCanyonArches = 3;

struct OasisPoolCell
{
    float x = 0.0f;        // local offset X relative to centerX
    float z = 0.0f;        // local offset Z relative to centerZ
    float radius = 16.0f;  // nominal cell radius for depth scaling
    int waterY = 120;      // flat water level for this pool
    int depth = 3;         // max basin depth (2..5)
    bool isIsland = false; // occasional dry green travertine island between pools
};

struct OasisLakeDef
{
    float offsetX = 0.0f;
    float offsetZ = 0.0f;
    float radiusX = 1.0f;
    float radiusZ = 1.0f;
    float cosA = 1.0f;
    float sinA = 0.0f;
    float phase = 0.0f;
    int depth = 3;
    uint32_t seed = 0;
};

struct MesaButteDef
{
    float offsetX = 0.0f;
    float offsetZ = 0.0f;
    float radius = 1.0f;
    float height = 1.0f;
    float flatRatio = 0.55f;
    int steps = 3;
    BlockType cap = BlockType::RedSand;
};

struct BadlandsFinDef
{
    float ax = 0.0f;
    float az = 0.0f;
    float bx = 0.0f;
    float bz = 0.0f;
    float radius = 1.0f;
    float height = 1.0f;
};

struct CanyonArchDef
{
    float u = 0.0f;
    float halfWidth = 3.0f;
    float lift = 5.0f;
    float thickness = 12.0f;
};

struct DesertFeatureLayout
{
    int cellX = 0;
    int cellZ = 0;
    uint32_t seed = 0;
    bool spawned = false;
    DesertSubBiome type = DesertSubBiome::None;

    float centerX = 0.0f;
    float centerZ = 0.0f;
    float reach = 0.0f;

    // ── Canyon ─────────────────────────────────────────────────────────────
    float orientation = 0.0f;
    float cosO = 1.0f;
    float sinO = 0.0f;
    float halfLength = 100.0f;
    float halfWidth = 12.0f;
    float wallWidth = 32.0f;
    float transitionWidth = 34.0f;
    float rimLift = 12.0f;
    float meanderAmp = 12.0f;
    float meanderFreq = 0.024f;
    float meanderPhase = 0.0f;
    float uMin = -100.0f;
    float uMax = 100.0f;
    float tipTaperNeg = 40.0f;
    float tipTaperPos = 40.0f;
    float canyonDepth = 34.0f;
    bool canyonOpenPos = true;
    bool canyonOpenNeg = false;

    bool hasBranch = false;
    float branchStartU = 0.0f;
    float branchLocalAngle = 0.0f;
    float branchLength = 55.0f;
    float branchHalfWidth = 10.0f;
    float branchWallWidth = 26.0f;
    float branchCurveAmp = 6.0f;
    float branchCurveFreq = 0.04f;
    float branchCurvePhase = 0.0f;

    int archCount = 0;
    CanyonArchDef arches[kMaxCanyonArches];

    // ── Oasis ──────────────────────────────────────────────────────────────
    float outerRadius = 70.0f;
    int baseHeight = 120;
    int lakeCount = 0;
    OasisLakeDef lakes[kMaxOasisLakes];
    float oasisPhaseA = 0.0f;
    float oasisPhaseB = 0.0f;
    float oasisPhaseC = 0.0f;
    float oasisTerraceStart = 0.48f;
    float oasisTerraceStep = 6.5f;
    float oasisTerracePhase = 0.32f;
    float oasisUphillCos = 1.0f;
    float oasisUphillSin = 0.0f;
    int oasisLowY = 120;
    int oasisHighY = 140;
    int oasisTierCount = 6;
    int oasisTierY[8]{};
    int oasisStyle = 0;
    int oasisPaletteStyle = 0; // 0 = white travertine cascade (oasis1), 1 = terracotta rim (oasis)
    float oasisCosO = 1.0f;
    float oasisSinO = 0.0f;
    float oasisStretchX = 1.65f; // elongated/wide along main axis
    float oasisStretchZ = 0.72f; // narrower across perpendicular axis
    float oasisBendAmp = 0.20f;  // organic S-curve bend so footprint is never round
    float oasisBendFreq = 2.4f;
    float oasisBendPhase = 0.0f;
    int oasisPoolCount = 0;
    OasisPoolCell oasisPools[kMaxOasisPools];

    // ── Mesa ───────────────────────────────────────────────────────────────
    int butteCount = 0;
    MesaButteDef buttes[kMaxMesaButtes];

    // ── Badlands ───────────────────────────────────────────────────────────
    float massifHeight = 0.0f;
    float massifRadius = 0.0f;
    int finCount = 0;
    BadlandsFinDef fins[kMaxBadlandsFins];
};

inline uint32_t hashCoords(int x, int z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x27d4eb2du) ^
                 (static_cast<uint32_t>(z) * 0x165667b1u);
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}

inline uint32_t hashCoords3D(int x, int y, int z, uint32_t seed)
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
    return static_cast<float>(hashCoords3D(x, y, z, seed) & 0x00FFFFFFu) /
           static_cast<float>(0x01000000u);
}

inline float smoothstep01(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float lerpF(float a, float b, float t)
{
    return a + (b - a) * t;
}

bool isDesertName(const char *name)
{
    return name && std::strncmp(name, "Desert", 6) == 0;
}

float sampleDesertBaseWeight(int worldX, int worldZ, int &outRawH,
                             TerrainSample &outTerrain, float &outPDepth)
{
    outTerrain = TerrainSampler::sample(worldX, worldZ);
    outRawH = ContinentTerrain::sampleHeightAt(worldX, worldZ, outTerrain);
    if (outRawH <= 40)
        return 0.0f;

    if (VolcanicMountain::isActiveAt(worldX, worldZ))
        return 0.0f;

    const float raw = (outTerrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    outPDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);

    const float rawClimate = (outTerrain.plateau - Setting::plateauThreshold) /
                             (1.0f - Setting::plateauThreshold);
    const float pDepth = smoothstep01(rawClimate);
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
    const BiomeBlend blend = BiomeManager::getBlend(outTerrain, climate, pDepth);

    float weight = 0.0f;
    for (int i = 0; i < blend.count; ++i)
    {
        if (blend.biomes[i] && isDesertName(blend.biomes[i]->getName()))
            weight += blend.weights[i];
    }
    return weight;
}

// Dither a feature's outer skirt toward the actual neighboring biome's surface
// and sub-surface blocks. transition runs 0 (feature core) .. 1 (outer edge),
// so the material hand-off is blended instead of ending in a hard seam.
void applyNeighborMaterialBlend(int worldX, int worldZ,
                                const TerrainSample &terrain, float pDepth,
                                float transition, uint32_t salt,
                                BlockType &surfaceBlock,
                                BlockType &middleBlock)
{
    if (transition <= 0.0f)
        return;

    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    const float blendT = smoothstep01(transition);
    const float white = hashFloat(worldX, worldZ, seed + salt);
    const float cluster = 0.5f + 0.5f * Noise::smooth(
        static_cast<float>(worldX) * 0.085f,
        static_cast<float>(worldZ) * 0.085f,
        static_cast<int>(seed + salt + 1u));
    const float dither = std::clamp(white * 0.15f + cluster * 0.85f,
                                    0.0f, 0.9999f);
    if (dither >= blendT)
        return;

    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
    const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);
    surfaceBlock = BiomeManager::blendedTopBlock(blend, worldX, worldZ);
    middleBlock = BiomeManager::blendedMiddleBlock(blend, worldX, worldZ);
}

// Horizontal strata shared by canyon walls, mesa buttes and badlands fins.
// Bands follow world Y with gentle lateral warp so cliffs read as layered rock.
BlockType strataBlock(int worldX, int worldY, int worldZ, int palette,
                      uint32_t seedBase)
{
    const int warpSeed = static_cast<int>(seedBase + 9101u);
    const float warpX = Noise::smooth(worldX * 0.010f,
                                      worldZ * 0.010f, warpSeed);
    const float warpZ = Noise::smooth(worldX * 0.010f + 31.0f,
                                      worldZ * 0.010f - 17.0f, warpSeed + 1);
    const float yy = static_cast<float>(worldY) + warpX * 3.0f + warpZ * 2.0f;

    const float bandHeight = (palette == 2) ? 4.5f : 5.5f;
    const int band = static_cast<int>(std::floor(yy / bandHeight));
    const float roll = hashFloat(band, palette, seedBase + 9102u);
    // Small local breakup so bands keep a pixel-art rocky texture.
    const float detail = hashFloat3D(worldX, worldY, worldZ, seedBase + 9103u);
    const float value = roll * 0.86f + detail * 0.14f;

    if (palette == 0) // Canyon: berlapis tan-karat + gipsum + travertin
    {
        if (value < 0.24f) return BlockType::Terracotta;
        if (value < 0.48f) return BlockType::BandedSandstone;
        if (value < 0.70f) return BlockType::Siltstone;
        if (value < 0.86f) return BlockType::Gypsum;
        if (value < 0.94f) return BlockType::Sandstone;
        return BlockType::Travertine;
    }
    if (palette == 1) // Mesa: cap rock merah-besi + laterit + batupasir berlapis
    {
        if (value < 0.28f) return BlockType::Terracotta;
        if (value < 0.52f) return BlockType::Laterite;
        if (value < 0.76f) return BlockType::BandedSandstone;
        if (value < 0.88f) return BlockType::Siltstone;
        return BlockType::Gypsum;
    }
    // Badlands: band krem-gelap lebih kontras dengan gipsum & lanau
    if (value < 0.26f) return BlockType::BandedSandstone;
    if (value < 0.50f) return BlockType::Gypsum;
    if (value < 0.72f) return BlockType::Terracotta;
    if (value < 0.86f) return BlockType::Laterite;
    return BlockType::Siltstone;
}

int canyonPalette(DesertSubBiome type)
{
    switch (type)
    {
    case DesertSubBiome::Mesa: return 1;
    case DesertSubBiome::Badlands: return 2;
    default: return 0;
    }
}

float canyonPathV(const DesertFeatureLayout &layout, float u)
{
    return layout.meanderAmp * std::sin(u * layout.meanderFreq + layout.meanderPhase) +
           0.35f * layout.meanderAmp *
               std::sin(u * layout.meanderFreq * 2.13f + layout.meanderPhase * 1.7f);
}

float computeCanyonReach(const DesertFeatureLayout &layout)
{
    float reach = 0.0f;
    constexpr int kMainSamples = 48;
    for (int i = 0; i <= kMainSamples; ++i)
    {
        const float u = lerpF(layout.uMin, layout.uMax,
                              static_cast<float>(i) /
                                  static_cast<float>(kMainSamples));
        const float v = canyonPathV(layout, u);
        const float px = layout.cosO * u - layout.sinO * v;
        const float pz = layout.sinO * u + layout.cosO * v;
        reach = std::max(reach, std::sqrt(px * px + pz * pz) +
                                    layout.halfWidth + layout.wallWidth +
                                    layout.transitionWidth + 6.0f);
    }

    if (layout.hasBranch)
    {
        const float startV = canyonPathV(layout, layout.branchStartU);
        const float dirX = std::cos(layout.branchLocalAngle);
        const float dirZ = std::sin(layout.branchLocalAngle);
        constexpr int kBranchSamples = 24;
        for (int i = 0; i <= kBranchSamples; ++i)
        {
            const float s = layout.branchLength *
                            static_cast<float>(i) /
                            static_cast<float>(kBranchSamples);
            const float curve = layout.branchCurveAmp *
                std::sin(s * layout.branchCurveFreq + layout.branchCurvePhase);
            const float px = layout.branchStartU + dirX * s - dirZ * curve;
            const float pz = startV + dirZ * s + dirX * curve;
            reach = std::max(reach, std::sqrt(px * px + pz * pz) +
                                        layout.branchHalfWidth +
                                        layout.branchWallWidth +
                                        layout.transitionWidth + 6.0f);
        }
    }
    return reach;
}

// Stretch a canyon along its axis toward the lowest nearby continent ground
// so the canyon has a real open mouth leading out into the lowland plain.
void extendCanyonToOpenings(DesertFeatureLayout &layout, float maxReach)
{
    if (layout.type != DesertSubBiome::Canyon)
        return;

    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(layout.cellX, layout.cellZ, layout.seed + salt);
    };

    // Search surrounding directions at multiple radii to aim +u toward the
    // lowest continent lowland around this desert site.
    float bestAngle = layout.orientation;
    float lowestScoreH = 1e9f;
    constexpr int kAngleDirs = 24;
    const float probeRadii[3] = {
        std::min(maxReach * 0.55f, 110.0f),
        std::min(maxReach * 0.80f, 175.0f),
        std::min(maxReach * 0.95f, 235.0f)
    };
    for (int ai = 0; ai < kAngleDirs; ++ai)
    {
        const float a = static_cast<float>(ai) *
                        (6.28318530718f / static_cast<float>(kAngleDirs));
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        float minAlongDir = 1e9f;
        bool blocked = false;
        for (int ri = 0; ri < 3; ++ri)
        {
            const int wx = static_cast<int>(std::floor(
                layout.centerX + ca * probeRadii[ri]));
            const int wz = static_cast<int>(std::floor(
                layout.centerZ + sa * probeRadii[ri]));
            if (VolcanicMountain::isActiveAt(wx, wz))
            {
                blocked = true;
                break;
            }
            const TerrainSample t = TerrainSampler::sample(wx, wz);
            const float h = static_cast<float>(
                ContinentTerrain::sampleHeightAt(wx, wz, t));
            minAlongDir = std::min(minAlongDir, h);
        }
        if (!blocked && minAlongDir < lowestScoreH)
        {
            lowestScoreH = minAlongDir;
            bestAngle = a;
        }
    }
    layout.orientation = bestAngle;
    layout.cosO = std::cos(bestAngle);
    layout.sinO = std::sin(bestAngle);

    const float baseHalf = layout.halfLength;
    const float margin = layout.halfWidth + layout.wallWidth +
                         layout.transitionWidth + 6.0f;

    auto scanSide = [&](float sign, float curExtent, float &outMinH) -> float
    {
        float lastFit = curExtent;
        for (float d = curExtent + 4.0f; d <= maxReach; d += 4.0f)
        {
            const float u = sign * d;
            const float v = canyonPathV(layout, u);
            const float px = layout.cosO * u - layout.sinO * v;
            const float pz = layout.sinO * u + layout.cosO * v;
            if (std::sqrt(px * px + pz * pz) + margin > maxReach)
                break;
            const int wx = static_cast<int>(std::floor(layout.centerX + px));
            const int wz = static_cast<int>(std::floor(layout.centerZ + pz));
            if (VolcanicMountain::isActiveAt(wx, wz))
                break;
            lastFit = d;
        }
        if (lastFit <= curExtent + 2.0f)
        {
            outMinH = 1e9f;
            return curExtent;
        }

        const float scanStart = std::min(lastFit,
            std::max(curExtent * 0.55f, baseHalf * 0.55f));
        float minH = 1e9f;
        float bestD = curExtent;
        bool have = false;
        for (float d = scanStart; d <= lastFit; d += 5.0f)
        {
            const float u = sign * d;
            const float v = canyonPathV(layout, u);
            const float px = layout.cosO * u - layout.sinO * v;
            const float pz = layout.sinO * u + layout.cosO * v;
            const int wx = static_cast<int>(std::floor(layout.centerX + px));
            const int wz = static_cast<int>(std::floor(layout.centerZ + pz));
            const TerrainSample t = TerrainSampler::sample(wx, wz);
            const float h = static_cast<float>(
                ContinentTerrain::sampleHeightAt(wx, wz, t));
            if (!have || h < minH - 1.0f)
            {
                minH = h;
                bestD = d;
                have = true;
            }
            else if (h <= minH + 2.0f)
            {
                if (d > bestD)
                    bestD = d;
            }
        }
        outMinH = minH;
        if (!have)
            return curExtent;
        return std::min(lastFit, std::max(curExtent, bestD + 4.0f));
    };

    float posMinH = 1e9f;
    float negMinH = 1e9f;
    layout.uMax = scanSide(1.0f, layout.uMax, posMinH);
    layout.uMin = -scanSide(-1.0f, -layout.uMin, negMinH);

    const TerrainSample ct = TerrainSampler::sample(
        static_cast<int>(std::floor(layout.centerX)),
        static_cast<int>(std::floor(layout.centerZ)));
    const float centerH = static_cast<float>(
        ContinentTerrain::sampleHeightAt(
            static_cast<int>(std::floor(layout.centerX)),
            static_cast<int>(std::floor(layout.centerZ)), ct));

    layout.canyonOpenPos = true;
    layout.canyonOpenNeg = (negMinH <= centerH - 10.0f);

    const float extPos = std::max(1.0f, layout.uMax);
    const float extNeg = std::max(1.0f, -layout.uMin);
    layout.tipTaperPos = std::clamp(
        extPos * (0.28f + 0.12f * cellRand(9136u)), 28.0f, 54.0f);
    layout.tipTaperNeg = std::clamp(
        extNeg * (0.30f + 0.14f * cellRand(9135u)), 30.0f, 60.0f);
    layout.reach = computeCanyonReach(layout);
}

struct CanyonSection
{
    bool active = false;
    float wall = 0.0f;       // 1 on carved floor, 0 at outer cliff rim
    float transition = 0.0f; // 0 inside cliff, 0..1 outer rim blend to raw
    float mask = 0.0f;
};

void evalCanyonSection(float dist, float halfWidth, float wallWidth,
                       float transitionWidth, int worldX, int worldZ,
                       int shapeSeed, int salt, CanyonSection &out)
{
    out = {};
    const float wallEnd = halfWidth + wallWidth;
    const float outer = wallEnd + transitionWidth;
    if (outer <= 0.001f || dist >= outer)
        return;

    out.active = true;
    if (dist <= halfWidth)
    {
        out.wall = 1.0f;
        out.mask = 1.0f;
        return;
    }

    if (dist < wallEnd && wallWidth > 0.001f)
    {
        const float n1 = Noise::smooth(worldX * 0.085f, worldZ * 0.085f,
                                       shapeSeed + salt + 1);
        const float n2 = Noise::smooth(worldX * 0.21f, worldZ * 0.21f,
                                       shapeSeed + salt + 2);
        const float n3 = Noise::smooth(worldX * 0.43f, worldZ * 0.43f,
                                       shapeSeed + salt + 3);
        // Warp the cliff line with multi-frequency noise so rims and wall
        // faces get chipped/notched instead of forming clean cake tiers.
        float t = (dist - halfWidth) / std::max(1.0f, wallWidth);
        t = std::clamp(t + 0.08f * n1 + 0.045f * n2 + 0.02f * n3,
                       0.0f, 1.0f);
        const float shape = 1.0f - t;

        // Randomized terrace step heights + local spatial offset so neighboring
        // ledges sit a few blocks higher/lower than adjacent ones, with a
        // gentler overall slope.
        const int stepCount = 5;
        const float scaled = shape * static_cast<float>(stepCount);
        const int stepIdx = std::clamp(
            static_cast<int>(std::floor(scaled)), 0, stepCount - 1);
        const float stepFrac = scaled - static_cast<float>(stepIdx);

        float cumWeights[stepCount + 1]{};
        cumWeights[0] = 0.0f;
        for (int s = 0; s < stepCount; ++s)
        {
            const float w = 0.55f + 0.90f * hashFloat(
                s, shapeSeed + salt, 9140u);
            cumWeights[s + 1] = cumWeights[s] + w;
        }
        const float totalW = std::max(0.001f, cumWeights[stepCount]);
        const float stepLow = cumWeights[stepIdx] / totalW;
        const float stepHigh = cumWeights[stepIdx + 1] / totalW;
        const float stepped = lerpF(stepLow, stepHigh, smoothstep01(
            std::clamp((stepFrac - 0.15f) / 0.70f, 0.0f, 1.0f)));
        const float localJitter = (n1 * 0.055f + n2 * 0.035f);

        out.wall = std::clamp(
            stepped * 0.64f + smoothstep01(shape) * 0.36f + localJitter,
            0.0f, 1.0f);
        out.mask = 1.0f;
        return;
    }

    const float t = std::clamp(
        (dist - wallEnd) / std::max(1.0f, transitionWidth), 0.0f, 1.0f);
    out.wall = 0.0f;
    out.transition = t;
    out.mask = 1.0f - smoothstep01(t);
}

int canyonSectionHeight(const CanyonSection &section, int deepFloor,
                        int rimTop, int rawTop)
{
    if (!section.active)
        return rawTop;
    if (section.wall > 0.0f)
    {
        const float h = static_cast<float>(rimTop) -
                        static_cast<float>(rimTop - deepFloor) * section.wall;
        return static_cast<int>(std::lround(h));
    }
    if (section.transition <= 0.0f)
        return rimTop;
    if (section.transition >= 1.0f)
        return rawTop;
    return static_cast<int>(std::lround(
        lerpF(static_cast<float>(rimTop), static_cast<float>(rawTop),
              smoothstep01(section.transition))));
}

void evalCanyonColumn(const DesertFeatureLayout &layout, int worldX, int worldZ,
                      const TerrainSample &terrain, int rawTop, float pDepth,
                      DesertTerrainColumnSample &out,
                      int surfaceTopOverride = -1, float rimLiftScale = 1.0f)
{
    const int surfaceTop = (surfaceTopOverride > 0) ? surfaceTopOverride : rawTop;
    const float dx = static_cast<float>(worldX) - layout.centerX;
    const float dz = static_cast<float>(worldZ) - layout.centerZ;
    const float u = dx * layout.cosO + dz * layout.sinO;
    const float v = -dx * layout.sinO + dz * layout.cosO;

    const float clampedU = std::clamp(u, layout.uMin, layout.uMax);
    const float pathV = canyonPathV(layout, clampedU);
    const float du = u - clampedU;
    const float dv = v - pathV;
    const float mainDist = std::sqrt(du * du + dv * dv);

    // Moderate canyon depth (not carved all the way down to the hell floor).
    const int baseFloorY = HellTerrain::sampleFloorHeight(worldX, worldZ);
    const int minSafeFloor = std::max(Setting::desertCanyonMinFloorY,
                                      baseFloorY + Setting::desertCanyonFloorClearance);
    int deepFloor = rawTop - static_cast<int>(std::lround(layout.canyonDepth));
    if (rawTop <= baseFloorY + 3)
    {
        deepFloor = rawTop;
    }
    else
    {
        deepFloor = std::max(deepFloor, minSafeFloor);
        deepFloor = std::min(deepFloor, rawTop - 8);
        deepFloor = std::max(deepFloor, baseFloorY + 1);
        deepFloor = std::min(deepFloor, rawTop - 1);
    }
    const int rimTop = surfaceTop +
        static_cast<int>(std::lround(layout.rimLift * std::clamp(rimLiftScale, 0.0f, 1.0f)));

    // At an open lowland end, keep the canyon mouth wide open (even flaring
    // slightly) while ramping the floor and rim to meet surfaceTop so the
    // canyon visibly opens onto the plain. At a closed end, taper to a tip.
    const int shapeSeed = static_cast<int>(layout.seed + 9130u) +
                          layout.cellX * 131 + layout.cellZ * 977;
    const bool negEnd = (u < 0.0f);
    const bool isOpenEnd = negEnd ? layout.canyonOpenNeg : layout.canyonOpenPos;
    const float tipDist = negEnd ? (u - layout.uMin) : (layout.uMax - u);
    const float tipLen = negEnd ? layout.tipTaperNeg : layout.tipTaperPos;
    const float tipRaw = (tipDist <= 0.0f || tipLen <= 0.001f)
        ? 0.0f
        : std::clamp(tipDist / tipLen, 0.0f, 1.0f);
    const float mouthRamp = smoothstep01(tipRaw);
    const float tipScale = isOpenEnd
        ? (tipDist <= -12.0f
            ? 0.0f
            : lerpF(1.32f, 1.0f, mouthRamp) *
              smoothstep01(std::clamp((tipDist + 12.0f) / 12.0f, 0.0f, 1.0f)))
        : ((tipRaw <= 0.0f) ? 0.0f : std::pow(tipRaw, 0.88f));
    const int mainDeepFloor = static_cast<int>(std::lround(
        lerpF(static_cast<float>(surfaceTop), static_cast<float>(deepFloor),
              mouthRamp)));
    const int mainRimTop = static_cast<int>(std::lround(
        lerpF(static_cast<float>(surfaceTop), static_cast<float>(rimTop),
              mouthRamp)));
    const float widthWobble = 0.80f + 0.20f *
        (0.5f + 0.5f * Noise::smooth(u * 0.032f, 0.5f,
                                     shapeSeed + 5));
    const float widthScale = tipScale * widthWobble;
    const float mainHalfWidth = layout.halfWidth * widthScale;
    const float mainWallWidth = layout.wallWidth * widthScale;
    const float mainTransitionWidth = layout.transitionWidth * widthScale;

    CanyonSection mainSection;
    evalCanyonSection(mainDist, mainHalfWidth, mainWallWidth,
                      mainTransitionWidth, worldX, worldZ,
                      shapeSeed, 0, mainSection);

    CanyonSection bestSection = mainSection;
    int bestGround = canyonSectionHeight(mainSection, mainDeepFloor,
                                         mainRimTop, surfaceTop);
    float bestMask = mainSection.active ? mainSection.mask : 0.0f;
    float bestMouthBlend = 1.0f - mouthRamp;

    if (layout.hasBranch)
    {
        const float startU = layout.branchStartU;
        const float startV = canyonPathV(layout, startU);
        const float dirX = std::cos(layout.branchLocalAngle);
        const float dirZ = std::sin(layout.branchLocalAngle);
        const float relU = u - startU;
        const float relV = v - startV;
        const float along = std::clamp(relU * dirX + relV * dirZ,
                                       0.0f, layout.branchLength);
        const float curve = layout.branchCurveAmp *
            std::sin(along * layout.branchCurveFreq + layout.branchCurvePhase);
        const float bpU = startU + dirX * along - dirZ * curve;
        const float bpV = startV + dirZ * along + dirX * curve;
        const float bdu = u - bpU;
        const float bdv = v - bpV;
        const float branchDist = std::sqrt(bdu * bdu + bdv * bdv);
        const float branchTipDist = layout.branchLength - along;
        const float branchTipLen = std::max(1.0f, layout.branchLength * 0.82f);
        const float branchTipRaw = std::clamp(
            branchTipDist / branchTipLen, 0.0f, 1.0f);
        const float branchTaper = std::pow(branchTipRaw, 0.86f);
        const float branchRamp = smoothstep01(branchTipRaw);
        const int branchDeep = static_cast<int>(std::lround(
            lerpF(static_cast<float>(surfaceTop), static_cast<float>(deepFloor),
                  branchRamp)));
        const int branchRim = static_cast<int>(std::lround(
            lerpF(static_cast<float>(surfaceTop), static_cast<float>(rimTop),
                  branchRamp)));
        const float branchWobble = 0.84f + 0.16f *
            (0.5f + 0.5f * Noise::smooth(along * 0.05f, 1.5f,
                                         shapeSeed + 6));
        const float branchScale = branchTaper * branchWobble;
        CanyonSection branchSection;
        evalCanyonSection(branchDist,
                          layout.branchHalfWidth * branchScale,
                          layout.branchWallWidth * branchScale,
                          layout.transitionWidth * branchScale,
                          worldX, worldZ, shapeSeed, 41, branchSection);
        if (branchSection.active)
        {
            const int branchGround = canyonSectionHeight(
                branchSection, branchDeep, branchRim, surfaceTop);
            bestMask = std::max(bestMask, branchSection.mask);
            if (!bestSection.active || branchGround < bestGround)
            {
                bestSection = branchSection;
                bestGround = branchGround;
                bestMouthBlend = 1.0f - branchRamp;
            }
        }
    }

    if (!bestSection.active || bestMask <= 0.0f)
        return;

    out.type = DesertSubBiome::Canyon;
    out.mask = bestMask;
    out.rawHeight = rawTop;
    out.groundTop = bestGround;
    out.waterTop = -1;
    out.transition = (bestSection.wall > 0.0f) ? 0.0f : bestSection.transition;
    // Blend the opening mouth into the lowland's actual surface materials.
    out.transition = std::max(out.transition, bestMouthBlend);
    const int carve = rawTop - bestGround;
    out.carveFactor = std::clamp(
        static_cast<float>(carve) /
            static_cast<float>(std::max(1, rawTop - deepFloor)),
        0.0f, 1.0f);

    out.surfaceBlock = strataBlock(worldX, out.groundTop, worldZ, 0, layout.seed);
    out.middleBlock = strataBlock(worldX, out.groundTop - 1, worldZ, 0, layout.seed);

    if (out.carveFactor > 0.78f)
    {
        const float floorRoll = hashFloat(worldX, worldZ,
                                          layout.seed + 9201u);
        if (floorRoll < 0.58f)
            out.surfaceBlock = BlockType::RedSand;
        else if (floorRoll < 0.86f)
            out.surfaceBlock = BlockType::Sand;
        else
            out.surfaceBlock = BlockType::Sandstone;
        out.middleBlock = BlockType::RedSand;
    }
    else if (out.transition > 0.0f)
    {
        // Dither the outer rim toward the actual surrounding biome top/middle
        // materials so the canyon blends into its neighboring biome instead of
        // ending in an abrupt rock wall.
        applyNeighborMaterialBlend(worldX, worldZ, terrain, pDepth,
                                   out.transition, 9211u,
                                   out.surfaceBlock, out.middleBlock);
    }

    // Natural rock arches across the canyon at random points along the slot.
    // They sit at the raised rim level and merge into both cliff sides.
    for (int a = 0; a < layout.archCount; ++a)
    {
        const CanyonArchDef &arch = layout.arches[a];
        const float duArch = std::abs(u - arch.u);
        if (duArch >= arch.halfWidth)
            continue;
        if (mainDist >= mainHalfWidth + mainWallWidth)
            continue;

        const float side = 1.0f - smoothstep01(
            (duArch - arch.halfWidth * 0.35f) /
            std::max(0.5f, arch.halfWidth * 0.65f));
        if (side <= 0.02f)
            continue;

        const int top = mainRimTop + static_cast<int>(std::lround(arch.lift * side));
        const float thick = arch.thickness * (0.55f + 0.45f * side);
        const int bottom = top - static_cast<int>(std::lround(thick));
        if (bottom <= out.groundTop + 3)
            continue;
        if (out.bridgeSpanCount < kMaxDesertFeatureSpans)
        {
            out.bridgeSpans[out.bridgeSpanCount++] = {bottom, top};
        }
    }
}

// Palette helper for oasis structural walls: layered travertine/gypsum
// (oasis1 style) or layered terracotta/sandstone/gypsum (oasis style).
BlockType oasisWallBlock(int worldX, int worldY, int worldZ,
                         unsigned char variant, uint32_t seed)
{
    const float strata = Noise::smooth(
        static_cast<float>(worldX) * 0.045f,
        static_cast<float>(worldZ) * 0.045f,
        static_cast<int>(seed + 9803u));
    const float band = static_cast<float>(worldY) * 0.35f + strata * 2.4f;
    const float frac = band - std::floor(band);

    if (variant == 1)
    {
        // Reference oasis.jpeg: warm terracotta/laterite/sandstone/gypsum layers.
        if (frac < 0.30f) return BlockType::Terracotta;
        if (frac < 0.52f) return BlockType::Laterite;
        if (frac < 0.78f) return BlockType::Sandstone;
        return BlockType::Gypsum;
    }

    // Reference oasis1.jpeg: bright cream/white travertine & gypsum walls.
    if (frac < 0.45f) return BlockType::Travertine;
    if (frac < 0.82f) return BlockType::Gypsum;
    return BlockType::OasisMarble;
}

bool inOasisSpillwayNotch(const DesertFeatureLayout &layout,
                          int a, int b, float qx, float qz)
{
    const int lo = std::min(a, b);
    const int hi = std::max(a, b);
    const OasisPoolCell &pa = layout.oasisPools[lo];
    const OasisPoolCell &pb = layout.oasisPools[hi];
    if (pa.isIsland || pb.isIsland)
        return false;
    if (pa.waterY == pb.waterY)
        return false;

    const float ex = pb.x - pa.x;
    const float ez = pb.z - pa.z;
    const float elen = std::sqrt(ex * ex + ez * ez);
    if (elen < 1.0f)
        return false;

    // Place cascading spillways on most downhill rims (deterministic per pair).
    if (hashFloat(lo * 31 + layout.cellX, hi * 17 + layout.cellZ, layout.seed + 9501u) > 0.78f)
        return false;

    const float nx = ex / elen;
    const float nz = ez / elen;
    const float tx = -nz;
    const float tz = nx;

    const float midX = 0.5f * (pa.x + pb.x);
    const float midZ = 0.5f * (pa.z + pb.z);
    const float off = (hashFloat(lo, hi, layout.seed + 9503u) - 0.5f) * 6.0f;
    const float relX = qx - (midX + tx * off);
    const float relZ = qz - (midZ + tz * off);
    const float tangentDist = std::abs(relX * tx + relZ * tz);
    const float halfWidth = 1.6f + 1.0f * hashFloat(lo, hi, layout.seed + 9505u);
    return tangentDist < halfWidth;
}

float oasisBoundaryRadius(const DesertFeatureLayout &layout,
                          int worldX, int worldZ, float elX, float elZ)
{
    const float angle = std::atan2(elZ, elX);
    float shape = 0.80f
        + 0.14f * std::sin(angle * 2.0f + layout.oasisPhaseA)
        + 0.11f * std::sin(angle * 3.0f + layout.oasisPhaseB)
        + 0.08f * std::sin(angle * 5.0f + layout.oasisPhaseC)
        + 0.10f * (Noise::smooth(static_cast<float>(worldX) * 0.018f,
                                 static_cast<float>(worldZ) * 0.018f,
                                 static_cast<int>(layout.seed + 9330u)) - 0.5f)
        + 0.06f * (Noise::smooth(static_cast<float>(worldX) * 0.045f,
                                 static_cast<float>(worldZ) * 0.045f,
                                 static_cast<int>(layout.seed + 9331u)) - 0.5f);
    shape = std::clamp(shape, 0.55f, 1.08f);
    return layout.outerRadius * shape;
}

void evalOasisColumn(const DesertFeatureLayout &layout, int worldX, int worldZ,
                     const TerrainSample &terrain, int rawTop, float pDepth,
                     DesertTerrainColumnSample &out)
{
    const float dx = static_cast<float>(worldX) - layout.centerX;
    const float dz = static_cast<float>(worldZ) - layout.centerZ;

    // Transform into a rotated, elongated, S-curved local frame so the oasis
    // spreads wide and organically instead of forming a circular basin.
    const float lx = dx * layout.oasisCosO + dz * layout.oasisSinO;
    const float lz = -dx * layout.oasisSinO + dz * layout.oasisCosO;
    const float uNorm = lx / std::max(1.0f, layout.outerRadius * layout.oasisStretchX);
    const float bend = layout.outerRadius * layout.oasisBendAmp *
                       std::sin(uNorm * layout.oasisBendFreq + layout.oasisBendPhase);
    const float elX = lx / std::max(0.25f, layout.oasisStretchX);
    const float elZ = (lz - bend) / std::max(0.25f, layout.oasisStretchZ);
    const float r = std::sqrt(elX * elX + elZ * elZ);
    if (r >= layout.outerRadius * 1.08f)
        return;

    // Irregular, lobed footprint around the curved elongated ellipse.
    const float boundaryR = oasisBoundaryRadius(layout, worldX, worldZ, elX, elZ);
    if (r >= boundaryR)
        return;

    const float rn = r / std::max(1.0f, boundaryR);
    const float mask = 1.0f - smoothstep01((rn - 0.68f) / 0.32f);
    if (mask <= 0.0f)
        return;

    const float edgeTransition = std::clamp((rn - 0.70f) / 0.30f, 0.0f, 1.0f);
    const unsigned char variant = static_cast<unsigned char>(layout.oasisPaletteStyle & 1);

    // Domain-warped local coordinates for organic curved Voronoi pool rims.
    const float warpX =
        (Noise::smooth(static_cast<float>(worldX) * 0.032f,
                       static_cast<float>(worldZ) * 0.032f,
                       static_cast<int>(layout.seed + 9341u)) - 0.5f) * 9.0f +
        (Noise::smooth(static_cast<float>(worldX) * 0.078f,
                       static_cast<float>(worldZ) * 0.078f,
                       static_cast<int>(layout.seed + 9342u)) - 0.5f) * 3.5f;
    const float warpZ =
        (Noise::smooth(static_cast<float>(worldX) * 0.032f,
                       static_cast<float>(worldZ) * 0.032f,
                       static_cast<int>(layout.seed + 9343u)) - 0.5f) * 9.0f +
        (Noise::smooth(static_cast<float>(worldX) * 0.078f,
                       static_cast<float>(worldZ) * 0.078f,
                       static_cast<int>(layout.seed + 9344u)) - 0.5f) * 3.5f;
    const float qx = dx + warpX;
    const float qz = dz + warpZ;

    // Nearest (i1) and second-nearest (i2) Voronoi pool cells.
    int i1 = 0;
    int i2 = 0;
    float d1Sq = std::numeric_limits<float>::max();
    float d2Sq = std::numeric_limits<float>::max();
    const int poolCount = std::max(1, layout.oasisPoolCount);
    for (int i = 0; i < poolCount; ++i)
    {
        const OasisPoolCell &p = layout.oasisPools[i];
        const float px = qx - p.x;
        const float pz = qz - p.z;
        const float dSq = px * px + pz * pz;
        if (dSq < d1Sq)
        {
            d2Sq = d1Sq;
            i2 = i1;
            d1Sq = dSq;
            i1 = i;
        }
        else if (dSq < d2Sq)
        {
            d2Sq = dSq;
            i2 = i;
        }
    }

    const OasisPoolCell &p1 = layout.oasisPools[i1];
    const OasisPoolCell &p2 = layout.oasisPools[i2];
    const float d1 = std::sqrt(d1Sq);
    const float d2 = std::sqrt(d2Sq);
    const float edgeDist = d2 - d1;

    const float rimNoise = Noise::smooth(
        static_cast<float>(worldX) * 0.09f,
        static_cast<float>(worldZ) * 0.09f,
        static_cast<int>(layout.seed + 9357u));
    const float rimW = 2.1f + rimNoise * 1.1f;

    const float patchNoise = Noise::smooth(
        static_cast<float>(worldX) * 0.06f,
        static_cast<float>(worldZ) * 0.06f,
        static_cast<int>(layout.seed + 9321u));

    out.type = DesertSubBiome::Oasis;
    out.mask = mask;
    out.rawHeight = rawTop;
    out.carveFactor = 0.0f;
    out.transition = edgeTransition;
    out.formation = 1.0f;
    out.materialVariant = variant;
    out.bridgeSpanCount = 0;

    // Outer dry terraced shelf & smooth height + material blend into surrounding biomes.
    if (rn >= 0.70f)
    {
        const float closeBlend = smoothstep01(
            std::clamp((rn - 0.70f) / 0.30f, 0.0f, 1.0f));
        const float baseY = static_cast<float>(p1.waterY + 2);
        const float targetH = lerpF(baseY, static_cast<float>(rawTop), closeBlend);
        const int targetGround = std::clamp(
            static_cast<int>(std::lround(targetH)), 8, Setting::worldHeight - 8);
        out.groundTop = targetGround;
        out.waterTop = -1;

        if (variant == 1)
        {
            // Reference oasis.jpeg: bright gypsum shelf with grass patches & warm terracotta accents.
            if (patchNoise > 0.56f && closeBlend < 0.72f)
            {
                out.surfaceBlock = BlockType::Grass;
                out.middleBlock = BlockType::MossyStone;
            }
            else if (patchNoise < 0.22f)
            {
                out.surfaceBlock = BlockType::Terracotta;
                out.middleBlock = BlockType::Laterite;
            }
            else if (patchNoise < 0.38f)
            {
                out.surfaceBlock = BlockType::Sandstone;
                out.middleBlock = BlockType::Travertine;
            }
            else
            {
                out.surfaceBlock = BlockType::Gypsum;
                out.middleBlock = BlockType::Travertine;
            }
        }
        else
        {
            // Reference oasis1.jpeg: pale travertine shelves with lush grass & mossy ledges.
            if (patchNoise > 0.38f)
            {
                out.surfaceBlock = BlockType::Grass;
                out.middleBlock = BlockType::MossyStone;
            }
            else if (patchNoise > 0.20f)
            {
                out.surfaceBlock = BlockType::Travertine;
                out.middleBlock = BlockType::Gypsum;
            }
            else
            {
                out.surfaceBlock = BlockType::Gypsum;
                out.middleBlock = BlockType::Travertine;
            }
        }

        // Dither outer shelf seamlessly into neighboring biome surface & sub-surface blocks.
        if (edgeTransition > 0.0f)
        {
            applyNeighborMaterialBlend(worldX, worldZ, terrain, pDepth,
                                       edgeTransition, 9311u,
                                       out.surfaceBlock, out.middleBlock);
        }
        return;
    }

    // Occasional elevated dry green travertine island perched between waterfalls (oasis1.jpeg).
    if (p1.isIsland)
    {
        const bool isEdge = (edgeDist < rimW + 1.2f);
        const int islandTop = std::clamp(
            p1.waterY + (isEdge ? 1 : 3), 8, Setting::worldHeight - 8);
        out.groundTop = islandTop;
        out.waterTop = -1;
        if (isEdge)
        {
            out.surfaceBlock = (variant == 1) ? BlockType::Terracotta : BlockType::Gypsum;
            out.middleBlock = (variant == 1) ? BlockType::Sandstone : BlockType::Travertine;
        }
        else
        {
            out.surfaceBlock = (patchNoise > 0.28f) ? BlockType::Grass : BlockType::Travertine;
            out.middleBlock = (patchNoise > 0.28f) ? BlockType::MossyStone : BlockType::Gypsum;
        }
        return;
    }

    // Curved retaining rim / dam wall between adjacent Voronoi pools.
    if (edgeDist < rimW)
    {
        const bool spillway = (poolCount > 1) && inOasisSpillwayNotch(layout, i1, i2, qx, qz);
        if (spillway)
        {
            if (p1.waterY > p2.waterY)
            {
                // Upper lip notch: water pours right over this carved edge.
                out.waterTop = std::clamp(p1.waterY, 8, Setting::worldHeight - 8);
                out.groundTop = std::max(8, out.waterTop - 1);
            }
            else
            {
                // Lower apron directly beneath the upper notch: vertical waterfall sheet!
                out.waterTop = std::clamp(p2.waterY, 8, Setting::worldHeight - 8);
                out.groundTop = std::max(8, p1.waterY - 1);
            }
            out.surfaceBlock = (variant == 1) ? BlockType::Terracotta : BlockType::OasisMarble;
            out.middleBlock = (variant == 1) ? BlockType::Sandstone : BlockType::Travertine;
            return;
        }

        // Solid curved rim rising above the water surface.
        const int rimY = std::clamp(p1.waterY + 1, 8, Setting::worldHeight - 8);
        out.groundTop = rimY;
        out.waterTop = -1;

        const bool grassyRim =
            (variant == 0 && edgeDist > rimW * 0.45f && patchNoise > 0.58f) ||
            (variant == 1 && edgeDist > rimW * 0.58f && patchNoise > 0.70f);
        if (grassyRim)
        {
            out.surfaceBlock = BlockType::Grass;
            out.middleBlock = BlockType::MossyStone;
        }
        else if (variant == 1)
        {
            // Crisp crimson/terracotta curved dam rim (oasis.jpeg).
            const bool coreRim = (edgeDist < rimW * 0.72f);
            out.surfaceBlock = coreRim ? BlockType::Terracotta : BlockType::Laterite;
            out.middleBlock = coreRim ? BlockType::Laterite : BlockType::Sandstone;
        }
        else
        {
            // Crisp pale white/cream travertine rim (oasis1.jpeg).
            const bool coreRim = (edgeDist < rimW * 0.65f);
            out.surfaceBlock = coreRim ? BlockType::Gypsum : BlockType::Travertine;
            out.middleBlock = BlockType::Travertine;
        }
        return;
    }

    // Pool interior: concentric stepped bathymetry rings filled with clear water.
    const float poolSpan = std::max(4.0f, p1.radius * 0.58f);
    const float poolT = smoothstep01((edgeDist - rimW) / poolSpan);
    const int poolDepth = 1 + static_cast<int>(std::floor(poolT * static_cast<float>(p1.depth)));

    out.waterTop = std::clamp(p1.waterY, 8, Setting::worldHeight - 8);
    out.groundTop = std::max(8, out.waterTop - poolDepth);

    // If right below a higher neighbor's spillway notch, keep a thin falling curtain.
    if (poolCount > 1 && p2.waterY > p1.waterY && edgeDist < rimW + 1.4f &&
        inOasisSpillwayNotch(layout, i1, i2, qx, qz))
    {
        out.waterTop = std::clamp(p2.waterY, 8, Setting::worldHeight - 8);
    }

    if (variant == 1)
    {
        // Reference oasis.jpeg: concentric warm stepped pool beds (terracotta → sandstone → siltstone).
        if (poolDepth <= 1)
        {
            out.surfaceBlock = BlockType::Terracotta;
            out.middleBlock = BlockType::Laterite;
        }
        else if (poolDepth == 2)
        {
            out.surfaceBlock = BlockType::Sandstone;
            out.middleBlock = BlockType::Travertine;
        }
        else
        {
            out.surfaceBlock = BlockType::Siltstone;
            out.middleBlock = BlockType::Gypsum;
        }
    }
    else
    {
        // Reference oasis1.jpeg: pale aqua OasisMarble & Travertine stepped pool bed for turquoise water.
        if (poolDepth <= 2)
        {
            out.surfaceBlock = BlockType::OasisMarble;
            out.middleBlock = BlockType::Gypsum;
        }
        else
        {
            out.surfaceBlock = BlockType::Travertine;
            out.middleBlock = BlockType::OasisMarble;
        }
    }
}

void evalMesaColumn(const DesertFeatureLayout &layout, int worldX, int worldZ,
                    const TerrainSample &terrain, int rawTop, float pDepth,
                    DesertTerrainColumnSample &out)
{
    const float dx = static_cast<float>(worldX) - layout.centerX;
    const float dz = static_cast<float>(worldZ) - layout.centerZ;
    const float r = std::sqrt(dx * dx + dz * dz);
    const float band = std::max(0.0f, layout.transitionWidth);
    const float totalRadius = layout.outerRadius + band;
    if (r >= totalRadius)
        return;

    const float mask = 1.0f - smoothstep01(
        (r - layout.outerRadius * 0.76f) /
        (layout.outerRadius * 0.24f + band));
    if (mask <= 0.0f)
        return;

    const float edgeTransition = (band > 0.0f)
        ? std::clamp((r - layout.outerRadius) / band, 0.0f, 1.0f)
        : 0.0f;

    float bestOffset = 0.0f;
    float bestT = 0.0f;
    BlockType bestCap = BlockType::RedSand;
    for (int i = 0; i < layout.butteCount; ++i)
    {
        const MesaButteDef &b = layout.buttes[i];
        const float bx = dx - b.offsetX;
        const float bz = dz - b.offsetZ;
        const float dist = std::sqrt(bx * bx + bz * bz);
        const float t = 1.0f - dist / std::max(1.0f, b.radius);
        if (t <= 0.0f)
            continue;

        const float flat = std::clamp(b.flatRatio, 0.35f, 0.80f);
        float q = 1.0f;
        if (t < flat)
        {
            const float u = t / flat;
            q = std::clamp(std::floor(u * static_cast<float>(b.steps) + 0.12f) /
                               static_cast<float>(b.steps),
                           0.0f, 1.0f);
        }
        const float val = b.height * q;
        if (val > bestOffset)
        {
            bestOffset = val;
            bestT = t;
            bestCap = b.cap;
        }
    }

    out.type = DesertSubBiome::Mesa;
    out.mask = mask;
    out.rawHeight = rawTop;
    out.transition = edgeTransition;
    const float fade = 1.0f - smoothstep01(edgeTransition);
    const int maxOffset = std::max(0, Setting::worldHeight - 8 - rawTop);
    const int offset = std::clamp(
        static_cast<int>(std::lround(bestOffset * fade)), 0, maxOffset);
    out.groundTop = rawTop + offset;
    out.waterTop = -1;
    out.formation = bestT;
    out.carveFactor = 0.0f;
    out.bridgeSpanCount = 0;

    if (offset > 0)
    {
        out.surfaceBlock = bestCap;
        out.middleBlock = strataBlock(worldX, out.groundTop - 1, worldZ, 1,
                                      layout.seed);
    }
    else
    {
        const float roll = hashFloat(worldX, worldZ, layout.seed + 9401u);
        out.surfaceBlock = (roll < 0.55f) ? BlockType::RedSand : BlockType::Sand;
        const float mroll = hashFloat(worldX, worldZ, layout.seed + 9402u);
        out.middleBlock = (mroll < 0.50f) ? BlockType::RedSand :
                          (mroll < 0.75f ? BlockType::Terracotta : BlockType::Sandstone);
    }

    if (edgeTransition > 0.0f)
    {
        applyNeighborMaterialBlend(worldX, worldZ, terrain, pDepth,
                                   edgeTransition, 9403u,
                                   out.surfaceBlock, out.middleBlock);
    }
}

float pointSegmentDistance(float px, float pz,
                           float ax, float az, float bx, float bz)
{
    const float vx = bx - ax;
    const float vz = bz - az;
    const float wx = px - ax;
    const float wz = pz - az;
    const float len2 = vx * vx + vz * vz;
    float t = 0.0f;
    if (len2 > 0.0001f)
        t = std::clamp((wx * vx + wz * vz) / len2, 0.0f, 1.0f);
    const float cx = ax + vx * t;
    const float cz = az + vz * t;
    const float dx = px - cx;
    const float dz = pz - cz;
    return std::sqrt(dx * dx + dz * dz);
}

void evalBadlandsColumn(const DesertFeatureLayout &layout, int worldX, int worldZ,
                        const TerrainSample &terrain, int rawTop, float pDepth,
                        DesertTerrainColumnSample &out,
                        float originOffsetX = 0.0f, float originOffsetZ = 0.0f,
                        float radiusOverride = -1.0f)
{
    const float outerR = (radiusOverride > 0.0f) ? radiusOverride : layout.outerRadius;
    const float dx = static_cast<float>(worldX) - (layout.centerX + originOffsetX);
    const float dz = static_cast<float>(worldZ) - (layout.centerZ + originOffsetZ);
    const float r = std::sqrt(dx * dx + dz * dz);
    const float band = std::max(0.0f, layout.transitionWidth);
    const float totalRadius = outerR + band;
    if (r >= totalRadius)
        return;

    const float mask = 1.0f - smoothstep01(
        (r - outerR * 0.76f) /
        (outerR * 0.24f + band));
    if (mask <= 0.0f)
        return;

    const float edgeTransition = (band > 0.0f)
        ? std::clamp((r - outerR) / band, 0.0f, 1.0f)
        : 0.0f;

    // Central badlands massif: a tall, thick mountain base under the fins.
    // Its cliff outline is chewed by multi-frequency noise and its terraces
    // vary in spacing/phase so it reads as eroded badlands, not a smooth cake.
    float bestOffset = 0.0f;
    float bestT = 0.0f;
    if (layout.massifHeight > 0.0f && layout.massifRadius > 0.0f)
    {
        const float massifEdge =
            0.13f * Noise::smooth(worldX * 0.085f, worldZ * 0.085f,
                                  static_cast<int>(layout.seed + 9502u)) +
            0.06f * Noise::smooth(worldX * 0.21f, worldZ * 0.21f,
                                  static_cast<int>(layout.seed + 9503u));
        const float massifT =
            1.0f - (r + layout.massifRadius * massifEdge) / layout.massifRadius;
        if (massifT > 0.0f)
        {
            const float crag = 0.5f + 0.5f * Noise::smooth(
                worldX * 0.105f, worldZ * 0.105f,
                static_cast<int>(layout.seed + 9504u));
            const float chip = 0.5f + 0.5f * Noise::smooth(
                worldX * 0.27f, worldZ * 0.27f,
                static_cast<int>(layout.seed + 9505u));
            const float uneven = std::pow(std::clamp(massifT, 0.0f, 1.0f), 0.86f) *
                                 (0.72f + 0.38f * crag + 0.10f * chip);
            const float stepCount = 4.0f + std::floor(crag * 2.99f);
            const float stepped =
                std::floor(uneven * stepCount + 0.25f + 0.20f * (chip - 0.5f)) /
                stepCount;
            const float profile = std::clamp(0.50f * stepped + 0.50f * uneven,
                                             0.0f, 1.0f);
            bestOffset = layout.massifHeight * profile;
            bestT = massifT;
        }
    }

    for (int i = 0; i < layout.finCount; ++i)
    {
        const BadlandsFinDef &fin = layout.fins[i];
        const float dist = pointSegmentDistance(dx, dz, fin.ax, fin.az, fin.bx, fin.bz);
        // Chipped/jagged cliff edge: low-frequency bulges plus small chips.
        const float edgeNoise =
            0.105f * Noise::smooth(worldX * 0.10f, worldZ * 0.10f,
                                   static_cast<int>(layout.seed + 9506u + i)) +
            0.055f * Noise::smooth(worldX * 0.24f, worldZ * 0.24f,
                                   static_cast<int>(layout.seed + 9507u + i)) +
            0.025f * Noise::smooth(worldX * 0.45f, worldZ * 0.45f,
                                   static_cast<int>(layout.seed + 9508u + i));
        const float t = 1.0f - (dist + fin.radius * edgeNoise) /
                                 std::max(1.0f, fin.radius);
        if (t <= 0.0f)
            continue;

        const float ridge = std::pow(std::clamp(t, 0.0f, 1.0f), 0.68f);
        const float crestNoise = 0.5f + 0.5f * Noise::smooth(
            worldX * 0.035f, worldZ * 0.035f, static_cast<int>(layout.seed + 9501u + i));
        const float chipNoise = 0.5f + 0.5f * Noise::smooth(
            worldX * 0.23f, worldZ * 0.23f, static_cast<int>(layout.seed + 9509u + i));
        const float uneven = ridge * (0.76f + 0.34f * crestNoise + 0.10f * chipNoise);
        const float stepCount = 4.0f + std::floor(crestNoise * 2.99f);
        const float stepped =
            std::floor(uneven * stepCount + 0.22f + 0.25f * (chipNoise - 0.5f)) /
            stepCount;
        const float profile = std::clamp(0.50f * stepped + 0.50f * uneven, 0.0f, 1.0f);
        const float val = fin.height * profile;
        if (val > bestOffset)
        {
            bestOffset = val;
            bestT = t;
        }
    }

    out.type = DesertSubBiome::Badlands;
    out.mask = mask;
    out.rawHeight = rawTop;
    out.transition = edgeTransition;
    const float fade = 1.0f - smoothstep01(edgeTransition);
    const int maxOffset = std::max(0, Setting::worldHeight - 8 - rawTop);
    const int offset = std::clamp(
        static_cast<int>(std::lround(bestOffset * fade)), 0, maxOffset);
    out.groundTop = rawTop + offset;
    out.waterTop = -1;
    out.formation = bestT;
    out.carveFactor = 0.0f;
    out.bridgeSpanCount = 0;

    if (offset > 0)
    {
        out.surfaceBlock = strataBlock(worldX, out.groundTop, worldZ, 2, layout.seed);
        out.middleBlock = strataBlock(worldX, out.groundTop - 1, worldZ, 2, layout.seed);
    }
    else
    {
        const float roll = hashFloat(worldX, worldZ, layout.seed + 9511u);
        out.surfaceBlock = (roll < 0.45f) ? BlockType::RedSand :
                           (roll < 0.75f ? BlockType::Sand : BlockType::Terracotta);
        const float mroll = hashFloat(worldX, worldZ, layout.seed + 9512u);
        out.middleBlock = (mroll < 0.55f) ? BlockType::Terracotta : BlockType::RedSand;
    }

    if (edgeTransition > 0.0f)
    {
        applyNeighborMaterialBlend(worldX, worldZ, terrain, pDepth,
                                   edgeTransition, 9513u,
                                   out.surfaceBlock, out.middleBlock);
    }
}

// Volcanic Mountain owns its footprint; reject desert feature candidates whose
// outer skirt would clip into it. Called only for a new best-score candidate.
bool footprintOverlapsVolcanic(float centerX, float centerZ, float reach)
{
    constexpr int kOuterSamples = 12;
    for (int i = 0; i < kOuterSamples; ++i)
    {
        const float a = static_cast<float>(i) *
                        (6.28318530718f / static_cast<float>(kOuterSamples));
        const int wx = static_cast<int>(std::floor(centerX + std::cos(a) * reach));
        const int wz = static_cast<int>(std::floor(centerZ + std::sin(a) * reach));
        if (VolcanicMountain::isActiveAt(wx, wz))
            return true;
    }
    constexpr int kInnerSamples = 8;
    const float innerRadius = reach * 0.62f;
    for (int i = 0; i < kInnerSamples; ++i)
    {
        const float a = (static_cast<float>(i) + 0.5f) *
                        (6.28318530718f / static_cast<float>(kInnerSamples));
        const int wx = static_cast<int>(std::floor(centerX + std::cos(a) * innerRadius));
        const int wz = static_cast<int>(std::floor(centerZ + std::sin(a) * innerRadius));
        if (VolcanicMountain::isActiveAt(wx, wz))
            return true;
    }
    return false;
}

DesertSubBiome peekCellFeatureType(int cellX, int cellZ, uint32_t seedBase)
{
    if (hashFloat(cellX, cellZ, seedBase + 9000u) >=
        Setting::desertFeatureSpawnChance)
        return DesertSubBiome::None;
    const float typeRoll = hashFloat(cellX, cellZ, seedBase + 9003u);
    if (typeRoll < Setting::desertFeatureCanyonShare)
        return DesertSubBiome::Canyon;
    if (typeRoll < Setting::desertFeatureCanyonShare + Setting::desertFeatureOasisShare)
        return DesertSubBiome::Oasis;
    return DesertSubBiome::Badlands;
}

bool findDesertSite(DesertFeatureLayout &layout, int cellX, int cellZ,
                    uint32_t seedBase, float maxReach, int attempts,
                    bool requireFlat, float &outBaseHeight)
{
    const float cellSize = Setting::desertFeatureCellSize;
    const float half = cellSize * 0.5f;
    const float jitter = requireFlat
        ? std::max(0.0f, half - maxReach - 6.0f)
        : (cellSize * 0.24f);
    float anchorX = (static_cast<float>(cellX) + 0.5f) * cellSize;
    float anchorZ = (static_cast<float>(cellZ) + 0.5f) * cellSize;

    // Pull neighboring Canyon / Badlands features toward their shared border
    // so adjacent rock formations fuse into a single connected landscape.
    if (!requireFlat && (layout.type == DesertSubBiome::Canyon ||
                         layout.type == DesertSubBiome::Badlands))
    {
        float pullX = 0.0f;
        float pullZ = 0.0f;
        int neighbors = 0;
        for (int dz = -1; dz <= 1; ++dz)
        {
            for (int dx = -1; dx <= 1; ++dx)
            {
                if (dx == 0 && dz == 0)
                    continue;
                const DesertSubBiome nb = peekCellFeatureType(
                    cellX + dx, cellZ + dz, seedBase);
                if (nb == DesertSubBiome::Canyon ||
                    nb == DesertSubBiome::Badlands)
                {
                    const float len = std::sqrt(
                        static_cast<float>(dx * dx + dz * dz));
                    pullX += static_cast<float>(dx) / len;
                    pullZ += static_cast<float>(dz) / len;
                    ++neighbors;
                }
            }
        }
        if (neighbors > 0)
        {
            const float pLen = std::sqrt(pullX * pullX + pullZ * pullZ);
            if (pLen > 0.01f)
            {
                anchorX += (pullX / pLen) * (cellSize * 0.26f);
                anchorZ += (pullZ / pLen) * (cellSize * 0.26f);
            }
        }
    }
    const float centerCellX = anchorX;
    const float centerCellZ = anchorZ;

    float bestScore = -1e9f;
    float bestX = 0.0f;
    float bestZ = 0.0f;
    int bestBaseHeight = 0;
    bool found = false;

    // Oases require flat lowland, which is patchy, so scan a dense staggered
    // grid across the whole cell footprint. Other features only need a handful
    // of candidates because they can use any desert terrain.
    const int totalAttempts = requireFlat ? 64 : attempts;
    for (int attempt = 0; attempt < totalAttempts; ++attempt)
    {
        float ox = 0.0f;
        float oz = 0.0f;
        if (requireFlat)
        {
            const int grid = 8;
            const int gx = attempt % grid;
            const int gz = attempt / grid;
            const float subX = (static_cast<float>(gx) + 0.5f) /
                               static_cast<float>(grid);
            const float subZ = (static_cast<float>(gz) + 0.5f) /
                               static_cast<float>(grid);
            const float jitX = (hashFloat(cellX * 31 + gx * 7,
                                          cellZ * 37 + gz * 11,
                                          seedBase + 9003u) - 0.5f) * 0.35f /
                               static_cast<float>(grid);
            const float jitZ = (hashFloat(cellX * 41 - gx * 13,
                                          cellZ * 43 + gz * 17,
                                          seedBase + 9004u) - 0.5f) * 0.35f /
                               static_cast<float>(grid);
            ox = ((subX + jitX) * 2.0f - 1.0f) * jitter;
            oz = ((subZ + jitZ) * 2.0f - 1.0f) * jitter;
        }
        else if (attempt > 0)
        {
            // Test the cell centre first so desert-core cells reliably get a
            // feature, then jittered random fallback attempts across the cell.
            const int k = attempt - 1;
            ox = (hashFloat(cellX * 17 + k * 13,
                            cellZ * 19 - k * 7,
                            seedBase + 9001u) * 2.0f - 1.0f) * jitter;
            oz = (hashFloat(cellX * 23 - k * 11,
                            cellZ * 29 + k * 5,
                            seedBase + 9002u) * 2.0f - 1.0f) * jitter;
        }
        const float candX = centerCellX + ox;
        const float candZ = centerCellZ + oz;
        const int ix = static_cast<int>(std::floor(candX));
        const int iz = static_cast<int>(std::floor(candZ));

        int rawH = 0;
        float pDepth = 0.0f;
        TerrainSample terrain{};
        const float weight = sampleDesertBaseWeight(ix, iz, rawH, terrain, pDepth);
        if (weight < 0.45f || rawH <= 45 || pDepth < 0.06f)
            continue;

        if (layout.type == DesertSubBiome::Canyon)
        {
            if (rawH < 78)
                continue;
            const int baseFloorY = HellTerrain::sampleFloorHeight(ix, iz);
            int floorY = std::max(Setting::desertCanyonMinFloorY,
                                  baseFloorY + Setting::desertCanyonFloorClearance);
            floorY = std::min(floorY, rawH - 8);
            floorY = std::max(floorY, baseFloorY + 1);
            floorY = std::min(floorY, rawH - 1);
            const int cliffHeight = rawH - floorY;
            if (cliffHeight < Setting::desertCanyonMinCliffHeight)
                continue;
            const int bodyBottom = ContinentTerrain::estimateBodyBottom(
                rawH, pDepth, ix, iz);
            if (rawH - bodyBottom < 14)
                continue;
            // Prefer high desert plateaus so the carved slot gets towering
            // cliff walls while still strongly favoring core desert climate.
            const float score = weight * 2.0f +
                static_cast<float>(cliffHeight) * 0.004f +
                static_cast<float>(rawH - bodyBottom) * 0.005f;
            if (score > bestScore &&
                !footprintOverlapsVolcanic(candX, candZ, layout.reach))
            {
                bestScore = score;
                bestX = candX;
                bestZ = candZ;
                bestBaseHeight = rawH;
                found = true;
            }
            continue;
        }

        if (layout.type == DesertSubBiome::Oasis)
        {
            const float R = layout.outerRadius;
            // Place oases on the edge of a hillside slope ("pinggir lereng"):
            // higher mountain/cliff ground on one side, lower ground dropping away
            // on the opposite side, so cascades flow naturally down the slope.
            const int minAllowedY = std::min(95, Setting::desertOasisMinSurfaceY);
            if (rawH < minAllowedY ||
                rawH > Setting::desertOasisMaxSurfaceY)
                continue;
            if (terrain.peaks > Setting::desertOasisMaxPeaks)
                continue;

            const float reqWeight = 0.50f;
            if (weight < reqWeight)
                continue;

            int minH = rawH;
            int maxH = rawH;
            long long sumH = rawH;
            int samples = 1;
            bool rejected = false;
            constexpr int kInnerPoints = 8;
            for (int sI = 0; sI < kInnerPoints && !rejected; ++sI)
            {
                const float a = (static_cast<float>(sI) + 0.5f) *
                    (6.28318530718f / static_cast<float>(kInnerPoints));
                const int sx = static_cast<int>(std::floor(candX +
                    std::cos(a) * R * 0.36f));
                const int sz = static_cast<int>(std::floor(candZ +
                    std::sin(a) * R * 0.36f));
                const TerrainSample st = TerrainSampler::sample(sx, sz);
                const int h = ContinentTerrain::sampleHeightAt(sx, sz, st);
                if (h <= 45 || h > Setting::desertOasisMaxSurfaceY)
                {
                    rejected = true;
                    break;
                }
                minH = std::min(minH, h);
                maxH = std::max(maxH, h);
                sumH += h;
                ++samples;
            }
            if (rejected)
                continue;
            if (minH < minAllowedY - 12)
                continue;
            if (maxH - minH > 72)
                continue;

            // Outer ring: probe both uphill (mountain/cliff side) and downhill
            // (drop-off side) so the oasis sits right on a hillside edge.
            int minOuter = rawH;
            int maxOuter = rawH;
            float maxMassif = terrain.mountainMassif;
            constexpr int kOuterPoints = 12;
            for (int sI = 0; sI < kOuterPoints; ++sI)
            {
                const float a = static_cast<float>(sI) *
                    (6.28318530718f / static_cast<float>(kOuterPoints));
                const int sx = static_cast<int>(std::floor(candX +
                    std::cos(a) * R * 1.15f));
                const int sz = static_cast<int>(std::floor(candZ +
                    std::sin(a) * R * 1.15f));
                const TerrainSample st = TerrainSampler::sample(sx, sz);
                const int h = ContinentTerrain::sampleHeightAt(sx, sz, st);
                minOuter = std::min(minOuter, h);
                maxOuter = std::max(maxOuter, h);
                maxMassif = std::max(maxMassif, st.mountainMassif);
            }
            if (maxOuter > Setting::desertOasisMaxSurfaceY + 20)
                continue;
            const int uphill = maxOuter - rawH;
            const int downhill = rawH - minOuter;
            const int totalSlope = maxOuter - minOuter;
            if (totalSlope < 16 || uphill < 8 || downhill < 5)
                continue;

            const int base = static_cast<int>(std::lround(
                static_cast<double>(sumH) / static_cast<double>(samples)));
            // Reward balanced slope-edge ("pinggir lereng") positions where one side
            // rises sharply and the opposite side drops down nicely.
            const float balance = static_cast<float>(std::min(uphill, downhill));
            const float score = weight * 2.0f +
                std::min(totalSlope, 70) * 0.032f +
                std::min(balance, 30.0f) * 0.045f +
                maxMassif * 0.35f;
            if (score > bestScore &&
                !footprintOverlapsVolcanic(candX, candZ, layout.reach))
            {
                bestScore = score;
                bestX = candX;
                bestZ = candZ;
                bestBaseHeight = base;
                found = true;
            }
            continue;
        }

        // Mesa / Badlands prefer low, open desert flatlands too.
        if (rawH > 280 || terrain.peaks > 0.60f)
            continue;
        const float score = weight * 2.0f - static_cast<float>(rawH) * 0.002f;
        if (score > bestScore &&
            !footprintOverlapsVolcanic(candX, candZ, layout.reach))
        {
            bestScore = score;
            bestX = candX;
            bestZ = candZ;
            bestBaseHeight = rawH;
            found = true;
        }
    }

    if (!found)
        return false;

    layout.centerX = bestX;
    layout.centerZ = bestZ;
    outBaseHeight = bestBaseHeight;
    return true;
}

void buildCanyonShape(DesertFeatureLayout &layout, int cellX, int cellZ,
                      uint32_t seedBase)
{
    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    layout.orientation = cellRand(9110u) * 6.28318530718f;
    layout.cosO = std::cos(layout.orientation);
    layout.sinO = std::sin(layout.orientation);
    layout.halfLength = static_cast<float>(Setting::desertCanyonMinHalfLength) +
        static_cast<float>(Setting::desertCanyonMaxHalfLength -
                           Setting::desertCanyonMinHalfLength) * cellRand(9111u);
    layout.halfWidth = static_cast<float>(Setting::desertCanyonMinHalfWidth) +
        static_cast<float>(Setting::desertCanyonMaxHalfWidth -
                           Setting::desertCanyonMinHalfWidth) * cellRand(9112u);
    layout.wallWidth = static_cast<float>(Setting::desertCanyonMinWallWidth) +
        static_cast<float>(Setting::desertCanyonMaxWallWidth -
                           Setting::desertCanyonMinWallWidth) * cellRand(9113u);
    layout.transitionWidth = static_cast<float>(Setting::desertCanyonMinTransitionWidth) +
        static_cast<float>(Setting::desertCanyonMaxTransitionWidth -
                           Setting::desertCanyonMinTransitionWidth) * cellRand(9114u);
    layout.rimLift = static_cast<float>(Setting::desertCanyonMinRimLift) +
        static_cast<float>(Setting::desertCanyonMaxRimLift -
                           Setting::desertCanyonMinRimLift) * cellRand(9118u);
    layout.canyonDepth = static_cast<float>(Setting::desertCanyonMinDepth) +
        static_cast<float>(Setting::desertCanyonMaxDepth -
                           Setting::desertCanyonMinDepth) * cellRand(9119u);
    layout.meanderAmp = 8.0f + 12.0f * cellRand(9115u);
    layout.meanderFreq = 0.018f + 0.014f * cellRand(9116u);
    layout.meanderPhase = cellRand(9117u) * 6.28318530718f;
    layout.tipTaperNeg = layout.halfLength * (0.28f + 0.16f * cellRand(9135u));
    layout.tipTaperPos = layout.halfLength * (0.28f + 0.16f * cellRand(9136u));

    layout.hasBranch = cellRand(9120u) < 0.55f;
    if (layout.hasBranch)
    {
        layout.branchStartU = layout.halfLength *
            (-0.45f + 0.90f * cellRand(9121u));
        const float sign = (cellRand(9122u) < 0.5f) ? -1.0f : 1.0f;
        layout.branchLocalAngle = sign * (0.55f + 0.55f * cellRand(9123u));
        layout.branchLength = 45.0f + 35.0f * cellRand(9124u);
        layout.branchHalfWidth = layout.halfWidth * (0.62f + 0.16f * cellRand(9125u));
        layout.branchWallWidth = layout.wallWidth * (0.68f + 0.18f * cellRand(9126u));
        layout.branchCurveAmp = 4.0f + 8.0f * cellRand(9127u);
        layout.branchCurveFreq = 0.032f + 0.022f * cellRand(9128u);
        layout.branchCurvePhase = cellRand(9129u) * 6.28318530718f;
    }

    layout.archCount = 0;
    const float archRoll = cellRand(9130u);
    if (archRoll < 0.55f)
        layout.archCount = 1;
    else if (archRoll < 0.78f)
        layout.archCount = 2;
    for (int a = 0; a < layout.archCount; ++a)
    {
        CanyonArchDef &arch = layout.arches[a];
        arch.u = layout.halfLength * (-0.55f + 1.10f * cellRand(9131u + a * 7u));
        arch.halfWidth = 2.4f + 2.2f * cellRand(9132u + a * 7u);
        arch.lift = 4.0f + 4.5f * cellRand(9133u + a * 7u);
        arch.thickness = 9.0f + 5.0f * cellRand(9134u + a * 7u);
    }

    layout.uMin = -layout.halfLength;
    layout.uMax = layout.halfLength;
    layout.reach = computeCanyonReach(layout);
}

void buildOasisShape(DesertFeatureLayout &layout, int cellX, int cellZ,
                     uint32_t seedBase)
{
    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    layout.outerRadius = Setting::desertOasisMinRadius +
        (Setting::desertOasisMaxRadius - Setting::desertOasisMinRadius) * cellRand(9200u);
    layout.oasisPhaseA = cellRand(9220u) * 6.28318530718f;
    layout.oasisPhaseB = cellRand(9221u) * 6.28318530718f;
    layout.oasisPhaseC = cellRand(9222u) * 6.28318530718f;

    // Elongated, sprawling, organic curved footprint with random direction (never round!).
    const float orientAngle = cellRand(9231u) * 6.28318530718f;
    layout.oasisCosO = std::cos(orientAngle);
    layout.oasisSinO = std::sin(orientAngle);
    layout.oasisStretchX = 1.65f + 0.65f * cellRand(9232u); // 1.65x .. 2.30x long
    layout.oasisStretchZ = 0.48f + 0.24f * cellRand(9233u); // 0.48x .. 0.72x narrow
    layout.oasisBendAmp = 0.24f + 0.24f * cellRand(9234u);  // strong organic curve
    layout.oasisBendFreq = 2.4f + 1.8f * cellRand(9235u);
    layout.oasisBendPhase = cellRand(9236u) * 6.28318530718f;
    layout.reach = layout.outerRadius * (layout.oasisStretchX * 1.08f + layout.oasisBendAmp * 0.5f);

    layout.oasisTerraceStart = 0.44f + 0.10f * cellRand(9223u);
    layout.oasisTerraceStep = 5.0f + 3.5f * cellRand(9224u);
    layout.oasisTerracePhase = 0.20f + 0.30f * cellRand(9225u);
    if (layout.oasisTerraceStart < 0.40f)
        layout.oasisTerraceStart = 0.40f;
    if (layout.oasisTerraceStart > 0.56f)
        layout.oasisTerraceStart = 0.56f;

    layout.oasisStyle = static_cast<int>(std::floor(cellRand(9226u) * 4.0f)) % 4;
    // Alternate between white travertine cascade (oasis1.jpeg) and terracotta-rim terrace (oasis.jpeg).
    layout.oasisPaletteStyle = (cellRand(9228u) < 0.50f) ? 0 : 1;

    // Pack 18..26 organic Voronoi pool centers spread along the wide curved oasis.
    layout.oasisPoolCount = 18 + static_cast<int>(std::floor(cellRand(9229u) * 9.0f));
    if (layout.oasisPoolCount > kMaxOasisPools)
        layout.oasisPoolCount = kMaxOasisPools;
    constexpr float kGoldenAngle = 2.399963229728653f;
    const float baseRot = cellRand(9230u) * 6.28318530718f;
    const float usableR = layout.outerRadius * 0.68f;
    for (int i = 0; i < layout.oasisPoolCount; ++i)
    {
        OasisPoolCell &p = layout.oasisPools[i];
        const float frac = (static_cast<float>(i) + 0.35f) / static_cast<float>(layout.oasisPoolCount);
        const float rad = usableR * std::sqrt(frac);
        const float jitterA = (cellRand(9240u + i * 7u) - 0.5f) * 0.48f;
        const float ang = baseRot + static_cast<float>(i) * kGoldenAngle + jitterA;
        const float lx = std::cos(ang) * rad * layout.oasisStretchX;
        const float uNorm = lx / std::max(1.0f, layout.outerRadius * layout.oasisStretchX);
        const float bend = layout.outerRadius * layout.oasisBendAmp *
                           std::sin(uNorm * layout.oasisBendFreq + layout.oasisBendPhase);
        const float lz = std::sin(ang) * rad * layout.oasisStretchZ + bend;
        // Rotate local (lx, lz) back to world offset (p.x, p.z).
        p.x = lx * layout.oasisCosO - lz * layout.oasisSinO;
        p.z = lx * layout.oasisSinO + lz * layout.oasisCosO;
        p.radius = layout.outerRadius * (0.16f + 0.09f * cellRand(9241u + i * 7u));
        p.depth = Setting::desertOasisMinDepth +
            static_cast<int>(std::floor(cellRand(9242u + i * 7u) *
                static_cast<float>(Setting::desertOasisMaxDepth - Setting::desertOasisMinDepth + 1)));
        p.isIsland = (i > 1 && cellRand(9243u + i * 7u) < 0.14f);
    }

    layout.lakeCount = 2;
    if (cellRand(9201u) < 0.45f)
        layout.lakeCount = 3;

    for (int i = 0; i < layout.lakeCount; ++i)
    {
        OasisLakeDef &lake = layout.lakes[i];
        lake.radiusX = layout.outerRadius * (0.18f + 0.09f * cellRand(9202u + i * 11u));
        lake.radiusZ = lake.radiusX * (0.58f + 0.34f * cellRand(9203u + i * 11u));
        const float angle = cellRand(9204u + i * 11u) * 6.28318530718f;
        lake.cosA = std::cos(angle);
        lake.sinA = std::sin(angle);
        lake.phase = cellRand(9205u + i * 11u) * 6.28318530718f;
        lake.depth = Setting::desertOasisMinDepth +
            static_cast<int>(std::floor(cellRand(9206u + i * 11u) *
                static_cast<float>(Setting::desertOasisMaxDepth - Setting::desertOasisMinDepth + 1)));
        lake.seed = seedBase + static_cast<uint32_t>(9210 + i * 17);
        // Keep the lake inside the inner flat shelf of the terraced basin:
        // the strongest shoreline lobe is about 1.5x the lake radius.
        const float maxOff = std::max(
            0.0f,
            layout.outerRadius * (layout.oasisTerraceStart - 0.04f) -
            lake.radiusX * 1.50f);
        const float a = cellRand(9207u + i * 11u) * 6.28318530718f;
        const float d = maxOff * (0.20f + 0.65f * cellRand(9208u + i * 11u));
        lake.offsetX = std::cos(a) * d;
        lake.offsetZ = std::sin(a) * d;
    }
}

void finalizeOasisTerraces(DesertFeatureLayout &layout)
{
    constexpr int kRingSamples = 16;
    std::vector<int> heights;
    heights.reserve(kRingSamples + 9);

    float cosA[kRingSamples]{};
    float sinA[kRingSamples]{};
    int ringH[kRingSamples]{};
    double sumH = 0.0;

    for (int i = 0; i < kRingSamples; ++i)
    {
        const float a = static_cast<float>(i) *
                        (6.28318530718f / static_cast<float>(kRingSamples));
        cosA[i] = std::cos(a);
        sinA[i] = std::sin(a);
        const int sx = static_cast<int>(std::floor(
            layout.centerX + cosA[i] * layout.outerRadius * 0.75f));
        const int sz = static_cast<int>(std::floor(
            layout.centerZ + sinA[i] * layout.outerRadius * 0.75f));
        const TerrainSample st = TerrainSampler::sample(sx, sz);
        const int h = ContinentTerrain::sampleHeightAt(sx, sz, st);
        ringH[i] = h;
        heights.push_back(h);
        sumH += static_cast<double>(h);
    }

    for (int i = 0; i < 8; ++i)
    {
        const float a = (static_cast<float>(i) + 0.5f) *
                        (6.28318530718f / 8.0f);
        const int sx = static_cast<int>(std::floor(
            layout.centerX + std::cos(a) * layout.outerRadius * 0.36f));
        const int sz = static_cast<int>(std::floor(
            layout.centerZ + std::sin(a) * layout.outerRadius * 0.36f));
        const TerrainSample st = TerrainSampler::sample(sx, sz);
        heights.push_back(ContinentTerrain::sampleHeightAt(sx, sz, st));
    }
    {
        const int cx = static_cast<int>(std::floor(layout.centerX));
        const int cz = static_cast<int>(std::floor(layout.centerZ));
        const TerrainSample st = TerrainSampler::sample(cx, cz);
        heights.push_back(ContinentTerrain::sampleHeightAt(cx, cz, st));
    }

    const double meanH = sumH / static_cast<double>(kRingSamples);
    double gradX = 0.0;
    double gradZ = 0.0;
    for (int i = 0; i < kRingSamples; ++i)
    {
        const double dh = static_cast<double>(ringH[i]) - meanH;
        gradX += static_cast<double>(cosA[i]) * dh;
        gradZ += static_cast<double>(sinA[i]) * dh;
    }
    const double gradLen = std::sqrt(gradX * gradX + gradZ * gradZ);
    if (gradLen > 1.0)
    {
        layout.oasisUphillCos = static_cast<float>(gradX / gradLen);
        layout.oasisUphillSin = static_cast<float>(gradZ / gradLen);
    }
    else
    {
        layout.oasisUphillCos = std::cos(layout.oasisPhaseA);
        layout.oasisUphillSin = std::sin(layout.oasisPhaseA);
    }

    std::sort(heights.begin(), heights.end());
    const int qCount = std::max(3, static_cast<int>(heights.size()) / 4);
    long long lowSum = 0;
    long long highSum = 0;
    for (int i = 0; i < qCount; ++i)
    {
        lowSum += heights[i];
        highSum += heights[heights.size() - 1 - i];
    }
    const int lowAvg = static_cast<int>(std::lround(
        static_cast<double>(lowSum) / static_cast<double>(qCount)));
    const int highAvg = static_cast<int>(std::lround(
        static_cast<double>(highSum) / static_cast<double>(qCount)));

    layout.oasisLowY = std::clamp(
        lowAvg,
        Setting::desertOasisMinSurfaceY - 12,
        Setting::desertOasisMaxSurfaceY - 22);
    // Dramatic cascading rise (18..34 blocks) so waterfalls read clearly between tiers.
    const int targetSpan = std::clamp(highAvg - layout.oasisLowY, 18, 34);
    layout.oasisHighY = std::min(
        layout.oasisLowY + targetSpan,
        Setting::desertOasisMaxSurfaceY + 14);
    const int span = std::max(16, layout.oasisHighY - layout.oasisLowY);
    layout.oasisTierCount = std::clamp(
        static_cast<int>(std::lround(static_cast<float>(span) / 4.2f)),
        5, 7);

    // Build randomized non-uniform terrace step heights from oasisLowY to oasisHighY.
    float stepWeights[8]{};
    float weightSum = 0.0f;
    const int steps = layout.oasisTierCount - 1;
    for (int i = 0; i < steps; ++i)
    {
        stepWeights[i] = 0.55f + 0.90f * hashFloat(
            layout.cellX + i * 7, layout.cellZ - i * 11, layout.seed + 9370u);
        weightSum += stepWeights[i];
    }
    layout.oasisTierY[0] = layout.oasisLowY;
    float accum = 0.0f;
    for (int i = 0; i < steps; ++i)
    {
        accum += stepWeights[i];
        layout.oasisTierY[i + 1] = layout.oasisLowY + static_cast<int>(
            std::lround(static_cast<float>(span) * (accum / std::max(0.001f, weightSum))));
    }
    for (int i = layout.oasisTierCount; i < 8; ++i)
        layout.oasisTierY[i] = layout.oasisHighY;

    // Assign each Voronoi pool a stepped water elevation along the uphill slope.
    const float invR = 1.0f / std::max(1.0f, layout.outerRadius);
    int lowestIdx = 0;
    int lowestY = std::numeric_limits<int>::max();
    for (int i = 0; i < layout.oasisPoolCount; ++i)
    {
        OasisPoolCell &p = layout.oasisPools[i];
        const float along = (p.x * layout.oasisUphillCos + p.z * layout.oasisUphillSin) * invR;
        const float perp = (-p.x * layout.oasisUphillSin + p.z * layout.oasisUphillCos) * invR;
        const float rn = std::sqrt(p.x * p.x + p.z * p.z) * invR;

        float u = 0.0f;
        if (layout.oasisStyle == 1)
            u = std::clamp((along + 0.42f) / 1.08f + 0.35f * perp * perp, 0.0f, 1.0f);
        else if (layout.oasisStyle == 2)
            u = std::clamp((rn - 0.10f) / 0.65f, 0.0f, 1.0f);
        else if (layout.oasisStyle == 3)
            u = std::clamp(std::abs(perp) * 1.15f + 0.22f * along, 0.0f, 1.0f);
        else
            u = std::clamp((along + 0.60f) / 1.24f + 0.12f * perp * perp, 0.0f, 1.0f);

        const int tIdx = std::clamp(
            static_cast<int>(std::floor(u * static_cast<float>(layout.oasisTierCount))),
            0, layout.oasisTierCount - 1);
        const int jitter = static_cast<int>(std::lround(
            (hashFloat(i * 13 + layout.cellX, layout.cellZ - i * 5, layout.seed + 9379u) - 0.5f) * 2.0f));
        p.waterY = std::clamp(layout.oasisTierY[tIdx] + jitter, 10, Setting::worldHeight - 10);
        if (p.waterY < lowestY)
        {
            lowestY = p.waterY;
            lowestIdx = i;
        }
    }
    // Always keep the lowest pool as a deep open basin (never a dry island).
    if (layout.oasisPoolCount > 0)
    {
        layout.oasisPools[lowestIdx].isIsland = false;
        layout.oasisPools[lowestIdx].depth = std::max(layout.oasisPools[lowestIdx].depth, 4);
    }
}

void buildMesaShape(DesertFeatureLayout &layout, int cellX, int cellZ,
                    uint32_t seedBase)
{
    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    layout.outerRadius = Setting::desertMesaMinRadius +
        (Setting::desertMesaMaxRadius - Setting::desertMesaMinRadius) * cellRand(9300u);
    layout.transitionWidth = Setting::desertMesaTransitionWidth;
    layout.reach = layout.outerRadius + layout.transitionWidth;
    layout.butteCount = 3 + static_cast<int>(std::floor(cellRand(9301u) * 4.0f));
    if (layout.butteCount > kMaxMesaButtes)
        layout.butteCount = kMaxMesaButtes;

    for (int i = 0; i < layout.butteCount; ++i)
    {
        MesaButteDef &b = layout.buttes[i];
        b.radius = layout.outerRadius * (0.15f + 0.20f * cellRand(9302u + i * 13u));
        b.height = 16.0f + 42.0f * cellRand(9303u + i * 13u);
        b.flatRatio = 0.44f + 0.26f * cellRand(9304u + i * 13u);
        b.steps = 3 + static_cast<int>(std::floor(cellRand(9305u + i * 13u) * 2.0f));
        const float capRoll = cellRand(9306u + i * 13u);
        b.cap = (capRoll < 0.45f) ? BlockType::RedSand :
                (capRoll < 0.78f ? BlockType::Sandstone : BlockType::Terracotta);
        const float angle = cellRand(9307u + i * 13u) * 6.28318530718f;
        const float maxDist = std::max(0.0f, layout.outerRadius - b.radius - 10.0f);
        const float dist = maxDist * std::sqrt(cellRand(9308u + i * 13u)) * 0.85f;
        b.offsetX = std::cos(angle) * dist;
        b.offsetZ = std::sin(angle) * dist;
    }
}

void buildBadlandsShape(DesertFeatureLayout &layout, int cellX, int cellZ,
                        uint32_t seedBase)
{
    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    layout.outerRadius = Setting::desertBadlandsMinRadius +
        (Setting::desertBadlandsMaxRadius - Setting::desertBadlandsMinRadius) * cellRand(9400u);
    layout.transitionWidth = Setting::desertBadlandsTransitionWidth;
    layout.reach = layout.outerRadius + layout.transitionWidth;
    layout.massifRadius = layout.outerRadius * (0.58f + 0.16f * cellRand(9407u));
    layout.massifHeight = Setting::desertBadlandsMinMassifHeight +
        (Setting::desertBadlandsMaxMassifHeight - Setting::desertBadlandsMinMassifHeight) *
            cellRand(9408u);
    layout.finCount = 5 + static_cast<int>(std::floor(cellRand(9401u) * 4.0f));
    if (layout.finCount > kMaxBadlandsFins)
        layout.finCount = kMaxBadlandsFins;

    for (int i = 0; i < layout.finCount; ++i)
    {
        BadlandsFinDef &f = layout.fins[i];
        // Thick rock fins (not thin blades); keep a margin for the noisy,
        // chipped cliff silhouette so the ridge stays inside the footprint.
        f.radius = 24.0f + 28.0f * cellRand(9402u + i * 17u);
        const float heightMix = std::pow(cellRand(9403u + i * 17u), 0.90f);
        f.height = Setting::desertBadlandsMinFinHeight +
            (Setting::desertBadlandsMaxFinHeight - Setting::desertBadlandsMinFinHeight) *
                heightMix;
        const float angle = cellRand(9404u + i * 17u) * 6.28318530718f;
        const float dirX = std::cos(angle);
        const float dirZ = std::sin(angle);
        const float maxHalfLen = 38.0f + 46.0f * cellRand(9405u + i * 17u);
        const float allowed = std::max(10.0f,
            layout.outerRadius - f.radius * 1.22f - 8.0f);
        const float halfLen = std::min(maxHalfLen, allowed);
        const float offMax = std::max(0.0f, allowed - halfLen);
        const float off = (cellRand(9406u + i * 17u) * 2.0f - 1.0f) * offMax * 0.55f;
        const float cx = -dirZ * off;
        const float cz = dirX * off;
        f.ax = cx - dirX * halfLen;
        f.az = cz - dirZ * halfLen;
        f.bx = cx + dirX * halfLen;
        f.bz = cz + dirZ * halfLen;
    }
}

const DesertFeatureLayout &getLayout(int cellX, int cellZ, uint32_t seedBase)
{
    struct Entry
    {
        int cellX = 0;
        int cellZ = 0;
        uint32_t seed = 0;
        bool valid = false;
        DesertFeatureLayout layout{};
    };
    constexpr int kSets = 32;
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

    DesertFeatureLayout layout{};
    layout.cellX = cellX;
    layout.cellZ = cellZ;
    layout.seed = seedBase;

    auto cellRand = [&](uint32_t salt)
    {
        return hashFloat(cellX, cellZ, seedBase + salt);
    };

    if (cellRand(9000u) < Setting::desertFeatureSpawnChance)
    {
        const float typeRoll = cellRand(9003u);
        if (typeRoll < Setting::desertFeatureCanyonShare)
            layout.type = DesertSubBiome::Canyon;
        else if (typeRoll < Setting::desertFeatureCanyonShare + Setting::desertFeatureOasisShare)
            layout.type = DesertSubBiome::Oasis;
        else
            layout.type = DesertSubBiome::Badlands;

        switch (layout.type)
        {
        case DesertSubBiome::Canyon:
            buildCanyonShape(layout, cellX, cellZ, seedBase);
            break;
        case DesertSubBiome::Oasis:
            buildOasisShape(layout, cellX, cellZ, seedBase);
            break;
        case DesertSubBiome::Badlands:
            buildBadlandsShape(layout, cellX, cellZ, seedBase);
            break;
        default:
            break;
        }

        // Allow Canyon and Badlands to reach slightly across cell borders so
        // nearby Canyon and Badlands features can connect seamlessly.
        const float reachCap = (layout.type == DesertSubBiome::Oasis)
            ? (Setting::desertFeatureCellSize * 0.5f - 8.0f)
            : (Setting::desertFeatureCellSize * 0.68f);
        const float maxReach = std::min(layout.reach, reachCap);
        layout.reach = maxReach;

        const int attempts = (layout.type == DesertSubBiome::Oasis) ? 14 : 10;
        float baseHeight = 0.0f;
        if (findDesertSite(layout, cellX, cellZ, seedBase, maxReach, attempts,
                           layout.type == DesertSubBiome::Oasis, baseHeight))
        {
            layout.spawned = true;
            if (layout.type == DesertSubBiome::Oasis)
            {
                layout.baseHeight = static_cast<int>(baseHeight);
                finalizeOasisTerraces(layout);
            }
            if (layout.type == DesertSubBiome::Canyon)
            {
                // Extend the canyon so its opening reaches lowland (and can
                // also connect with a nearby Badlands cell).
                const float cellCap = Setting::desertFeatureCellSize * 0.68f;
                extendCanyonToOpenings(layout, cellCap);
                layout.reach = std::min(computeCanyonReach(layout), cellCap);
            }
        }
    }

    slot.layout = layout;
    return slot.layout;
}

} // namespace

const char *DesertTerrain::subBiomeName(DesertSubBiome type)
{
    switch (type)
    {
    case DesertSubBiome::Canyon: return "Desert Canyon";
    case DesertSubBiome::Oasis: return "Desert Oasis";
    case DesertSubBiome::Mesa: return "Desert Mesa";
    case DesertSubBiome::Badlands: return "Desert Badlands";
    default: return "Desert";
    }
}

DesertTerrainColumnSample DesertTerrain::sampleColumn(int worldX, int worldZ,
                                                      const TerrainSample *terrainPtr,
                                                      int rawTopHint)
{
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    static thread_local int cachedX = std::numeric_limits<int>::min();
    static thread_local int cachedZ = std::numeric_limits<int>::min();
    static thread_local uint32_t cachedSeed = 0;
    static thread_local DesertTerrainColumnSample cached{};
    if (worldX == cachedX && worldZ == cachedZ && cachedSeed == seedBase)
        return cached;

    cachedX = worldX;
    cachedZ = worldZ;
    cachedSeed = seedBase;

    DesertTerrainColumnSample out{};

    // Safety net: the feature footprint must never override a volcanic column.
    if (VolcanicMountain::isActiveAt(worldX, worldZ))
    {
        cached = out;
        return cached;
    }

    TerrainSample localTerrain{};
    if (!terrainPtr)
        localTerrain = TerrainSampler::sample(worldX, worldZ);
    const TerrainSample &terrain = terrainPtr ? *terrainPtr : localTerrain;
    const int rawTop = (rawTopHint > 0)
        ? rawTopHint
        : ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
    if (rawTop <= 40)
    {
        cached = out;
        return cached;
    }

    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);

    const float cellSize = Setting::desertFeatureCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));

    DesertTerrainColumnSample bestCanyon{};
    const DesertFeatureLayout *bestCanyonLayout = nullptr;
    DesertTerrainColumnSample bestBadlands{};
    DesertTerrainColumnSample bestOasis{};

    for (int dcz = -1; dcz <= 1; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const DesertFeatureLayout &layout = getLayout(
                baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;

            const float dx = static_cast<float>(worldX) - layout.centerX;
            const float dz = static_cast<float>(worldZ) - layout.centerZ;
            const float distSq = dx * dx + dz * dz;
            const float reachLimit = layout.reach + 4.0f;
            if (distSq > reachLimit * reachLimit)
                continue;

            if (layout.type == DesertSubBiome::Canyon)
            {
                DesertTerrainColumnSample cand{};
                evalCanyonColumn(layout, worldX, worldZ, terrain, rawTop, pDepth, cand);
                if (cand.active())
                {
                    // Merge overlapping Canyons by preferring the deeper carved
                    // slot/wall so adjacent canyons form a connected network.
                    const bool betterCarve = !bestCanyon.active() ||
                        (cand.carveFactor > bestCanyon.carveFactor + 0.05f) ||
                        (std::abs(cand.carveFactor - bestCanyon.carveFactor) <= 0.05f &&
                         cand.groundTop < bestCanyon.groundTop) ||
                        (cand.carveFactor == 0.0f && bestCanyon.carveFactor == 0.0f &&
                         cand.mask > bestCanyon.mask);
                    if (betterCarve)
                    {
                        bestCanyon = cand;
                        bestCanyonLayout = &layout;
                    }
                }
            }
            else if (layout.type == DesertSubBiome::Badlands)
            {
                DesertTerrainColumnSample cand{};
                evalBadlandsColumn(layout, worldX, worldZ, terrain, rawTop, pDepth, cand);
                if (cand.active())
                {
                    // Fuse overlapping Badlands massifs smoothly into one range.
                    if (!bestBadlands.active() || cand.groundTop > bestBadlands.groundTop)
                    {
                        const float prevMask = bestBadlands.mask;
                        const float prevForm = bestBadlands.formation;
                        bestBadlands = cand;
                        bestBadlands.mask = std::max(prevMask, cand.mask);
                        bestBadlands.formation = std::max(prevForm, cand.formation);
                    }
                    else
                    {
                        bestBadlands.mask = std::max(bestBadlands.mask, cand.mask);
                        bestBadlands.formation = std::max(bestBadlands.formation, cand.formation);
                    }
                }
            }
            else if (layout.type == DesertSubBiome::Oasis)
            {
                DesertTerrainColumnSample cand{};
                evalOasisColumn(layout, worldX, worldZ, terrain, rawTop, pDepth, cand);
                if (cand.active() && cand.mask > bestOasis.mask)
                    bestOasis = cand;
            }
        }
    }

    // Connect nearby Badlands and Canyon: when both overlap, let the Canyon
    // carve seamlessly through the Badlands massif/fins.
    if (bestCanyonLayout != nullptr && bestBadlands.active())
    {
        DesertTerrainColumnSample carved{};
        evalCanyonColumn(*bestCanyonLayout, worldX, worldZ, terrain, rawTop, pDepth,
                         carved, bestBadlands.groundTop,
                         1.0f - std::clamp(bestBadlands.formation, 0.0f, 1.0f));
        if (carved.active())
        {
            out = carved;
            if (carved.carveFactor <= 0.22f)
            {
                out.type = DesertSubBiome::Badlands;
                out.formation = bestBadlands.formation;
                out.surfaceBlock = bestBadlands.surfaceBlock;
                out.middleBlock = bestBadlands.middleBlock;
            }
        }
        else
        {
            out = bestBadlands;
        }
    }
    else
    {
        if (bestCanyon.active() && bestCanyon.mask >= out.mask)
            out = bestCanyon;
        if (bestBadlands.active() && bestBadlands.mask > out.mask)
            out = bestBadlands;
        if (bestOasis.active() && bestOasis.mask > out.mask)
            out = bestOasis;
    }

    if (!out.active())
        out = DesertTerrainColumnSample{};

    cached = out;
    return cached;
}

bool DesertTerrain::isActiveAt(int worldX, int worldZ)
{
    // Broad-phase: only sample the column when a nearby feature layout's
    // footprint actually reaches it. This keeps lake/stream layout scans from
    // paying for full desert feature evaluation across the whole macro cell.
    const uint32_t seedBase = static_cast<uint32_t>(Setting::seed);
    const float cellSize = Setting::desertFeatureCellSize;
    const int baseCellX = static_cast<int>(std::floor(static_cast<float>(worldX) / cellSize));
    const int baseCellZ = static_cast<int>(std::floor(static_cast<float>(worldZ) / cellSize));

    for (int dcz = -1; dcz <= 1; ++dcz)
    {
        for (int dcx = -1; dcx <= 1; ++dcx)
        {
            const DesertFeatureLayout &layout = getLayout(
                baseCellX + dcx, baseCellZ + dcz, seedBase);
            if (!layout.spawned)
                continue;
            const float dx = static_cast<float>(worldX) - layout.centerX;
            const float dz = static_cast<float>(worldZ) - layout.centerZ;
            const float reachLimit = layout.reach + 4.0f;
            if (dx * dx + dz * dz <= reachLimit * reachLimit)
                return sampleColumn(worldX, worldZ).active();
        }
    }
    return false;
}

int DesertTerrain::applyTerrainHeight(int rawHeight,
                                      const DesertTerrainColumnSample &sample)
{
    if (!sample.active())
        return rawHeight;
    const int delta = sample.highestSolidTop() - sample.rawHeight;
    return std::clamp(rawHeight + delta, 1, Setting::worldHeight - 4);
}

BlockType DesertTerrain::sampleGroundBlock(int worldX, int worldZ, int y,
                                           const DesertTerrainColumnSample &sample)
{
    if (!sample.active() || y > sample.groundTop)
        return BlockType::Stone;
    if (y == sample.groundTop)
        return sample.surfaceBlock;

    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    if (sample.type == DesertSubBiome::Oasis)
    {
        if (y >= sample.groundTop - 2)
        {
            if (sample.transition <= 0.15f && sample.materialVariant == 0 &&
                y == sample.groundTop - 1 &&
                hashFloat3D(worldX, y, worldZ, seed + 9702u) < 0.35f)
                return BlockType::OasisMarble;
            return sample.middleBlock;
        }
        // Fade exposed side-wall rock into plain Stone along the outer transition
        // skirt so the oasis blends smoothly into neighboring biomes.
        if (sample.transition > 0.0f)
        {
            const float wallBlend = smoothstep01(sample.transition);
            if (hashFloat3D(worldX, y, worldZ, seed + 9709u) < wallBlend)
                return BlockType::Stone;
        }
        // Layered retaining wall bands matching either oasis1 (white travertine) or oasis (terracotta rim).
        if (sample.formation >= 0.5f)
        {
            return oasisWallBlock(worldX, y, worldZ, sample.materialVariant, seed);
        }
        return BlockType::Stone;
    }

    const int palette = canyonPalette(sample.type);
    if (sample.type == DesertSubBiome::Canyon)
    {
        if (sample.transition > 0.0f && y >= sample.groundTop - 1)
        {
            return (y == sample.groundTop) ? sample.surfaceBlock
                                           : sample.middleBlock;
        }
        if (sample.carveFactor > 0.78f && y >= sample.groundTop - 2)
        {
            const float roll = hashFloat3D(worldX, y, worldZ, seed + 9601u);
            if (roll < 0.55f) return BlockType::RedSand;
            if (roll < 0.84f) return BlockType::Sand;
            return BlockType::Sandstone;
        }
        return strataBlock(worldX, y, worldZ, palette, seed);
    }

    // Mesa / Badlands: raised rock formations are fully banded, while the
    // flat desert floor keeps normal surface/middle layers above Stone.
    if (sample.groundTop > sample.rawHeight)
    {
        if (y > sample.rawHeight)
            return strataBlock(worldX, y, worldZ, palette, seed);
        return BlockType::Stone;
    }

    if (y >= sample.groundTop - 3)
        return sample.middleBlock;
    return BlockType::Stone;
}

BlockType DesertTerrain::sampleBridgeBlock(int worldX, int worldZ, int y,
                                           const DesertTerrainColumnSample &sample)
{
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    for (int i = 0; i < sample.bridgeSpanCount; ++i)
    {
        if (sample.bridgeSpans[i].topY == y)
        {
            const float roll = hashFloat(worldX, worldZ, seed + 9611u);
            if (roll < 0.50f) return BlockType::Sandstone;
            if (roll < 0.76f) return BlockType::Siltstone;
            if (roll < 0.90f) return BlockType::BandedSandstone;
            return BlockType::Travertine;
        }
    }
    (void)worldZ;
    return strataBlock(worldX, y, worldZ, 0, seed);
}

BlockType DesertTerrain::sampleBlockAt(int worldX, int worldZ, int y,
                                       const DesertTerrainColumnSample &sample)
{
    if (!sample.active())
        return BlockType::Air;
    if (const DesertFeatureSpan *span = sample.bridgeSpanAt(y))
    {
        (void)span;
        return sampleBridgeBlock(worldX, worldZ, y, sample);
    }
    if (y > sample.groundTop)
        return BlockType::Air;
    return sampleGroundBlock(worldX, worldZ, y, sample);
}

LiquidType DesertTerrain::sampleLiquidAt(int worldX, int worldZ, int y,
                                          const DesertTerrainColumnSample &sample)
{
    if (!sample.active())
        return LiquidType::None;
    if (const DesertFeatureSpan *span = sample.bridgeSpanAt(y))
        return LiquidType::None;
    if (y > sample.groundTop && y <= sample.waterTop)
        return LiquidType::Water;
    return LiquidType::None;
}
