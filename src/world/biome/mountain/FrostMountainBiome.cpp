#include "FrostMountainBiome.h"

BlockType FrostMountainBiome::getTopBlock()
{
    return BlockType::Snow; // mahkota salju tebal + es di puncak tumpul
}

BlockType FrostMountainBiome::getMiddleBlock()
{
    return BlockType::FrostStone; // veneer batu beku di bawah permukaan salju
}

BlockType FrostMountainBiome::getBottomBlock()
{
    return BlockType::Stone;
}
