#include "BiggerMountainBiome.h"

BlockType BiggerMountainBiome::getTopBlock()
{
    return BlockType::Snow; // salju/es hanya di puncak sub-biome ini
}

BlockType BiggerMountainBiome::getMiddleBlock()
{
    return BlockType::Gneiss; // gneiss gelap di bawah mahkota salju
}

BlockType BiggerMountainBiome::getBottomBlock()
{
    return BlockType::Stone;
}
