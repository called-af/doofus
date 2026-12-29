#include "VolcanicMountainBiome.h"

BlockType VolcanicMountainBiome::getTopBlock()
{
    return BlockType::Basalt;
}

BlockType VolcanicMountainBiome::getMiddleBlock()
{
    return BlockType::Obsidian;
}

BlockType VolcanicMountainBiome::getBottomBlock()
{
    return BlockType::Basalt;
}
