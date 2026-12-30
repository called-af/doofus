#pragma once

#include "../Chunk.h"
#include "../block/BlockType.h"

struct TreeLODSample
{
    bool hasTrunk = false;
    int trunkBottomY = 0;
    int trunkTopY = 0;
    BlockType trunkBlock = BlockType::OakLog;

    bool hasCanopy = false;
    int canopyBottomY = 0;
    int canopyTopY = 0;
    BlockType canopyBlock = BlockType::OakLeaves;
};

class PlainsVegetation
{
public:
    // Populate tree clusters on Plains & grassy Mountain columns inside the given
    // chunk. Clusters are evaluated deterministically across chunk boundaries so
    // large canopies and branches never clip at chunk edges.
    static void generateChunk(Chunk &chunk);

    // Lightweight per-column LOD query returning trunk/canopy vertical spans.
    static TreeLODSample sampleLODColumn(int worldX, int worldZ);
};
