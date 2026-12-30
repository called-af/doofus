#include "MountainBiome.h"

BlockType MountainBiome::getTopBlock()    { return BlockType::Schist; }
BlockType MountainBiome::getMiddleBlock() { return BlockType::Gneiss; }
BlockType MountainBiome::getBottomBlock() { return BlockType::Stone; }
