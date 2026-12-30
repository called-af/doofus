#include "DesertBiome.h"

BlockType DesertBiome::getTopBlock()
{
    return BlockType::Sand;
}

BlockType DesertBiome::getMiddleBlock()
{
    return BlockType::Sandstone;
}

BlockType DesertBiome::getBottomBlock()
{
    return BlockType::Stone;
}
