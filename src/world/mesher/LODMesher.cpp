#include "LODMesher.h"
#include "../TerrainGenerator.h"
#include "../liquid/LiquidRenderer.h"
#include "../terrain/FrostMountain.h"
#include "../climate/FoliageTint.h"
#include "../noise/FBMNoise.h"
#include "../noise/RidgeNoise.h"
#include "../terrain/RockPalette.h"
#include "../terrain/TerrainSampler.h"
#include "../vegetation/PlainsVegetation.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>

namespace
{

    // Push 1 vertex to the vertex buffer: [x, y, z, u, v, textureLayer, light, tintU, tintV, liquid]
    inline void pushVertex(std::vector<float> &vertexBuffer, float x,
                           float y, float z, float u, float v,
                           float textureLayer, float light,
                           float tintU, float tintV, float liquid = 0.0f)
    {
        vertexBuffer.push_back(x);
        vertexBuffer.push_back(y);
        vertexBuffer.push_back(z);
        vertexBuffer.push_back(u);
        vertexBuffer.push_back(v);
        vertexBuffer.push_back(textureLayer);
        vertexBuffer.push_back(light);
        vertexBuffer.push_back(tintU);
        vertexBuffer.push_back(tintV);
        vertexBuffer.push_back(liquid);
    }

    // Push indices for a quad made of 4 already-emitted vertices.
    // Winding: (i0,i1,i2) and (i0,i2,i3).
    inline void pushQuadIndices(std::vector<unsigned int> &indexBuffer,
                                unsigned int base, unsigned int i0, unsigned int i1,
                                unsigned int i2, unsigned int i3)
    {
        indexBuffer.push_back(base + i0);
        indexBuffer.push_back(base + i1);
        indexBuffer.push_back(base + i2);

        indexBuffer.push_back(base + i0);
        indexBuffer.push_back(base + i2);
        indexBuffer.push_back(base + i3);
    }

    // Select texture layer based on block type, axis (0=X, 1=Y, 2=Z), and face orientation
    inline int getTextureLayerForFace(BlockType blockType, int faceAxis, bool isBackFace)
    {
        if (blockType == BlockType::Grass)
        {
            if (faceAxis == 1)
                return isBackFace ? 2 : 0; // Y-axis: top=0 (grass), bottom=2 (dirt)
            return 1;                      // side = layer 1
        }
        if (blockType == BlockType::Dirt)
            return 2;
        if (blockType == BlockType::Stone)
            return 3;
        if (blockType == BlockType::Sand)
            return 4;
        if (blockType == BlockType::Basalt)
            return 5;
        if (blockType == BlockType::Obsidian)
            return 7;
        if (blockType == BlockType::Ash)
            return 8;
        if (blockType == BlockType::Cinder)
            return 9;
        if (blockType == BlockType::RedSand)
            return 10;
        if (blockType == BlockType::Sandstone)
            return 11;
        if (blockType == BlockType::Terracotta)
            return 12;
        if (blockType == BlockType::OakLog)
            return (faceAxis == 1) ? 15 : 14;
        if (blockType == BlockType::BirchLog)
            return (faceAxis == 1) ? 17 : 16;
        if (blockType == BlockType::OakLeaves)
            return 18;
        if (blockType == BlockType::BirchLeaves)
            return 19;
        if (blockType == BlockType::PineLeaves)
            return 20;

        // New biome rock palette
        if (blockType == BlockType::MossyStone)
            return 21;
        if (blockType == BlockType::Granite)
            return 22;
        if (blockType == BlockType::Clay)
            return 23;
        if (blockType == BlockType::Siltstone)
            return 24;
        if (blockType == BlockType::Gypsum)
            return 25;
        if (blockType == BlockType::Laterite)
            return 26;
        if (blockType == BlockType::Scoria)
            return 27;
        if (blockType == BlockType::SulfurStone)
            return 28;
        if (blockType == BlockType::SmolderRock)
            return 29;
        if (blockType == BlockType::Snow)
            return 30;
        if (blockType == BlockType::Ice)
            return 31;
        if (blockType == BlockType::FrostStone)
            return 32;

        // Terrace / oasis & mountain gradient palette
        if (blockType == BlockType::Travertine)
            return 33;
        if (blockType == BlockType::BandedSandstone)
            return 34;
        if (blockType == BlockType::OasisMarble)
            return 35;
        if (blockType == BlockType::Schist)
            return 36;
        if (blockType == BlockType::Gneiss)
            return 37;
        if (blockType == BlockType::SummitMarble)
            return 38;
        if (blockType == BlockType::PalmLog)
            return 39;
        if (blockType == BlockType::PalmLeaves)
            return 40;
        if (blockType == BlockType::Coconut)
            return 41;
        return 0;
    }

    // (lodSideBlockType dihapus — dinding LOD kini memakai RockPalette per-Y.)

    // Emit horizontal top quad facing +Y
    void emitTopQuad(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                     float minX, float maxX, float minZ, float maxZ, float y,
                     BlockType blockType, LiquidType liquid = LiquidType::None)
    {
        const bool isLiquid = (liquid != LiquidType::None);
        const float layer = isLiquid
            ? (float)LiquidProperties::get(liquid).textureLayer
            : (float)getTextureLayerForFace(blockType, 1, false);
        const float liquidId = isLiquid ? static_cast<float>(liquid) : 0.0f;
        const float topY = isLiquid ? (y - LiquidRenderer::surfaceYOffset(liquid)) : y;
        constexpr float light = 1.0f;
        const float u0 = minX, v0 = minZ;
        const float u1 = maxX, v1 = maxZ;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 10);

        // Biome colormap tint uv (CPU-computed, one lookup per quad).
        float tintU = 0.5f, tintV = 0.5f;
        if (!isLiquid && FoliageTint::isTintedLayer((int)layer))
            FoliageTint::computeUV((int)((minX + maxX) * 0.5f),
                                   (int)((minZ + maxZ) * 0.5f),
                                   topY, tintU, tintV);

        // CCW when seen from above
        pushVertex(vertexBuffer, minX, topY, maxZ, u0, v1, layer, light, tintU, tintV, liquidId);
        pushVertex(vertexBuffer, maxX, topY, maxZ, u1, v1, layer, light, tintU, tintV, liquidId);
        pushVertex(vertexBuffer, maxX, topY, minZ, u1, v0, layer, light, tintU, tintV, liquidId);
        pushVertex(vertexBuffer, minX, topY, minZ, u0, v0, layer, light, tintU, tintV, liquidId);

        pushQuadIndices(indexBuffer, base, 0, 1, 2, 3);
    }

    // Emit horizontal bottom quad facing -Y
    void emitBottomQuad(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                        float minX, float maxX, float minZ, float maxZ, float y,
                        BlockType blockType, LiquidType liquid = LiquidType::None)
    {
        const bool isLiquid = (liquid != LiquidType::None);
        const float layer = isLiquid
            ? (float)LiquidProperties::get(liquid).textureLayer
            : (float)getTextureLayerForFace(blockType, 1, true);
        const float liquidId = isLiquid ? static_cast<float>(liquid) : 0.0f;
        constexpr float light = 0.55f;
        const float u0 = minX, v0 = minZ;
        const float u1 = maxX, v1 = maxZ;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 10);

        // Bottom caps never use tinted layers — neutral colormap center.
        const float tintU = 0.5f, tintV = 0.5f;

        // CCW looking from below (-Y)
        pushVertex(vertexBuffer, minX, y, maxZ, u0, v1, layer, light, tintU, tintV, liquidId);
        pushVertex(vertexBuffer, maxX, y, maxZ, u1, v1, layer, light, tintU, tintV, liquidId);
        pushVertex(vertexBuffer, maxX, y, minZ, u1, v0, layer, light, tintU, tintV, liquidId);
        pushVertex(vertexBuffer, minX, y, minZ, u0, v0, layer, light, tintU, tintV, liquidId);

        pushQuadIndices(indexBuffer, base, 0, 3, 2, 1);
    }

    // Emit vertical quad along X plane (facing +X if !isBackFace, -X if isBackFace)
    void emitSideQuadX(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                       float x, float minY, float maxY,
                       float minZ, float maxZ, bool isBackFace, BlockType blockType,
                       LiquidType liquid = LiquidType::None)
    {
        if (minY >= maxY)
            return;

        const bool isLiquid = (liquid != LiquidType::None);
        float layer = isLiquid
            ? (float)LiquidProperties::get(liquid).textureLayer
            : (float)getTextureLayerForFace(blockType, 0, isBackFace);
        if (!isLiquid && blockType == BlockType::Grass && (maxY - minY) > 2.0f)
            layer = 3.0f; // Stone on sheer vertical cliff faces
        const float liquidId = isLiquid ? static_cast<float>(liquid) : 0.0f;
        constexpr float light = 0.80f;
        const float u0 = minZ, v0 = minY;
        const float u1 = maxZ, v1 = maxY;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 10);

        // Biome colormap tint uv (grass side overlay / leaf walls).
        float tintU = 0.5f, tintV = 0.5f;
        if (!isLiquid && FoliageTint::isTintedLayer((int)layer))
            FoliageTint::computeUV((int)x, (int)((minZ + maxZ) * 0.5f),
                                   maxY, tintU, tintV);

        if (!isBackFace)
        {
            // +X normal
            pushVertex(vertexBuffer, x, minY, minZ, u0, v0, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, x, maxY, minZ, u0, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, x, maxY, maxZ, u1, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, x, minY, maxZ, u1, v0, layer, light, tintU, tintV, liquidId);
        }
        else
        {
            // -X normal
            pushVertex(vertexBuffer, x, minY, maxZ, u0, v0, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, x, maxY, maxZ, u0, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, x, maxY, minZ, u1, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, x, minY, minZ, u1, v0, layer, light, tintU, tintV, liquidId);
        }

        pushQuadIndices(indexBuffer, base, 0, 1, 2, 3);
    }

    // Scan the hourglass stem that supports a continent body. Each detached solid
    // vertical segment is appended to the column as its own span (bottom-up).
    //
    // expandStemSpanTop extends a detached span's top Y so it is not emitted as
    // a zero-height run. buildVoxelLOD passes false because its emit already
    // adds +stride; buildAnalyticalLOD passes true (emit uses the stored top).
    //
    // Returns the bottom Y the continent body should extend down to: the bottom
    // of the topmost stem segment when it reaches the body (so pillar and body
    // stay connected), otherwise the original contBot.
    int scanHourglassStemSpans(int wx, int wz, int floorH, int contBot,
                               int stride, bool expandStemSpanTop, float pDepth,
                               bool volcanic, bool frost, LODColumn &col)
    {
        const int stemTop = contBot;
        // Shared with voxel generation and collision: the stem reaches down to
        // the hell floor so the continent foot stays connected.
        const int stemBottom = ContinentTerrain::stemBottomY(wx, wz, floorH);
        const int stemHeight = stemTop - stemBottom;

        // Vertical sampling does not need to follow the (very coarse) horizontal
        // LOD stride. At LOD4/5 stride is 8/16 blocks, which gave only 1-2
        // samples for the whole stem and made most segments collapse to zero
        // height (no side quads). Cap it so the pillar profile is kept.
        const int vertStep = std::min(stride, 4);
        const int spanTopExtend = expandStemSpanTop ? vertStep : 0;

        int stemSpanBot = -1;
        int stemSpanTop = -1;

        if (stemHeight > 0)
        {
            auto isSolidSample = [&](int y)
            {
                return ContinentTerrain::isStemSolidAt(wx, wz, y, pDepth, stemBottom, stemTop);
            };

            for (int y = stemBottom; y < stemTop; y += vertStep)
            {
                if (isSolidSample(y))
                {
                    if (stemSpanBot == -1)
                        stemSpanBot = y;
                    stemSpanTop = y;
                }
                else if (stemSpanBot != -1)
                {
                    // Detached stem segment. Its top is extended to the next
                    // sample boundary so a single solid sample still produces a
                    // visible quad instead of a zero-height span.
                    const int spanTop = std::min(stemSpanTop + spanTopExtend, stemTop);
                    col.spans.push_back({spanTop, stemSpanBot,
                                         frost ? BlockType::FrostStone
                                               : (volcanic ? BlockType::Basalt
                                                           : BlockType::Stone),
                                         true, true, volcanic, frost});
                    stemSpanBot = -1;
                    stemSpanTop = -1;
                }
            }

            // Always test the topmost stem block too. Thin pillar tips (low
            // pDepth islands) only exist in the last few blocks below the
            // continent body and can fall between stride-spaced samples, which
            // makes the whole pillar disappear at LOD3+.
            const int topY = stemTop - 1;
            if ((topY - stemBottom) % vertStep != 0 && isSolidSample(topY))
            {
                if (stemSpanBot == -1)
                    stemSpanBot = topY;
                stemSpanTop = topY;
            }
        }

        const bool stemReachesContinent = stemSpanBot != -1 && stemSpanTop >= stemTop - vertStep;
        return stemReachesContinent ? stemSpanBot : contBot;
    }

    // Append the continent spans (including detached stem segments) and any
    // detached inward spikes for one LOD column. Spike sections that touch the
    // continent are merged into its top span so no double faces are emitted.
    void appendContinentSpans(const TerrainColumnSample &s, int wx, int wz, int stride,
                              bool expandStemSpanTop, LODColumn &col)
    {
        const bool volcanic = s.volcanic || s.volcanicSpike;
        const bool frosty = s.frost || s.frostSpike;
        struct RawInterval
        {
            int bottom = 0;
            int top = 0;
            bool topIsSpike = false;
            bool topIsDesertSpike = false;
            bool topIsDesertBridge = false;
            bool topIsTree = false;
            BlockType treeBlock = BlockType::OakLeaves;
            bool topIsFrostSpike = false;
        };
        RawInterval intervals[kMaxVolcanicSpikeSpans + kMaxDesertSpikeSpans +
                              kMaxDesertFeatureSpans + kMaxFrostSpikeSpans + 4];
        int count = 0;

        // Inland water-filled hollow: emit the carved ground body as one span
        // and (when flooded) a separate water span above the lake bed so top
        // faces and side walls resolve exact water/bed materials.
        if (s.lake.active && s.contTop > 0 && s.contTop >= s.contBot)
        {
            const int finalBot = scanHourglassStemSpans(
                wx, wz, s.floorH, s.contBot, stride, expandStemSpanTop,
                s.pDepth, false, false, col);
            LODSpan groundSpan;
            groundSpan.topY = s.lake.groundTop;
            groundSpan.bottomY = finalBot;
            groundSpan.surfaceType =
                ContinentLakes::sampleTopBlock(wx, wz, s.lake);
            groundSpan.needsBottomCap = true;
            groundSpan.needsSkirt = true;
            groundSpan.lake = true;
            col.spans.push_back(groundSpan);

            if (s.lake.waterTop > s.lake.groundTop)
            {
                LODSpan waterSpan;
                waterSpan.topY = s.lake.waterTop;
                waterSpan.bottomY = s.lake.groundTop + 1;
                waterSpan.surfaceType = BlockType::Air;
                waterSpan.needsBottomCap = false;
                waterSpan.needsSkirt = true;
                waterSpan.lake = true;
                waterSpan.liquid = LiquidType::Water;
                col.spans.push_back(waterSpan);
            }
            return;
        }

        if (s.volcanicStomach && s.stomachFloorY > s.floorH)
        {
            if (s.stomachFloorLiquid != LiquidType::None)
            {
                // Solid basin below the lava floor layer, plus a
                // single lava layer at the stomach floor.
                col.spans.push_back({s.stomachFloorY - 1, s.floorH + 1,
                                     s.stomachFloorSurface, true, true, true});
                LODSpan lavaSpan;
                lavaSpan.topY = s.stomachFloorY;
                lavaSpan.bottomY = s.stomachFloorY;
                lavaSpan.surfaceType = BlockType::Air;
                lavaSpan.needsBottomCap = false;
                lavaSpan.needsSkirt = true;
                lavaSpan.liquid = s.stomachFloorLiquid;
                col.spans.push_back(lavaSpan);
            }
            else
            {
                col.spans.push_back({s.stomachFloorY, s.floorH + 1,
                                     s.stomachFloorSurface, true, true, true});
            }
        }
        if (s.contTop > 0 && s.contTop >= s.contBot)
        {
            if (s.volcanicStomach && s.stomachCeilingY > s.contBot && s.stomachCeilingY <= s.contTop)
            {
                intervals[count++] = {s.stomachCeilingY, s.contTop, false, false};
            }
            else if (!s.volcanicStomach)
            {
                const int finalContinentBot = scanHourglassStemSpans(
                    wx, wz, s.floorH, s.contBot, stride, expandStemSpanTop,
                    s.pDepth, volcanic, frosty, col);
                intervals[count++] = {finalContinentBot, s.contTop, false, false};
            }
        }
        for (int i = 0; i < s.volcanicSpikeSpanCount && i < kMaxVolcanicSpikeSpans; ++i)
        {
            const VolcanicSpikeSpan &spike = s.volcanicSpikeSpans[i];
            if (spike.topY >= spike.bottomY)
                intervals[count++] = {spike.bottomY, spike.topY, true, false};
        }
        for (int i = 0; i < s.frostSpikeSpanCount && i < kMaxFrostSpikeSpans; ++i)
        {
            const FrostSpikeSpan &spike = s.frostSpikeSpans[i];
            if (spike.topY < spike.bottomY)
                continue;
            RawInterval frostIv{};
            frostIv.bottom = spike.bottomY;
            frostIv.top = spike.topY;
            frostIv.topIsFrostSpike = true;
            intervals[count++] = frostIv;
        }
        for (int i = 0; i < s.desertSpikeSpanCount && i < kMaxDesertSpikeSpans; ++i)
        {
            const DesertSpikeSpan &spike = s.desertSpikeSpans[i];
            if (spike.topY >= spike.bottomY)
                intervals[count++] = {spike.bottomY, spike.topY, false, true, false};
        }
        if (s.desertTerrain.active())
        {
            const DesertTerrainColumnSample &desert = s.desertTerrain;
            for (int i = 0; i < desert.bridgeSpanCount && i < kMaxDesertFeatureSpans; ++i)
            {
                const DesertFeatureSpan &bridge = desert.bridgeSpans[i];
                if (bridge.topY >= bridge.bottomY)
                    intervals[count++] = {bridge.bottomY, bridge.topY, false, false, true};
            }
        }
        if (s.contTop > 0 && !volcanic && !frosty && !s.desertTerrain.active() && !s.desertSpike)
        {
            const TreeLODSample tree = PlainsVegetation::sampleLODColumn(wx, wz);
            if (tree.hasTrunk && tree.trunkTopY >= tree.trunkBottomY)
            {
                intervals[count++] = {tree.trunkBottomY, tree.trunkTopY,
                                      false, false, false, true, tree.trunkBlock};
            }
            if (tree.hasCanopy && tree.canopyTopY >= tree.canopyBottomY)
            {
                intervals[count++] = {tree.canopyBottomY, tree.canopyTopY,
                                      false, false, false, true, tree.canopyBlock};
            }
        }
        if (count == 0)
            return;

        std::sort(intervals, intervals + count,
                  [](const RawInterval &a, const RawInterval &b)
                  {
                      return a.bottom < b.bottom ||
                             (a.bottom == b.bottom && a.top < b.top);
                  });

        RawInterval merged[kMaxVolcanicSpikeSpans + kMaxDesertSpikeSpans +
                           kMaxDesertFeatureSpans + kMaxFrostSpikeSpans + 4];
        int mergedCount = 0;
        for (int i = 0; i < count; ++i)
        {
            const RawInterval &cur = intervals[i];
            if (mergedCount > 0 &&
                cur.bottom <= merged[mergedCount - 1].top + 1)
            {
                RawInterval &last = merged[mergedCount - 1];
                if (cur.top > last.top)
                {
                    last.top = cur.top;
                    last.topIsSpike = cur.topIsSpike;
                    last.topIsDesertSpike = cur.topIsDesertSpike;
                    last.topIsDesertBridge = cur.topIsDesertBridge;
                    last.topIsTree = cur.topIsTree;
                    last.treeBlock = cur.treeBlock;
                    last.topIsFrostSpike = cur.topIsFrostSpike;
                }
                else if (cur.top == last.top)
                {
                    last.topIsSpike = last.topIsSpike || cur.topIsSpike;
                    last.topIsDesertSpike = last.topIsDesertSpike || cur.topIsDesertSpike;
                    last.topIsDesertBridge = last.topIsDesertBridge || cur.topIsDesertBridge;
                    last.topIsFrostSpike = last.topIsFrostSpike || cur.topIsFrostSpike;
                    if (cur.topIsTree)
                    {
                        last.topIsTree = true;
                        last.treeBlock = cur.treeBlock;
                    }
                }
                last.bottom = std::min(last.bottom, cur.bottom);
                continue;
            }
            merged[mergedCount++] = cur;
        }

        // Oasis water: solid spans stop at the carved ground top; the
        // water column above it is emitted as a separate liquid span.
        if (s.desertTerrain.active() && s.desertTerrain.waterTop > s.desertTerrain.groundTop)
        {
            const int oasisGroundTop = s.desertTerrain.groundTop;
            int finalCount = 0;
            for (int i = 0; i < mergedCount; ++i)
            {
                if (merged[i].bottom > oasisGroundTop)
                    continue; // fully inside the water fill
                if (merged[i].top > oasisGroundTop)
                    merged[i].top = oasisGroundTop;
                merged[finalCount++] = merged[i];
            }
            mergedCount = finalCount;

            LODSpan oasisSpan;
            oasisSpan.topY = s.desertTerrain.waterTop;
            oasisSpan.bottomY = oasisGroundTop + 1;
            oasisSpan.surfaceType = BlockType::Air;
            oasisSpan.needsBottomCap = false;
            oasisSpan.needsSkirt = true;
            oasisSpan.liquid = LiquidType::Water;
            col.spans.push_back(oasisSpan);
        }

        for (int i = 0; i < mergedCount; ++i)
        {
            const RawInterval &m = merged[i];
            BlockType surfaceType = s.contSurface;
            if (m.topIsSpike)
                surfaceType = BlockType::Obsidian;
            else if (m.topIsDesertSpike)
                surfaceType = BlockType::Sand;
            else if (m.topIsFrostSpike)
                surfaceType = BlockType::Ice;
            else if (m.topIsDesertBridge)
                surfaceType = DesertTerrain::sampleBridgeBlock(
                    wx, wz, m.top, s.desertTerrain);
            else if (m.topIsTree)
                surfaceType = m.treeBlock;
            col.spans.push_back({m.top, m.bottom, surfaceType, true, true, volcanic, frosty});
        }
    }

    // Emit vertical quad along Z plane (facing +Z if !isBackFace, -Z if isBackFace)
    void emitSideQuadZ(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                       float z, float minX, float maxX,
                       float minY, float maxY, bool isBackFace, BlockType blockType,
                       LiquidType liquid = LiquidType::None)
    {
        if (minY >= maxY)
            return;

        const bool isLiquid = (liquid != LiquidType::None);
        float layer = isLiquid
            ? (float)LiquidProperties::get(liquid).textureLayer
            : (float)getTextureLayerForFace(blockType, 2, isBackFace);
        if (!isLiquid && blockType == BlockType::Grass && (maxY - minY) > 2.0f)
            layer = 3.0f; // Stone on sheer vertical cliff faces
        const float liquidId = isLiquid ? static_cast<float>(liquid) : 0.0f;
        constexpr float light = 0.70f;
        const float u0 = minX, v0 = minY;
        const float u1 = maxX, v1 = maxY;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 10);

        // Biome colormap tint uv (grass side overlay / leaf walls).
        float tintU = 0.5f, tintV = 0.5f;
        if (!isLiquid && FoliageTint::isTintedLayer((int)layer))
            FoliageTint::computeUV((int)((minX + maxX) * 0.5f), (int)z,
                                   maxY, tintU, tintV);

        if (!isBackFace)
        {
            // +Z normal
            pushVertex(vertexBuffer, maxX, minY, z, u0, v0, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, maxX, maxY, z, u0, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, minX, maxY, z, u1, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, minX, minY, z, u1, v0, layer, light, tintU, tintV, liquidId);
        }
        else
        {
            // -Z normal
            pushVertex(vertexBuffer, minX, minY, z, u0, v0, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, minX, maxY, z, u0, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, maxX, maxY, z, u1, v1, layer, light, tintU, tintV, liquidId);
            pushVertex(vertexBuffer, maxX, minY, z, u1, v0, layer, light, tintU, tintV, liquidId);
        }

        pushQuadIndices(indexBuffer, base, 0, 1, 2, 3);
    }


    struct LODInterval
    {
        int bottom = 0;
        int top = 0;
    };

    // Subtract the neighbour column's solid spans from one column span.
    // Returns the still-exposed inclusive block intervals.
    void collectExposedIntervals(const LODColumn &neighbor,
                                 const LODSpan &span,
                                 std::vector<LODInterval> &out)
    {
        out.clear();
        std::vector<LODInterval> covered;
        covered.reserve(neighbor.spans.size());
        for (const auto &nSpan : neighbor.spans)
        {
            const int a = std::max(span.bottomY, nSpan.bottomY);
            const int b = std::min(span.topY, nSpan.topY);
            if (a <= b)
                covered.push_back({a, b});
        }
        if (covered.empty())
        {
            out.push_back({span.bottomY, span.topY});
            return;
        }

        std::sort(covered.begin(), covered.end(),
                  [](const LODInterval &a, const LODInterval &b)
                  {
                      return a.bottom < b.bottom ||
                             (a.bottom == b.bottom && a.top < b.top);
                  });

        int cursor = span.bottomY;
        int curBot = covered[0].bottom;
        int curTop = covered[0].top;
        auto flushCovered = [&]()
        {
            if (curBot > cursor)
                out.push_back({cursor, curBot - 1});
            if (curTop + 1 > cursor)
                cursor = curTop + 1;
        };

        for (size_t i = 1; i < covered.size(); ++i)
        {
            if (covered[i].bottom <= curTop + 1)
            {
                curTop = std::max(curTop, covered[i].top);
            }
            else
            {
                flushCovered();
                curBot = covered[i].bottom;
                curTop = covered[i].top;
            }
        }
        flushCovered();
        if (cursor <= span.topY)
            out.push_back({cursor, span.topY});
    }

    // Emit a vertical side face interval using the same material layering as
    // chunk generation for Hell Pillar Stone columns, so summit Grass/Dirt,
    // volcanic base transition and Basalt side veins stay visible at LOD.
    void emitLODSideInterval(const LODColumn &col, const LODSpan &span,
                             bool pillarSpan, int aY, int bY, int stride,
                             float borderCoord, bool isXAxis, bool isBackFace,
                             float minX, float maxX, float minZ, float maxZ,
                             std::vector<float> &outVertices,
                             std::vector<unsigned int> &outIndices)
    {
        if (aY > bY)
            return;

        auto emitSegment = [&](int y0, int y1, BlockType type)
        {
            if (y0 > y1)
                return;
            const float fy0 = static_cast<float>(y0);
            const float fy1 = static_cast<float>(y1 + 1);
            if (isXAxis)
                emitSideQuadX(outVertices, outIndices, borderCoord, fy0, fy1,
                              minZ, maxZ, isBackFace, type);
            else
                emitSideQuadZ(outVertices, outIndices, borderCoord, minX, maxX,
                              fy0, fy1, isBackFace, type);
        };

        if (span.liquid != LiquidType::None)
        {
            const float fy0 = static_cast<float>(aY);
            float fy1 = static_cast<float>(bY + 1);
            if (bY == span.topY)
                fy1 -= LiquidRenderer::surfaceYOffset(span.liquid);
            if (isXAxis)
                emitSideQuadX(outVertices, outIndices, borderCoord, fy0, fy1,
                              minZ, maxZ, isBackFace, BlockType::Air, span.liquid);
            else
                emitSideQuadZ(outVertices, outIndices, borderCoord, minX, maxX,
                              fy0, fy1, isBackFace, BlockType::Air, span.liquid);
            return;
        }

        if (span.volcanic && !pillarSpan)
        {
            int cursor = bY;
            int runTop = -1;
            int runBot = -1;
            BlockType runType = BlockType::Air;
            auto flushRun = [&]()
            {
                if (runTop >= 0 && runBot <= runTop)
                    emitSegment(runBot, runTop, runType);
                runTop = -1;
                runBot = -1;
            };

            while (cursor >= aY)
            {
                const int step = (cursor > bY - 3) ? 1 : std::max(1, stride);
                const int low = std::max(aY, cursor - step + 1);
                const BlockType type = VolcanicMountain::sampleSolidBlock(
                    col.worldX, col.worldZ, cursor);
                if (type == BlockType::Air)
                {
                    flushRun();
                    cursor = low - 1;
                    continue;
                }
                if (runTop < 0)
                {
                    runType = type;
                    runTop = cursor;
                    runBot = low;
                }
                else if (type == runType)
                {
                    runBot = low;
                }
                else
                {
                    flushRun();
                    runType = type;
                    runTop = cursor;
                    runBot = low;
                }
                cursor = low - 1;
            }
            flushRun();
            return;
        }

        // Inland lake spans: exact water/bed/body sample per Y matching the voxel
        // generator so shoreline steps and lake walls stay consistent.
        if (span.lake && !pillarSpan)
        {
            const ContinentLakeColumnSample lake =
                ContinentLakes::sampleColumn(col.worldX, col.worldZ);
            int lakeCursor = bY;
            int lakeRunTop = -1;
            int lakeRunBot = -1;
            BlockType lakeRunType = BlockType::Air;
            auto flushLakeRun = [&]()
            {
                if (lakeRunTop >= 0 && lakeRunBot <= lakeRunTop)
                    emitSegment(lakeRunBot, lakeRunTop, lakeRunType);
                lakeRunTop = -1;
                lakeRunBot = -1;
            };

            while (lakeCursor >= aY)
            {
                const int step = (lakeCursor > bY - 4) ? 1 : std::max(1, stride);
                const int low = std::max(aY, lakeCursor - step + 1);
                const BlockType type = ContinentLakes::sampleBlockAt(
                    col.worldX, col.worldZ, lakeCursor, lake);
                if (type == BlockType::Air)
                {
                    flushLakeRun();
                    lakeCursor = low - 1;
                    continue;
                }
                if (lakeRunTop < 0)
                {
                    lakeRunType = type;
                    lakeRunTop = lakeCursor;
                    lakeRunBot = low;
                }
                else if (type == lakeRunType)
                {
                    lakeRunBot = low;
                }
                else
                {
                    flushLakeRun();
                    lakeRunType = type;
                    lakeRunTop = lakeCursor;
                    lakeRunBot = low;
                }
                lakeCursor = low - 1;
            }
            flushLakeRun();
            return;
        }

        // Frost Mountain spans: per-Y snow/ice/rock layering identical to the
        // voxel generator, so LOD cliffs keep the banded gradient.
        if (span.frost && !pillarSpan)
        {
            int frostCursor = bY;
            int frostRunTop = -1;
            int frostRunBot = -1;
            BlockType frostRunType = BlockType::Air;
            auto flushFrostRun = [&]()
            {
                if (frostRunTop >= 0 && frostRunBot <= frostRunTop)
                    emitSegment(frostRunBot, frostRunTop, frostRunType);
                frostRunTop = -1;
                frostRunBot = -1;
            };

            while (frostCursor >= aY)
            {
                const int step = (frostCursor > bY - 3) ? 1 : std::max(1, stride);
                const int low = std::max(aY, frostCursor - step + 1);
                const BlockType type = FrostMountain::sampleSolidBlock(
                    col.worldX, col.worldZ, frostCursor);
                if (type == BlockType::Air)
                {
                    flushFrostRun();
                    frostCursor = low - 1;
                    continue;
                }
                if (frostRunTop < 0)
                {
                    frostRunType = type;
                    frostRunTop = frostCursor;
                    frostRunBot = low;
                }
                else if (type == frostRunType)
                {
                    frostRunBot = low;
                }
                else
                {
                    flushFrostRun();
                    frostRunType = type;
                    frostRunTop = frostCursor;
                    frostRunBot = low;
                }
                frostCursor = low - 1;
            }
            flushFrostRun();
            return;
        }

        if (!pillarSpan)
        {
            const float patch = RockPalette::bodyPatch(col.worldX, col.worldZ);

            // Fitur desert aktif (canyon/mesa/badlands/oasis): material
            // dinding disampel dari fungsi voxel yang sama per-Y supaya
            // strata LOD persis cocok dengan chunk dekat.
            if (RockPalette::isDesertSurface(span.surfaceType))
            {
                const DesertTerrainColumnSample desert =
                    DesertTerrain::sampleColumn(col.worldX, col.worldZ);
                if (desert.active())
                {
                    int desertCursor = bY;
                    while (desertCursor >= aY)
                    {
                        const BlockType desertMat = DesertTerrain::sampleBlockAt(
                            col.worldX, col.worldZ, desertCursor, desert);
                        if (desertMat == BlockType::Air)
                        {
                            --desertCursor;
                            continue;
                        }
                        int desertBot = desertCursor;
                        while (desertBot > aY &&
                               DesertTerrain::sampleBlockAt(col.worldX, col.worldZ,
                                                             desertBot - 1, desert) ==
                                   desertMat)
                            --desertBot;
                        emitSegment(desertBot, desertCursor, desertMat);
                        desertCursor = desertBot - 1;
                    }
                    return;
                }
            }

            // Blok permukaan paling atas + veneer 3 blok mengikuti pola voxel
            // generateSurface; di bawahnya gradasi palet batu kasar per-Y
            // dengan run panjang digabung supaya quad greedy tetap sedikit.
            emitSegment(bY, bY, span.surfaceType);
            const int veneerHi = bY - 1;
            const int veneerLo = std::max(aY, veneerHi - 2);
            if (veneerLo <= veneerHi)
                emitSegment(veneerLo, veneerHi,
                            RockPalette::lodVeneerBlock(span.surfaceType, col.worldX,
                                                        col.worldZ, veneerHi, bY, patch));
            int cursor = veneerLo - 1;
            auto bodyMat = [&](int y) -> BlockType
            {
                const BlockType normal = RockPalette::lodSideBlock(
                    span.surfaceType, col.worldX, col.worldZ, y, bY, patch);
                return ContinentTerrain::blendBaseBlock(
                    col.worldX, col.worldZ, y, col.floorH, col.pDepth, normal);
            };
            while (cursor >= aY)
            {
                const BlockType mat = bodyMat(cursor);
                int bot = cursor;
                while (bot > aY && bodyMat(bot - 1) == mat)
                    --bot;
                emitSegment(bot, cursor, mat);
                cursor = bot - 1;
            }
            return;
        }

        const int dynFloor = col.dynamicFloorH;
        if (aY < dynFloor)
        {
            const int lo = aY;
            const int hi = std::min(bY, dynFloor - 1);
            if (lo <= hi)
                emitSegment(lo, hi, BlockType::Basalt);
        }

        int lo = std::max(aY, dynFloor);
        int hi = bY;
        if (lo > hi)
            return;

        // Sample the top four blocks per-block so the 1-block grass side and
        // 3-block dirt layer under it are not skipped by the LOD stride.
        int cursor = hi;
        int runTop = -1;
        int runBot = -1;
        BlockType runType = BlockType::Air;
        auto flushRun = [&]()
        {
            if (runTop >= 0 && runBot <= runTop)
                emitSegment(runBot, runTop, runType);
            runTop = -1;
            runBot = -1;
        };

        while (cursor >= lo)
        {
            const int step = (cursor > hi - 4) ? 1 : std::max(1, stride);
            const int low = std::max(lo, cursor - step + 1);
            BlockType type = HellTerrain::samplePillarBlockAt(
                col.worldX, col.worldZ, cursor, col.dynamicFloorH);
            if (type == BlockType::Air)
            {
                flushRun();
                cursor = low - 1;
                continue;
            }

            if (runTop < 0)
            {
                runType = type;
                runTop = cursor;
                runBot = low;
            }
            else if (type == runType)
            {
                runBot = low;
            }
            else
            {
                flushRun();
                runType = type;
                runTop = cursor;
                runBot = low;
            }
            cursor = low - 1;
        }
        flushRun();
    }

    // Emit a complete vertical wall for a span (used on real tile borders).
    void emitLODFullWall(const LODColumn &col, const LODSpan &span,
                         bool pillarSpan, int stride,
                         float borderCoord, bool isXAxis, bool isBackFace,
                         float minX, float maxX, float minZ, float maxZ,
                         std::vector<float> &outVertices,
                         std::vector<unsigned int> &outIndices)
    {
        emitLODSideInterval(col, span, pillarSpan,
                            span.bottomY, span.topY, stride,
                            borderCoord, isXAxis, isBackFace,
                            minX, maxX, minZ, maxZ,
                            outVertices, outIndices);
    }

    // Emit all side walls of a span that are not covered by the neighbour.
    void emitLODSideAgainstNeighbor(const LODColumn &col, const LODSpan &span,
                                    bool pillarSpan, int stride,
                                    const LODColumn &neighbor,
                                    float borderCoord, bool isXAxis, bool isBackFace,
                                    float minX, float maxX, float minZ, float maxZ,
                                    std::vector<float> &outVertices,
                                    std::vector<unsigned int> &outIndices)
    {
        std::vector<LODInterval> exposed;
        collectExposedIntervals(neighbor, span, exposed);
        for (const auto &interval : exposed)
        {
            emitLODSideInterval(col, span, pillarSpan,
                                interval.bottom, interval.top, stride,
                                borderCoord, isXAxis, isBackFace,
                                minX, maxX, minZ, maxZ,
                                outVertices, outIndices);
        }
    }

} // anonymous namespace

void LODMesher::build(const LODMeshRequest &req, std::vector<float> &outVertices,
                      std::vector<unsigned int> &outIndices)
{
    outVertices.clear();
    outIndices.clear();
    if (req.level <= 2)
    {
        buildVoxelLOD(req, outVertices, outIndices);
    }
    else
    {
        buildAnalyticalLOD(req, outVertices, outIndices);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Phase 2: LOD 1 & 2 (Voxel Blocky Mesher) — Fully Optimized
// ─────────────────────────────────────────────────────────────────────────────

void LODMesher::buildVoxelLOD(const LODMeshRequest &req, std::vector<float> &outVertices,
                              std::vector<unsigned int> &outIndices)
{
    const int level = std::clamp(req.level, 1, 2);
    const int covChunks = 1 << (level - 1); // 1 chunk (LOD1) or 2 chunks (LOD2)
    const int stride = level;               // 1 block (LOD1) or 2 blocks (LOD2)
    constexpr int GRID_SIZE = 16;           // 16x16 sample cells per tile
    const int tileWidthBlocks = covChunks * Chunk::SIZE;

    const int baseWorldX = req.tileX * tileWidthBlocks;
    const int baseWorldZ = req.tileZ * tileWidthBlocks;

    // Fast column scanner: one TerrainGenerator pass per column (no repeated
    // TerrainSampler/climate/height queries).
    auto scanColumn = [&](int wx, int wz) -> LODColumn
    {
        LODColumn col;
        col.worldX = wx;
        col.worldZ = wz;
        const TerrainColumnSample s = TerrainGenerator::sampleColumnAt(wx, wz);
        col.dynamicFloorH = s.dynamicFloorH;
        col.floorH = s.floorH;
        col.pDepth = s.pDepth;
        col.hasPillar = s.hasPillar;

        // Tier 1 Hell Floor span: 0..floorH (pillars are part of floorH).
        // When the hell floor top is a lava fissure, the top layer is a
        // liquid (separate storage) and the solid span stops below it.
        if (s.hellLiquid != LiquidType::None) {
            col.spans.push_back({s.floorH - 1, 0, s.hellSurface, false, true});
            LODSpan lavaSpan;
            lavaSpan.topY = s.floorH;
            lavaSpan.bottomY = s.floorH;
            lavaSpan.surfaceType = BlockType::Air;
            lavaSpan.needsBottomCap = false;
            lavaSpan.needsSkirt = true;
            lavaSpan.liquid = s.hellLiquid;
            col.spans.push_back(lavaSpan);
        } else {
            col.spans.push_back({s.floorH, 0, s.hellSurface, false, true});
        }

        // Tier 2 Continent + Hourglass stem (+ volcanic spikes)
        appendContinentSpans(s, wx, wz, stride, false, col);

        return col;
    };

    LODColumn grid[GRID_SIZE][GRID_SIZE];
    for (int gx = 0; gx < GRID_SIZE; ++gx)
    {
        for (int gz = 0; gz < GRID_SIZE; ++gz)
        {
            grid[gx][gz] = scanColumn(baseWorldX + gx * stride, baseWorldZ + gz * stride);
        }
    }

    auto cellAt = [&](int gx, int gz) -> const LODColumn &
    {
        return grid[gx][gz];
    };

    for (int lx = 0; lx < GRID_SIZE; ++lx)
    {
        const float minX = static_cast<float>(baseWorldX + lx * stride);
        const float maxX = minX + static_cast<float>(stride);

        for (int lz = 0; lz < GRID_SIZE; ++lz)
        {
            const float minZ = static_cast<float>(baseWorldZ + lz * stride);
            const float maxZ = minZ + static_cast<float>(stride);

            const LODColumn &col = cellAt(lx, lz);
            if (col.spans.empty())
                continue;

            for (size_t spanIndex = 0; spanIndex < col.spans.size(); ++spanIndex)
            {
                const LODSpan &span = col.spans[spanIndex];
                const bool pillarSpan = col.hasPillar && spanIndex == 0;
                // span.topY is the highest solid block, so its top face is +1.
                const float topY = static_cast<float>(span.topY + 1);
                const float botY = static_cast<float>(span.bottomY);

                emitTopQuad(outVertices, outIndices, minX, maxX, minZ, maxZ,
                            topY, span.surfaceType, span.liquid);

                if (span.needsBottomCap)
                {
                    BlockType botType = BlockType::Stone;
                    if (span.volcanic)
                    {
                        botType = VolcanicMountain::sampleSolidBlock(
                            col.worldX, col.worldZ, span.bottomY);
                        if (botType == BlockType::Air)
                            botType = BlockType::Basalt;
                    }
                    else if (span.frost)
                    {
                        botType = FrostMountain::sampleSolidBlock(
                            col.worldX, col.worldZ, span.bottomY);
                        if (botType == BlockType::Air)
                            botType = BlockType::FrostStone;
                    }
                    else if (!pillarSpan)
                    {
                        botType = ContinentTerrain::blendBaseBlock(
                            col.worldX, col.worldZ, span.bottomY,
                            col.floorH, col.pDepth, botType);
                    }
                    emitBottomQuad(outVertices, outIndices, minX, maxX, minZ, maxZ,
                                   botY, botType);
                }

                // -X
                if (lx == 0)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    minX, true, true, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx - 1, lz), minX, true, true,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }

                // +X
                if (lx == GRID_SIZE - 1)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    maxX, true, false, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx + 1, lz), maxX, true, false,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }

                // -Z
                if (lz == 0)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    minZ, false, true, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx, lz - 1), minZ, false, true,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }

                // +Z
                if (lz == GRID_SIZE - 1)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    maxZ, false, false, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx, lz + 1), maxZ, false, false,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }
            }
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Phase 3: LOD 3, 4, 5 (Analytical Multi-Span Mesher) — Fully Optimized
// ─────────────────────────────────────────────────────────────────────────────

void LODMesher::buildAnalyticalLOD(const LODMeshRequest &req, std::vector<float> &outVertices,
                                   std::vector<unsigned int> &outIndices)
{
    const int level = std::clamp(req.level, 3, 5);
    const int covChunks = 1 << (level - 1); // LOD3: 4 chunks, LOD4: 8 chunks, LOD5: 16 chunks
    const int stride = 1 << (level - 1);    // LOD3: 4 blocks, LOD4: 8 blocks, LOD5: 16 blocks
    constexpr int GRID_SIZE = 16;           // 16x16 sample cells per tile
    const int tileWidthBlocks = covChunks * Chunk::SIZE;

    const int baseWorldX = req.tileX * tileWidthBlocks;
    const int baseWorldZ = req.tileZ * tileWidthBlocks;

    auto sampleAnalyticalColumn = [&](int wx, int wz) -> LODColumn
    {
        LODColumn col;
        col.worldX = wx;
        col.worldZ = wz;
        const TerrainColumnSample s = TerrainGenerator::sampleColumnAt(wx, wz);
        col.dynamicFloorH = s.dynamicFloorH;
        col.floorH = s.floorH;
        col.pDepth = s.pDepth;
        col.hasPillar = s.hasPillar;

        // 1. Tier 1: Hell Floor (pillars are part of floorH).
        // When the hell floor top is a lava fissure, the top layer is a
        // liquid (separate storage) and the solid span stops below it.
        if (s.hellLiquid != LiquidType::None) {
            col.spans.push_back({s.floorH - 1, 0, s.hellSurface, false, true});
            LODSpan lavaSpan;
            lavaSpan.topY = s.floorH;
            lavaSpan.bottomY = s.floorH;
            lavaSpan.surfaceType = BlockType::Air;
            lavaSpan.needsBottomCap = false;
            lavaSpan.needsSkirt = true;
            lavaSpan.liquid = s.hellLiquid;
            col.spans.push_back(lavaSpan);
        } else {
            col.spans.push_back({s.floorH, 0, s.hellSurface, false, true});
        }

        // 2. Tier 2: Continent (Plateau Body Slab) + Hourglass stem pillars
        //    (+ Volcanic Mountain inward spikes)
        appendContinentSpans(s, wx, wz, stride, true, col);

        return col;
    };

    LODColumn grid[GRID_SIZE][GRID_SIZE];
    for (int gx = 0; gx < GRID_SIZE; ++gx)
    {
        for (int gz = 0; gz < GRID_SIZE; ++gz)
        {
            grid[gx][gz] = sampleAnalyticalColumn(baseWorldX + gx * stride, baseWorldZ + gz * stride);
        }
    }

    auto cellAt = [&](int gx, int gz) -> const LODColumn &
    {
        return grid[gx][gz];
    };

    for (int lx = 0; lx < GRID_SIZE; ++lx)
    {
        const float minX = static_cast<float>(baseWorldX + lx * stride);
        const float maxX = minX + static_cast<float>(stride);

        for (int lz = 0; lz < GRID_SIZE; ++lz)
        {
            const float minZ = static_cast<float>(baseWorldZ + lz * stride);
            const float maxZ = minZ + static_cast<float>(stride);

            const LODColumn &col = cellAt(lx, lz);
            if (col.spans.empty())
                continue;

            for (size_t spanIndex = 0; spanIndex < col.spans.size(); ++spanIndex)
            {
                const LODSpan &span = col.spans[spanIndex];
                const bool pillarSpan = col.hasPillar && spanIndex == 0;
                // span.topY is the highest solid block, so its top face is +1.
                const float topY = static_cast<float>(span.topY + 1);
                const float botY = static_cast<float>(span.bottomY);

                emitTopQuad(outVertices, outIndices, minX, maxX, minZ, maxZ,
                            topY, span.surfaceType, span.liquid);

                if (span.needsBottomCap)
                {
                    BlockType botType = BlockType::Stone;
                    if (span.volcanic)
                    {
                        botType = VolcanicMountain::sampleSolidBlock(
                            col.worldX, col.worldZ, span.bottomY);
                        if (botType == BlockType::Air)
                            botType = BlockType::Basalt;
                    }
                    else if (span.frost)
                    {
                        botType = FrostMountain::sampleSolidBlock(
                            col.worldX, col.worldZ, span.bottomY);
                        if (botType == BlockType::Air)
                            botType = BlockType::FrostStone;
                    }
                    else if (!pillarSpan)
                    {
                        botType = ContinentTerrain::blendBaseBlock(
                            col.worldX, col.worldZ, span.bottomY,
                            col.floorH, col.pDepth, botType);
                    }
                    emitBottomQuad(outVertices, outIndices, minX, maxX, minZ, maxZ,
                                   botY, botType);
                }

                // -X
                if (lx == 0)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    minX, true, true, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx - 1, lz), minX, true, true,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }

                // +X
                if (lx == GRID_SIZE - 1)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    maxX, true, false, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx + 1, lz), maxX, true, false,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }

                // -Z
                if (lz == 0)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    minZ, false, true, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx, lz - 1), minZ, false, true,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }

                // +Z
                if (lz == GRID_SIZE - 1)
                {
                    emitLODFullWall(col, span, pillarSpan, stride,
                                    maxZ, false, false, minX, maxX, minZ, maxZ,
                                    outVertices, outIndices);
                }
                else
                {
                    emitLODSideAgainstNeighbor(col, span, pillarSpan, stride,
                                               cellAt(lx, lz + 1), maxZ, false, false,
                                               minX, maxX, minZ, maxZ,
                                               outVertices, outIndices);
                }
            }
        }
    }
}
