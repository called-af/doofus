#include "ContinentTerrain.h"

#include "../noise/FBMNoise.h"
#include "../noise/RidgeNoise.h"
#include "../noise/Noise.h"
#include "RockPalette.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>

namespace
{
inline float smoothstep01(float value)
{
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

BlockType pickHellBlendBlock(int worldX, int worldZ, int y,
                             const float patch)
{
    const float pick = RockPalette::dither3(worldX, y, worldZ, 8441u);
    BlockType base;
    if (pick < 0.48f)
        base = BlockType::Basalt;
    else if (pick < 0.62f)
        base = BlockType::Obsidian;
    else if (pick < 0.74f)
        base = BlockType::Ash;
    else if (pick < 0.84f)
        base = BlockType::Cinder;
    else if (pick < 0.92f)
        base = BlockType::Scoria;
    else if (pick < 0.97f)
        base = BlockType::SulfurStone;
    else
        base = BlockType::SmolderRock;
    return RockPalette::hellBodyBlock(worldX, worldZ, y, base, patch);
}
} // namespace

int ContinentTerrain::computeBaseHeight(const TerrainSample &t)
{
    int floorH = 14 + static_cast<int>(t.continentalness * 6.0f);
    if (t.river < Setting::riverThreshold)
    {
        const float rf = 1.0f - (t.river / Setting::riverThreshold);
        floorH -= static_cast<int>(rf * rf * 6.0f);
    }
    return std::clamp(floorH, 3, Chunk::HEIGHT - 1);
}

int ContinentTerrain::applyErosion(int h, const TerrainSample &t)
{
    float erosionMult = 1.0f - (t.plateau * 0.8f);
    erosionMult = std::max(0.2f, erosionMult);
    return h - static_cast<int>(t.erosion * Setting::erosionStrength * erosionMult);
}

int ContinentTerrain::estimateBodyBottom(int topHeight, float pDepth, int worldX, int worldZ)
{
    constexpr int maxThickness = 80;
    // One-block body slab at the outermost rim: the edge is already a very
    // thin ledge and the hole field removes most of its outer fringe.
    constexpr int minThickness = 1;

    // pDepth raw (0..1): tepi kecil → tipis, tengah besar → tebal
    const float thicknessFactor = std::pow(pDepth, Setting::rimThinPower);
    int bodyThickness =
        minThickness +
        static_cast<int>(thicknessFactor * (maxThickness - minThickness));

    // Variasi organik per-kolom (satu tap value-noise murah). Hanya mengikis
    // ketebalan (tidak pernah menambah) dan memudar ke arah tepi luar, jadi
    // rim paling luar dijamin tepat satu block.
    const float outerTaper = std::min(1.0f, thicknessFactor * 8.0f);
    const float rimVariationAmp =
        (1.0f - thicknessFactor) * outerTaper * Setting::rimVariationAmp;
    const float rimNoise = Noise::smooth(
        worldX * Setting::rimVariationScale,
        worldZ * Setting::rimVariationScale,
        Setting::seed + 2200);
    const float thinAmount =
        std::max(0.0f, Setting::rimThinBias - rimNoise * 0.5f);
    const int rimCarve = static_cast<int>(thinAmount * rimVariationAmp);
    bodyThickness = std::max(minThickness, bodyThickness - rimCarve);

    return topHeight - bodyThickness;
}

int ContinentTerrain::sampleHeightAt(int worldX, int worldZ, const TerrainSample &t)
{
    const float raw = (t.plateau - Setting::plateauThreshold) / (1.0f - Setting::plateauThreshold);
    const float pDepth = std::clamp(raw, 0.0f, 1.0f);
    const float smoothDepth = pDepth * pDepth * (3.0f - 2.0f * pDepth);

    if (smoothDepth < Setting::islandEdgeCutoff)
        return 0;

    const float variation = (FBMNoise::generate((worldX + 54321) * 0.0018f,
                                                (worldZ + 12345) * 0.0018f,
                                                3, 0.5f, 0.5f, Setting::seed + 225) + 1.0f) * 0.5f;
    const int flatHeight = std::clamp(100 + static_cast<int>(variation * 100.0f), 100, 280);
    int height = flatHeight;

    const float zoneDepth = Setting::continentEdgeZoneDepth;
    if (smoothDepth > zoneDepth)
    {
        // ── INNER ZONE: bukit + puncak ──────────────────────────────────
        const float blend = (smoothDepth - zoneDepth) / (1.0f - zoneDepth);
        const float smoothBlend = blend * blend * (3.0f - 2.0f * blend);

        // Lifted peaks: ganti raw ridge dengan (1-(1-p)^2) supaya
        // valley antar dua puncak tidak ikut drop tajam (saddle fill)
        const float rawPeaks = std::max(0.0f, t.peaks);
        const float liftedPeaks = 1.0f - (1.0f - rawPeaks) * (1.0f - rawPeaks * Setting::saddleFillStrength);

        const float peakBlend = std::max(0.0f, (blend - Setting::mountainCoreThreshold) /
                                               (1.0f - Setting::mountainCoreThreshold));
        height += static_cast<int>(smoothBlend * 60.0f) +
                  static_cast<int>(peakBlend * std::sqrt(liftedPeaks) * Setting::peakHeight);
    }
    else
    {
        // ── EDGE ZONE: tepi makin tipis, ragged, dan bolong-bolong ───────
        height += static_cast<int>(t.erosion * 0.5f);

        const float edgeFactor = 1.0f - (smoothDepth / zoneDepth);
        const float edgeSmooth = edgeFactor * edgeFactor;

        const float undulation = FBMNoise::generate(
            worldX * Setting::edgeUndulationScale, worldZ * Setting::edgeUndulationScale,
            3, 0.55f, 1.0f, Setting::seed + 1500);
        height += static_cast<int>(undulation * edgeSmooth * Setting::edgeUndulationAmp);

        const float cliffRidge = RidgeNoise::generate(
            worldX * Setting::edgeCliffScale, worldZ * Setting::edgeCliffScale,
            2, 0.5f, 1.0f, Setting::seed + 1600);
        const float cliffDrop = std::max(0.0f, 0.6f - cliffRidge);
        height -= static_cast<int>(cliffDrop * edgeSmooth * Setting::edgeCliffDrop);

        const float bump = FBMNoise::generate(
            worldX * Setting::edgeBumpScale, worldZ * Setting::edgeBumpScale,
            2, 0.5f, 1.0f, Setting::seed + 1700);
        height += static_cast<int>(bump * edgeSmooth * Setting::edgeBumpAmp);

        // Outer rim makin keluar makin berlubang. Memakai field yang sudah
        // di-sample (bump + undulation) supaya tidak menambah FBM berat.
        if (smoothDepth < Setting::islandEdgeHoleDepth)
        {
            const float holeSpan = Setting::islandEdgeHoleDepth - Setting::islandEdgeCutoff;
            const float outward = 1.0f - std::clamp(
                (smoothDepth - Setting::islandEdgeCutoff) / holeSpan, 0.0f, 1.0f);
            const float holeField = bump * 0.65f + undulation * 0.35f;
            const float holeCut = -1.0f + (Setting::islandEdgeHoleCut + 1.0f) * outward;
            if (holeField < holeCut)
                return 0;
        }

        // Satu tap value-noise murah untuk crag; fracture finer reuse
        // bump * undulation jadi tidak ada FBM/Ridge tambahan.
        const float crag = Noise::smooth(
            worldX * Setting::edgeCragScale, worldZ * Setting::edgeCragScale,
            Setting::seed + 1800);
        height += static_cast<int>(crag * edgeSmooth * Setting::edgeCragAmp);
        height += static_cast<int>(bump * undulation * edgeSmooth * Setting::edgeFractureAmp);
    }

    // MOUNTAIN MASSIF — gunung besar, hanya tumbuh di daratan cukup dalam
    if (smoothDepth > 0.25f && t.mountainMassif > Setting::massifThreshold)
    {
        const float massifRaw = (t.mountainMassif - Setting::massifThreshold) /
                                (1.0f - Setting::massifThreshold);
        const float massifCurve = std::pow(massifRaw, Setting::massifSharpness);
        // Depth gate: gunung lebih tinggi di tengah daratan
        const float depthGate = std::clamp((smoothDepth - 0.25f) / 0.75f, 0.0f, 1.0f);
        height += static_cast<int>(massifCurve * depthGate * Setting::massifMaxHeight);
    }

    return std::clamp(applyErosion(height, t), flatHeight - 4, Chunk::HEIGHT - 2);
}

int ContinentTerrain::minBodyBottomY(int baseFloorY)
{
    // Match the original continent-body floor clamp so the foot can still
    // bridge all the way down to hell.
    return baseFloorY + 12;
}

int ContinentTerrain::stemBottomY(int worldX, int worldZ, int baseFloorY)
{
    (void)worldX;
    (void)worldZ;
    // Stem starts on the first block above the hell floor, so continent and
    // hell stay connected (tidak ngambang).
    return baseFloorY + 1;
}

bool ContinentTerrain::isStemSolidAt(int worldX, int worldZ, int y, float pDepth,
                                     int stemBottom, int stemTop)
{
    if (y < stemBottom || y >= stemTop)
        return false;

    const int stemHeight = stemTop - stemBottom;
    if (stemHeight <= 0)
        return false;

    // Trim the outermost stem columns. Only the low foot fillet below may
    // spill outward into the blend band; the rest stays trimmed.
    const float edgeDepth = Setting::islandStemEdgeDepth;
    const float blendBand = std::max(0.0f, Setting::islandStemBlendBand);
    const float outerDepth = std::max(0.0f, edgeDepth - blendBand);
    if (pDepth < outerDepth)
        return false;

    const int dy = y - stemBottom;
    const int blendHeight = (blendBand > 0.0f)
        ? std::min(std::max(1, Setting::islandStemBlendHeight),
                   std::max(1, stemHeight / 2))
        : 0;
    if (pDepth < edgeDepth && dy >= blendHeight)
        return false;

    const float tNorm =
        static_cast<float>(dy) / static_cast<float>(stemHeight);
    const float midDist = std::abs(tNorm - 0.5f) * 2.0f;

    // Keep the original hourglass waist depth while narrowing the flared ends
    // to islandStemEdgeDepth instead of the full continent rim cutoff.
    const float waistDepth = Setting::islandStemWaistDepth;
    float baseRequiredDepth =
        waistDepth + (edgeDepth - waistDepth) * (midDist * midDist);

    float noiseWeight = 1.0f;
    if (blendHeight > 0 && dy < blendHeight)
    {
        // Single continuous foot fillet: at dy=0 the required depth is
        // outerDepth (widest footprint, sitting one block above hell) and it
        // ramps smoothly into the hourglass foot at dy=blendHeight. Heights
        // therefore stay continuous across the old stem edge.
        const float tBlend =
            static_cast<float>(dy) / static_cast<float>(blendHeight);
        const float tAtBlend =
            static_cast<float>(blendHeight) / static_cast<float>(stemHeight);
        const float midAtBlend = std::max(0.0f, 1.0f - 2.0f * tAtBlend);
        const float reqAtBlend =
            waistDepth + (edgeDepth - waistDepth) * (midAtBlend * midAtBlend);
        const float footRequiredDepth =
            outerDepth + (reqAtBlend - outerDepth) * tBlend;
        baseRequiredDepth = std::min(baseRequiredDepth, footRequiredDepth);

        // Fade rock noise out toward the floor so adjacent foot columns do
        // not jump in height where they meet the hell floor.
        noiseWeight = smoothstep01(tBlend);
    }

    // Noise only perturbs the threshold by at most [-0.11, +0.07] * weight.
    // Away from that narrow band the result is deterministic, so skip the
    // expensive FBM/Ridge taps entirely. Near the floor noiseWeight reaches
    // zero and the foot shape is fully deterministic.
    const float maxNoise = 0.07f * noiseWeight;
    const float minNoise = -0.11f * noiseWeight;
    if (pDepth >= baseRequiredDepth + maxNoise)
        return true;
    if (pDepth < baseRequiredDepth + minNoise)
        return false;

    const float rockDetail =
        FBMNoise::generate(worldX * 0.05f + y * 0.15f, worldZ * 0.05f + y * 0.15f,
                           2, 0.5f, 0.5f, Setting::seed + 777) * 0.07f;
    const float verticalRidge =
        RidgeNoise::generate(static_cast<float>(worldX),
                             static_cast<float>(worldZ + y * 2),
                             2, 0.5f, 0.03f, Setting::seed + 888) * 0.04f;

    return pDepth >= baseRequiredDepth +
                          (rockDetail - verticalRidge) * noiseWeight;
}

BlockType ContinentTerrain::blendBaseBlock(int worldX, int worldZ, int y,
                                           int baseFloorY, float pDepth,
                                           BlockType normalBlock)
{
    (void)pDepth;
    const int blendHeight = Setting::continentBaseBlendHeight;
    if (blendHeight <= 0 || normalBlock == BlockType::Air ||
        normalBlock == BlockType::Grass || normalBlock == BlockType::Dirt)
        return normalBlock;

    const int rise = y - (baseFloorY + 1);
    if (rise < 0 || rise >= blendHeight)
        return normalBlock;

    // Bottom is mostly hell rock, fading upward into the normal continent
    // material through per-block dithering (no flat horizontal seam).
    const float t = 1.0f - static_cast<float>(rise) /
                              static_cast<float>(blendHeight);
    const float chance = smoothstep01(t) * Setting::continentBaseBlendStrength;
    if (RockPalette::dither3(worldX, y, worldZ, 8440u) >= chance)
        return normalBlock;

    const float patch = RockPalette::bodyPatch(worldX, worldZ);
    return pickHellBlendBlock(worldX, worldZ, y, patch);
}

int ContinentTerrain::sampleBodyBottomAt(int worldX, int worldZ, const TerrainSample &t, int baseFloorY)
{
    const int topHeight = sampleHeightAt(worldX, worldZ, t);
    if (topHeight <= 0)
        return 0;

    const float raw = (t.plateau - Setting::plateauThreshold) / (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);

    return std::max(minBodyBottomY(baseFloorY),
                    estimateBodyBottom(topHeight, pDepth, worldX, worldZ));
}

bool ContinentTerrain::isSolidAt(int worldX, int worldZ, int y, const TerrainSample &t, int baseFloorY)
{
    // Same canonical surface height as generation and the LOD mesher. This
    // also handles the double-smoothstep edge cutoff in one place.
    const int topHeight = sampleHeightAt(worldX, worldZ, t);
    if (topHeight <= 0 || y > topHeight)
        return false;

    const float raw = (t.plateau - Setting::plateauThreshold) / (1.0f - Setting::plateauThreshold);
    const float pClamped = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pClamped * pClamped * (3.0f - 2.0f * pClamped);

    const int bodyBottom = std::max(minBodyBottomY(baseFloorY),
                                    estimateBodyBottom(topHeight, pDepth, worldX, worldZ));
    if (y >= bodyBottom)
        return true;

    // Hourglass stem support — connected to the hell floor and shared with
    // the mesher so collision and LOD match the voxel terrain.
    const int stemTop = bodyBottom;
    const int stemBottom = stemBottomY(worldX, worldZ, baseFloorY);
    return isStemSolidAt(worldX, worldZ, y, pDepth, stemBottom, stemTop);
}

void ContinentTerrain::generateColumnBase(Chunk &chunk, int x, int z, int worldX, int worldZ,
                                          const TerrainSample &terrain, float pDepth, int baseFloorY)
{
    // Single source of truth for the continent height. This keeps the voxel
    // generator, collision, LOD mesher and height queries in sync (including
    // the rough edge crag/fracture detail).
    const int h = sampleHeightAt(worldX, worldZ, terrain);
    if (h <= 0)
        return;

    chunk.heightMap[x][z] = h;

    // Body stays above hell, and the stem extends down to the hell floor so
    // the continent foot stays connected instead of floating.
    const int bodyBottom = std::max(minBodyBottomY(baseFloorY),
                                    estimateBodyBottom(h, pDepth, worldX, worldZ));

    if (bodyBottom < h)
    {
        const int blendTopY = baseFloorY + 1 + Setting::continentBaseBlendHeight;
        for (int y = bodyBottom; y <= h; ++y)
        {
            chunk.blocks[x][y][z] = (y <= blendTopY)
                ? blendBaseBlock(worldX, worldZ, y, baseFloorY, pDepth,
                                 BlockType::Stone)
                : BlockType::Stone;
        }

        const int stemTop = bodyBottom;
        const int stemBottom = stemBottomY(worldX, worldZ, baseFloorY);
        for (int y = stemBottom; y < stemTop; ++y)
        {
            if (isStemSolidAt(worldX, worldZ, y, pDepth, stemBottom, stemTop))
            {
                chunk.blocks[x][y][z] = (y <= blendTopY)
                    ? blendBaseBlock(worldX, worldZ, y, baseFloorY, pDepth,
                                     BlockType::Stone)
                    : BlockType::Stone;
            }
        }
    }
}

void ContinentTerrain::generateColumnSurface(Chunk &chunk, int x, int z, int y, int worldX, int worldZ,
                                             Biome* biome, int &layerDepth)
{
    chunk.blocks[x][y][z] = biome->getTopBlock();
    layerDepth = 3;
}
