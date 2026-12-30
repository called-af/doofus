#pragma once

#include "../ChunkWorker.h"
#include "../block/BlockType.h"
#include <vector>

// Span representing a contiguous solid vertical segment in a column
struct LODSpan {
    int topY;
    int bottomY;
    BlockType surfaceType;
    bool needsBottomCap;
    bool needsSkirt;
    bool volcanic = false; // use per-Y Volcanic Mountain hell-rock materials
    bool frost = false;   // use per-Y Frost Mountain snow/ice materials
};

// Column representing all vertical spans at a given XZ sample point
struct LODColumn {
    std::vector<LODSpan> spans;
    int worldX = 0;
    int worldZ = 0;
    int dynamicFloorH = 0;
    bool hasPillar = false;
};

class LODMesher {
public:
    static void build(const LODMeshRequest &req, std::vector<float> &outVertices,
                      std::vector<unsigned int> &outIndices);

private:
    // Phase 2: LOD 1 & 2 (Voxel blocky)
    static void buildVoxelLOD(const LODMeshRequest &req, std::vector<float> &outVertices,
                              std::vector<unsigned int> &outIndices);

    // Phase 3: LOD 3, 4, 5 (Analytical multi-span)
    static void buildAnalyticalLOD(const LODMeshRequest &req, std::vector<float> &outVertices,
                                   std::vector<unsigned int> &outIndices);
};
