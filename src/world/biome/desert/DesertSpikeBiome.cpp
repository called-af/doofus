#include "DesertSpikeBiome.h"

BlockType DesertSpikeBiome::getTopBlock()
{
    return BlockType::BandedSandstone;
}

BlockType DesertSpikeBiome::getMiddleBlock()
{
    return BlockType::Siltstone;
}

BlockType DesertSpikeBiome::getBottomBlock()
{
    return BlockType::Basalt;
}
