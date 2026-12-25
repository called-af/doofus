#include "ContinentTerrain.h"

#include "../noise/FBMNoise.h"
#include "../noise/RidgeNoise.h"
#include "../noise/Noise.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>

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

    // The foot block always touches the hell floor, so even the thinnest rim
    // columns stay connected instead of floating above hell.
    if (y == stemBottom)
        return true;

    const float tNorm =
        static_cast<float>(y - stemBottom) / static_cast<float>(stemHeight);
    const float midDist = std::abs(tNorm - 0.5f) * 2.0f;

    constexpr float waistRatio = 0.55f;
    const float shapeFactor =
        waistRatio + (1.0f - waistRatio) * (midDist * midDist);
    const float baseRequiredDepth =
        1.0f - shapeFactor * (1.0f - Setting::islandEdgeCutoff);

    // Noise only perturbs the threshold by at most [-0.11, +0.07]. Away from
    // that narrow band the result is deterministic, so skip the expensive
    // FBM/Ridge taps entirely. This is exact and removes most stem noise
    // sampling during chunk generation, collision and LOD meshing.
    if (pDepth >= baseRequiredDepth + 0.07f)
        return true;
    if (pDepth < baseRequiredDepth - 0.11f)
        return false;

    const float rockDetail =
        FBMNoise::generate(worldX * 0.05f + y * 0.15f, worldZ * 0.05f + y * 0.15f,
                           2, 0.5f, 0.5f, Setting::seed + 777) * 0.07f;
    const float verticalRidge =
        RidgeNoise::generate(static_cast<float>(worldX),
                             static_cast<float>(worldZ + y * 2),
                             2, 0.5f, 0.03f, Setting::seed + 888) * 0.04f;

    return pDepth >= baseRequiredDepth + rockDetail - verticalRidge;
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
        for (int y = bodyBottom; y <= h; ++y)
            chunk.blocks[x][y][z] = BlockType::Stone;

        const int stemTop = bodyBottom;
        const int stemBottom = stemBottomY(worldX, worldZ, baseFloorY);
        for (int y = stemBottom; y < stemTop; ++y)
        {
            if (isStemSolidAt(worldX, worldZ, y, pDepth, stemBottom, stemTop))
                chunk.blocks[x][y][z] = BlockType::Stone;
        }
    }
}

void ContinentTerrain::generateColumnSurface(Chunk &chunk, int x, int z, int y, int worldX, int worldZ,
                                             Biome* biome, int &layerDepth)
{
    chunk.blocks[x][y][z] = biome->getTopBlock();
    layerDepth = 3;
}
