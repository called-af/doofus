#include "LODMesher.h"
#include "../TerrainGenerator.h"
#include "../noise/FBMNoise.h"
#include "../noise/RidgeNoise.h"
#include "../terrain/TerrainSampler.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>

namespace
{

    // Push 1 vertex to the vertex buffer: [x, y, z, u, v, textureLayer, light]
    inline void pushVertex(std::vector<float> &vertexBuffer, float x,
                           float y, float z, float u, float v,
                           float textureLayer, float light)
    {
        vertexBuffer.push_back(x);
        vertexBuffer.push_back(y);
        vertexBuffer.push_back(z);
        vertexBuffer.push_back(u);
        vertexBuffer.push_back(v);
        vertexBuffer.push_back(textureLayer);
        vertexBuffer.push_back(light);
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
        if (blockType == BlockType::Lava)
            return 6;
        if (blockType == BlockType::Obsidian)
            return 7;
        if (blockType == BlockType::Ash)
            return 8;
        if (blockType == BlockType::Cinder)
            return 9;
        return 0;
    }

    // Emit horizontal top quad facing +Y
    void emitTopQuad(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                     float minX, float maxX, float minZ, float maxZ, float y,
                     BlockType blockType)
    {
        const float layer = (float)getTextureLayerForFace(blockType, 1, false);
        constexpr float light = 1.0f;
        const float u0 = minX, v0 = minZ;
        const float u1 = maxX, v1 = maxZ;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 7);

        // CCW when seen from above
        pushVertex(vertexBuffer, minX, y, maxZ, u0, v1, layer, light);
        pushVertex(vertexBuffer, maxX, y, maxZ, u1, v1, layer, light);
        pushVertex(vertexBuffer, maxX, y, minZ, u1, v0, layer, light);
        pushVertex(vertexBuffer, minX, y, minZ, u0, v0, layer, light);

        pushQuadIndices(indexBuffer, base, 0, 1, 2, 3);
    }

    // Emit horizontal bottom quad facing -Y
    void emitBottomQuad(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                        float minX, float maxX, float minZ, float maxZ, float y,
                        BlockType blockType)
    {
        const float layer = (float)getTextureLayerForFace(blockType, 1, true);
        constexpr float light = 0.55f;
        const float u0 = minX, v0 = minZ;
        const float u1 = maxX, v1 = maxZ;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 7);

        // CCW looking from below (-Y)
        pushVertex(vertexBuffer, minX, y, maxZ, u0, v1, layer, light);
        pushVertex(vertexBuffer, maxX, y, maxZ, u1, v1, layer, light);
        pushVertex(vertexBuffer, maxX, y, minZ, u1, v0, layer, light);
        pushVertex(vertexBuffer, minX, y, minZ, u0, v0, layer, light);

        pushQuadIndices(indexBuffer, base, 0, 3, 2, 1);
    }

    // Emit vertical quad along X plane (facing +X if !isBackFace, -X if isBackFace)
    void emitSideQuadX(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                       float x, float minY, float maxY,
                       float minZ, float maxZ, bool isBackFace, BlockType blockType)
    {
        if (minY >= maxY)
            return;

        float layer = (float)getTextureLayerForFace(blockType, 0, isBackFace);
        if (blockType == BlockType::Grass && (maxY - minY) > 2.0f)
            layer = 3.0f; // Stone on sheer vertical cliff faces
        constexpr float light = 0.80f;
        const float u0 = minZ, v0 = minY;
        const float u1 = maxZ, v1 = maxY;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 7);

        if (!isBackFace)
        {
            // +X normal
            pushVertex(vertexBuffer, x, minY, minZ, u0, v0, layer, light);
            pushVertex(vertexBuffer, x, maxY, minZ, u0, v1, layer, light);
            pushVertex(vertexBuffer, x, maxY, maxZ, u1, v1, layer, light);
            pushVertex(vertexBuffer, x, minY, maxZ, u1, v0, layer, light);
        }
        else
        {
            // -X normal
            pushVertex(vertexBuffer, x, minY, maxZ, u0, v0, layer, light);
            pushVertex(vertexBuffer, x, maxY, maxZ, u0, v1, layer, light);
            pushVertex(vertexBuffer, x, maxY, minZ, u1, v1, layer, light);
            pushVertex(vertexBuffer, x, minY, minZ, u1, v0, layer, light);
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
                               int stride, bool expandStemSpanTop, float pDepth, LODColumn &col)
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
                    col.spans.push_back({spanTop, stemSpanBot, BlockType::Stone, true, true});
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

    // Emit vertical quad along Z plane (facing +Z if !isBackFace, -Z if isBackFace)
    void emitSideQuadZ(std::vector<float> &vertexBuffer, std::vector<unsigned int> &indexBuffer,
                       float z, float minX, float maxX,
                       float minY, float maxY, bool isBackFace, BlockType blockType)
    {
        if (minY >= maxY)
            return;

        float layer = (float)getTextureLayerForFace(blockType, 2, isBackFace);
        if (blockType == BlockType::Grass && (maxY - minY) > 2.0f)
            layer = 3.0f; // Stone on sheer vertical cliff faces
        constexpr float light = 0.70f;
        const float u0 = minX, v0 = minY;
        const float u1 = maxX, v1 = maxY;
        const unsigned int base = static_cast<unsigned int>(vertexBuffer.size() / 7);

        if (!isBackFace)
        {
            // +Z normal
            pushVertex(vertexBuffer, maxX, minY, z, u0, v0, layer, light);
            pushVertex(vertexBuffer, maxX, maxY, z, u0, v1, layer, light);
            pushVertex(vertexBuffer, minX, maxY, z, u1, v1, layer, light);
            pushVertex(vertexBuffer, minX, minY, z, u1, v0, layer, light);
        }
        else
        {
            // -Z normal
            pushVertex(vertexBuffer, minX, minY, z, u0, v0, layer, light);
            pushVertex(vertexBuffer, minX, maxY, z, u0, v1, layer, light);
            pushVertex(vertexBuffer, maxX, maxY, z, u1, v1, layer, light);
            pushVertex(vertexBuffer, maxX, minY, z, u1, v0, layer, light);
        }

        pushQuadIndices(indexBuffer, base, 0, 1, 2, 3);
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
        const TerrainColumnSample s = TerrainGenerator::sampleColumnAt(wx, wz);

        // Tier 1 Hell Floor span: 0..floorH
        col.spans.push_back({s.floorH, 0, s.hellSurface, false, true});

        // Tier 2 Continent + Hourglass stem
        if (s.contTop > 0 && s.contTop >= s.contBot)
        {
            const int finalContinentBot =
                scanHourglassStemSpans(wx, wz, s.floorH, s.contBot, stride, false, s.pDepth, col);
            col.spans.push_back({s.contTop, finalContinentBot, s.contSurface, true, true});
        }

        return col;
    };

    // Pre-sample the tile once. Columns are referenced instead of copied, so
    // no per-query allocation happens. Tile borders emit a full wall and never
    // read the neighbouring column, so no outside ring is needed.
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

    // Emit faces for all columns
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

            for (const auto &span : col.spans)
            {
                const float topY = static_cast<float>(span.topY + stride);
                const float botY = static_cast<float>(span.bottomY);

                // Force a complete wall on the actual tile boundary.
                //
                // At a real tile boundary we must not trust the sampled border
                // column. The adjacent tile may be using a different LOD/stride.
                //
                // Full wall guarantees that the LOD transition has overlapping
                // geometry instead of relying on neighbor coverage.
                auto emitFullBoundaryWall =
                    [&](float borderCoord, bool isXAxis, bool isBackFace)
                {
                    if (botY >= topY)
                        return;

                    BlockType sideType =
                        (span.topY >= 270)
                            ? BlockType::Stone
                            : ((span.topY <= Setting::hellCanyonRimY)
                                   ? BlockType::Basalt
                                   : BlockType::Stone);

                    if (isXAxis)
                    {
                        emitSideQuadX(
                            outVertices,
                            outIndices,
                            borderCoord,
                            botY,
                            topY,
                            minZ,
                            maxZ,
                            isBackFace,
                            sideType);
                    }
                    else
                    {
                        emitSideQuadZ(
                            outVertices,
                            outIndices,
                            borderCoord,
                            minX,
                            maxX,
                            botY,
                            topY,
                            isBackFace,
                            sideType);
                    }
                };

                // Top quad
                emitTopQuad(outVertices, outIndices, minX, maxX, minZ, maxZ, topY, span.surfaceType);

                // Bottom quad (for floating continent bodies)
                if (span.needsBottomCap)
                {
                    BlockType botType = (span.bottomY >= 270) ? BlockType::Stone : BlockType::Stone;
                    emitBottomQuad(outVertices, outIndices, minX, maxX, minZ, maxZ, botY, botType);
                }

                // Helper to emit exposed vertical side faces
                auto emitSideAgainstNeighbor = [&](const LODColumn &nCol, float borderCoord, bool isXAxis, bool isBackFace)
                {
                    int exposedBot = -1;
                    int exposedTop = -1;

                    auto closeExposed = [&](int eBot, int eTop)
                    {
                        if (eBot < 0 || eTop < eBot)
                            return;
                        float y0 = static_cast<float>(eBot);
                        float y1 = static_cast<float>(eTop + stride);
                        BlockType sideType = (eTop >= 270) ? BlockType::Stone : ((eTop <= Setting::hellCanyonRimY) ? BlockType::Basalt : BlockType::Stone);
                        if (isXAxis)
                            emitSideQuadX(outVertices, outIndices, borderCoord, y0, y1, minZ, maxZ, isBackFace, sideType);
                        else
                            emitSideQuadZ(outVertices, outIndices, borderCoord, minX, maxX, y0, y1, isBackFace, sideType);
                    };

                    for (int y = span.bottomY; y <= span.topY; y += stride)
                    {
                        bool neighborCovered = false;
                        for (const auto &nSpan : nCol.spans)
                        {
                            if (y >= nSpan.bottomY && y <= nSpan.topY)
                            {
                                neighborCovered = true;
                                break;
                            }
                        }

                        if (!neighborCovered)
                        {
                            if (exposedBot == -1)
                                exposedBot = y;
                            exposedTop = y;
                        }
                        else if (exposedBot != -1)
                        {
                            closeExposed(exposedBot, exposedTop);
                            exposedBot = -1;
                            exposedTop = -1;
                        }
                    }

                    if (exposedBot != -1)
                    {
                        closeExposed(exposedBot, exposedTop);
                    }
                };

                // -X
                if (lx == 0)
                {
                    emitFullBoundaryWall(minX, true, true);
                }
                else
                {
                    emitSideAgainstNeighbor(cellAt(lx - 1, lz), minX, true, true);
                }

                // +X
                if (lx == GRID_SIZE - 1)
                {
                    emitFullBoundaryWall(maxX, true, false);
                }
                else
                {
                    emitSideAgainstNeighbor(cellAt(lx + 1, lz), maxX, true, false);
                }

                // -Z
                if (lz == 0)
                {
                    emitFullBoundaryWall(minZ, false, true);
                }
                else
                {
                    emitSideAgainstNeighbor(cellAt(lx, lz - 1), minZ, false, true);
                }

                // +Z
                if (lz == GRID_SIZE - 1)
                {
                    emitFullBoundaryWall(maxZ, false, false);
                }
                else
                {
                    emitSideAgainstNeighbor(cellAt(lx, lz + 1), maxZ, false, false);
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
    constexpr int kMaxWallDrop = 64;        // Max skirt drop height clamping
    const int tileWidthBlocks = covChunks * Chunk::SIZE;

    const int baseWorldX = req.tileX * tileWidthBlocks;
    const int baseWorldZ = req.tileZ * tileWidthBlocks;


    // Fast analytical column sampler
    auto sampleAnalyticalColumn = [&](int wx, int wz) -> LODColumn
    {
        LODColumn col;
        const TerrainColumnSample s = TerrainGenerator::sampleColumnAt(wx, wz);

        // 1. Tier 1: Hell Floor
        col.spans.push_back({s.floorH, 0, s.hellSurface, false, true});

        // 2. Tier 2: Continent (Plateau Body Slab) + Hourglass stem pillars
        if (s.contTop > 0 && s.contTop >= s.contBot)
        {
            // Analytical spans are emitted with their stored top Y directly
            // (no extra stride), so detached stem runs must already carry
            // their full height. buildVoxelLOD adds stride at emit time and
            // passes false here.
            const int finalContinentBot =
                scanHourglassStemSpans(wx, wz, s.floorH, s.contBot, stride, true, s.pDepth, col);
            col.spans.push_back({s.contTop, finalContinentBot, s.contSurface, true, true});
        }

        return col;
    };

    // Pre-sample the tile once (no per-query copies). Borders emit a full wall,
    // so the neighbouring column is never read outside the tile.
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

    // Emit top caps, bottom caps, and connecting skirts with clamping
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

            for (const auto &span : col.spans)
            {
                const float topY = static_cast<float>(span.topY);
                const float botY = static_cast<float>(span.bottomY);

                // Force a complete wall on the real tile boundary.
                //
                // Do not use the synthetic neighbor on a tile edge.
                // The adjacent tile may have a different LOD/stride, so
                // neighbor span matching is not reliable there.
                auto emitFullBoundaryWall =
                    [&](float borderCoord, bool isXAxis, bool isBackFace)
                {
                    if (botY >= topY)
                        return;

                    BlockType sideType =
                        (span.topY >= 270)
                            ? BlockType::Stone
                            : ((span.topY <= Setting::hellCanyonRimY)
                                   ? BlockType::Basalt
                                   : BlockType::Stone);

                    if (isXAxis)
                    {
                        emitSideQuadX(
                            outVertices,
                            outIndices,
                            borderCoord,
                            botY,
                            topY,
                            minZ,
                            maxZ,
                            isBackFace,
                            sideType);
                    }
                    else
                    {
                        emitSideQuadZ(
                            outVertices,
                            outIndices,
                            borderCoord,
                            minX,
                            maxX,
                            botY,
                            topY,
                            isBackFace,
                            sideType);
                    }
                };

                // Top Cap
                emitTopQuad(outVertices, outIndices, minX, maxX, minZ, maxZ, topY, span.surfaceType);

                // Bottom Cap (for floating continent tiers)
                if (span.needsBottomCap)
                {
                    BlockType botType = (span.bottomY >= 270) ? BlockType::Stone : BlockType::Stone;
                    emitBottomQuad(outVertices, outIndices, minX, maxX, minZ, maxZ, botY, botType);
                }

                // Helper to emit watertight skirts against neighbor
                auto emitSkirtsAgainstNeighbor = [&](const LODColumn &nCol, float borderCoord, bool isXAxis, bool isBackFace)
                {
                    // Match the neighbour span with the largest vertical overlap.
                    // Picking the first span blindly breaks once a column also
                    // carries hourglass stem segments (hell floor / stem / body
                    // would all be treated as the same tier).
                    const LODSpan *matchingSpan = nullptr;
                    int bestOverlap = 0;
                    for (const auto &nSpan : nCol.spans)
                    {
                        const int overlap = std::min(span.topY, nSpan.topY) -
                                            std::max(span.bottomY, nSpan.bottomY);
                        if (overlap > bestOverlap)
                        {
                            bestOverlap = overlap;
                            matchingSpan = &nSpan;
                        }
                    }

                    if (matchingSpan)
                    {
                        if (span.topY > matchingSpan->topY)
                        {
                            const int dropY = std::max(matchingSpan->topY, span.topY - kMaxWallDrop);
                            BlockType sideType = (span.topY >= 270) ? BlockType::Stone : ((span.topY <= Setting::hellCanyonRimY) ? BlockType::Basalt : BlockType::Stone);
                            if (isXAxis)
                                emitSideQuadX(outVertices, outIndices, borderCoord, static_cast<float>(dropY), topY, minZ, maxZ, isBackFace, sideType);
                            else
                                emitSideQuadZ(outVertices, outIndices, borderCoord, minX, maxX, static_cast<float>(dropY), topY, isBackFace, sideType);
                        }

                        if (span.needsBottomCap && span.bottomY < matchingSpan->bottomY)
                        {
                            const int riseY = std::min(matchingSpan->bottomY, span.bottomY + kMaxWallDrop);
                            BlockType sideType = (span.bottomY >= 270) ? BlockType::Stone : BlockType::Stone;
                            if (isXAxis)
                                emitSideQuadX(outVertices, outIndices, borderCoord, botY, static_cast<float>(riseY), minZ, maxZ, isBackFace, sideType);
                            else
                                emitSideQuadZ(outVertices, outIndices, borderCoord, minX, maxX, botY, static_cast<float>(riseY), isBackFace, sideType);
                        }
                    }
                    else
                    {
                        const int dropY = std::max(span.bottomY, span.topY - kMaxWallDrop);
                        BlockType sideType = (span.bottomY >= 270) ? BlockType::Stone : BlockType::Stone;
                        if (isXAxis)
                            emitSideQuadX(outVertices, outIndices, borderCoord, static_cast<float>(dropY), topY, minZ, maxZ, isBackFace, sideType);
                        else
                            emitSideQuadZ(outVertices, outIndices, borderCoord, minX, maxX, static_cast<float>(dropY), topY, isBackFace, sideType);
                    }
                };

                // -X
                if (lx == 0)
                {
                    emitFullBoundaryWall(minX, true, true);
                }
                else
                {
                    emitSkirtsAgainstNeighbor(cellAt(lx - 1, lz), minX, true, true);
                }

                // +X
                if (lx == GRID_SIZE - 1)
                {
                    emitFullBoundaryWall(maxX, true, false);
                }
                else
                {
                    emitSkirtsAgainstNeighbor(cellAt(lx + 1, lz), maxX, true, false);
                }

                // -Z
                if (lz == 0)
                {
                    emitFullBoundaryWall(minZ, false, true);
                }
                else
                {
                    emitSkirtsAgainstNeighbor(cellAt(lx, lz - 1), minZ, false, true);
                }

                // +Z
                if (lz == GRID_SIZE - 1)
                {
                    emitFullBoundaryWall(maxZ, false, false);
                }
                else
                {
                    emitSkirtsAgainstNeighbor(cellAt(lx, lz + 1), maxZ, false, false);
                }
            }
        }
    }
}
