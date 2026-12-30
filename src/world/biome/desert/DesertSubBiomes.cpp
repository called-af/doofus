#include "DesertSubBiomes.h"

BlockType DesertCanyonBiome::getTopBlock() { return BlockType::RedSand; }
BlockType DesertCanyonBiome::getMiddleBlock() { return BlockType::Siltstone; }
BlockType DesertCanyonBiome::getBottomBlock() { return BlockType::Stone; }

BlockType DesertOasisBiome::getTopBlock() { return BlockType::Grass; }
BlockType DesertOasisBiome::getMiddleBlock() { return BlockType::Travertine; }
BlockType DesertOasisBiome::getBottomBlock() { return BlockType::Stone; }

BlockType DesertMesaBiome::getTopBlock() { return BlockType::BandedSandstone; }
BlockType DesertMesaBiome::getMiddleBlock() { return BlockType::Laterite; }
BlockType DesertMesaBiome::getBottomBlock() { return BlockType::Stone; }

BlockType DesertBadlandsBiome::getTopBlock() { return BlockType::BandedSandstone; }
BlockType DesertBadlandsBiome::getMiddleBlock() { return BlockType::Gypsum; }
BlockType DesertBadlandsBiome::getBottomBlock() { return BlockType::Stone; }
