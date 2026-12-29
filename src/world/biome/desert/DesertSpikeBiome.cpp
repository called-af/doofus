#include "DesertSpikeBiome.h"

BlockType DesertSpikeBiome::getTopBlock()
{
    return BlockType::Sand;
}

BlockType DesertSpikeBiome::getMiddleBlock()
{
    return BlockType::Stone;
}

BlockType DesertSpikeBiome::getBottomBlock()
{
    return BlockType::Basalt;
}
