#include "TerrainGenerator.h"

#include "biome/BiomeManager.h"
#include "climate/ClimateSampler.h"
#include "terrain/TerrainSampler.h"
#include "noise/FBMNoise.h"
#include "../core/Setting.h"

#include <algorithm>
#include <cmath>

TerrainGenerator::ColumnGrid
TerrainGenerator::buildColumnCache(const Chunk &chunk)
{
    ColumnGrid grid{};

    for (int x = 0; x < Chunk::SIZE; ++x)
    {
        for (int z = 0; z < Chunk::SIZE; ++z)
        {
            const int worldX = chunk.chunkX * Chunk::SIZE + x;
            const int worldZ = chunk.chunkZ * Chunk::SIZE + z;

            ColumnCache &c = grid[x][z];
            c.terrain = TerrainSampler::sample(worldX, worldZ);

            const float raw = (c.terrain.plateau - Setting::plateauThreshold) /
                              (1.0f - Setting::plateauThreshold);
            c.pRaw = std::clamp(raw, 0.0f, 1.0f);
            c.pDepth = c.pRaw * c.pRaw * (3.0f - 2.0f * c.pRaw); // smoothstep

            c.floorH = ContinentTerrain::computeBaseHeight(c.terrain);
            c.isIsland = (c.terrain.plateau >= Setting::plateauThreshold);

            c.canyonDepthRatio = HellTerrain::getCanyonDepthRatio(static_cast<float>(worldX), static_cast<float>(worldZ));
            c.crackIntensity = HellTerrain::getCrackIntensity(static_cast<float>(worldX), static_cast<float>(worldZ), c.canyonDepthRatio);
            c.pillarMask = HellTerrain::getPillarBiomeMask(static_cast<float>(worldX), static_cast<float>(worldZ));
            c.pillarExtraHeight = (c.pillarMask > 0.0f)
                ? HellTerrain::getPillarExtraHeight(static_cast<float>(worldX), static_cast<float>(worldZ))
                : 0;

            // Cache biome blend — dihitung sekali, dipakai ulang di generateSurface
            // ClimateSampler sudah include domain warp di dalamnya
            const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
            c.biomeBlend = BiomeManager::getBlend(c.terrain, climate, c.pDepth);

            // Volcanic Mountain overlay (rolls + layout are cached per cell).
            c.volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);

            // Desert Spike overlay (only when not volcanic).
            if (c.volcanic.mask <= 0.0f && c.isIsland)
                c.desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
        }
    }

    return grid;
}

void TerrainGenerator::generate(Chunk &chunk)
{
    for (int x = 0; x < Chunk::SIZE; ++x)
        for (int z = 0; z < Chunk::SIZE; ++z)
        {
            chunk.heightMap[x][z] = 0;
            for (int y = 0; y < Chunk::HEIGHT; ++y)
                chunk.blocks[x][y][z] = BlockType::Air;
        }

    const ColumnGrid cache = buildColumnCache(chunk);

    generateBaseTerrain(chunk, cache);
    generateSurface(chunk, cache);
    generateCaves(chunk, cache);
}

int TerrainGenerator::sampleHellFloorAt(int worldX, int worldZ)
{
    return HellTerrain::sampleFloorHeight(worldX, worldZ);
}

int TerrainGenerator::sampleContinentHeightAt(int worldX, int worldZ)
{
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    return ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
}

int TerrainGenerator::sampleContinentBodyBottomAt(int worldX, int worldZ)
{
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    int baseFloorY = sampleHellFloorAt(worldX, worldZ);
    return ContinentTerrain::sampleBodyBottomAt(worldX, worldZ, terrain, baseFloorY);
}

int TerrainGenerator::sampleHeightAt(int worldX, int worldZ)
{
    const VolcanicColumnSample volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    const int rawContinentH = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
    if (rawContinentH > 0)
    {
        if (volcanic.hollow)
        {
            const int floorY = volcanic.hasStomach
                ? std::max(sampleHellFloorAt(worldX, worldZ), volcanic.stomachFloorY)
                : sampleHellFloorAt(worldX, worldZ);
            return volcanic.hasSpikes() ? std::max(floorY, volcanic.highestSpikeTop())
                                        : floorY;
        }
        const int volcanicH = VolcanicMountain::applyTerrainHeight(rawContinentH, volcanic);
        int topH = volcanic.hasSpikes() ? std::max(volcanicH, volcanic.highestSpikeTop())
                                        : volcanicH;
        if (volcanic.mask <= 0.0f)
        {
            const DesertSpikeColumnSample desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
            if (desertSpike.mask > 0.0f)
                topH = std::max(topH, DesertSpike::applyTerrainHeight(rawContinentH, desertSpike));
            if (desertSpike.hasSpikes())
                topH = std::max(topH, desertSpike.highestSpikeTop());
        }
        return topH;
    }

    // Tier 1: Hell Floor & Canyon
    const int hellH = sampleHellFloorAt(worldX, worldZ);
    return volcanic.hasSpikes() ? std::max(hellH, volcanic.highestSpikeTop()) : hellH;
}

BlockType TerrainGenerator::sampleBlockAt(int worldX, int worldZ, int y)
{
    const VolcanicColumnSample volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);
    if (const VolcanicSpikeSpan *span = volcanic.spikeSpanAt(y))
        return VolcanicMountain::sampleSpikeBlock(worldX, worldZ, y, span->topY);

    const int baseFloorY = sampleHellFloorAt(worldX, worldZ);
    if (volcanic.hasStomach)
    {
        if (y == volcanic.stomachFloorY)
            return VolcanicMountain::sampleStomachFloorBlock(worldX, worldZ);
        if (y > baseFloorY && y < volcanic.stomachFloorY)
            return VolcanicMountain::sampleBodyBlock(worldX, worldZ, y, 1.0f);
        if (y > volcanic.stomachFloorY && y < volcanic.stomachCeilingY)
            return BlockType::Air;
    }
    if (volcanic.hollow)
    {
        if (y <= baseFloorY)
        {
            if (y <= Setting::hellCanyonRimY)
                return HellTerrain::sampleBlock(worldX, worldZ, y);
            return BlockType::Basalt;
        }
        return BlockType::Air;
    }

    if (volcanic.mask > 0.0f && y > baseFloorY)
    {
        const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
        const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
        if (rawTop > 0)
        {
            const int volcanicTop = VolcanicMountain::applyTerrainHeight(rawTop, volcanic);
            if (y > volcanicTop)
                return BlockType::Air;
            // Keep queries in sync with generated voxels: stems have gaps and
            // the original body ends at rawTop; the raised volcanic cap above
            // rawTop is always solid.
            if (y <= rawTop &&
                !ContinentTerrain::isSolidAt(worldX, worldZ, y, terrain, baseFloorY))
                return BlockType::Air;
            return VolcanicMountain::sampleBodyBlock(worldX, worldZ, y, volcanic.mask);
        }
    }

    if (volcanic.mask <= 0.0f && y > baseFloorY)
    {
        const DesertSpikeColumnSample desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
        if (const DesertSpikeSpan *dSpan = desertSpike.spikeSpanAt(y))
            return DesertSpike::sampleSpikeBlock(worldX, worldZ, y, dSpan->bottomY, dSpan->topY);
        if (desertSpike.mask > 0.0f)
        {
            const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
            const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
            if (rawTop > 0)
            {
                const int dTop = DesertSpike::applyTerrainHeight(rawTop, desertSpike);
                if (y > dTop)
                    return BlockType::Air;
                if (y <= rawTop &&
                    !ContinentTerrain::isSolidAt(worldX, worldZ, y, terrain, baseFloorY))
                    return BlockType::Air;
                return DesertSpike::sampleBodyBlock(worldX, worldZ, y, dTop,
                                                    desertSpike.mask, desertSpike.rockMask);
            }
        }
    }

    if (HellTerrain::getPillarBiomeMask(static_cast<float>(worldX), static_cast<float>(worldZ)) > 0.0f ||
        y <= Setting::hellCanyonRimY)
    {
        return HellTerrain::sampleBlock(worldX, worldZ, y);
    }

    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);

    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);

    const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);
    return BiomeManager::blendedTopBlock(blend, worldX, worldZ);
}

TerrainColumnSample
TerrainGenerator::sampleColumnAt(int worldX, int worldZ)
{
    TerrainColumnSample col;

    // Single pass over the expensive samplers. TerrainSampler is hit once and
    // its result is reused for height, body bottom and biome selection.
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    const VolcanicColumnSample volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);
    col.volcanicMask = volcanic.mask;
    col.volcanic = volcanic.mask > 0.0f;
    col.volcanicHollow = volcanic.hollow;
    col.volcanicStomach = volcanic.hasStomach;
    col.stomachFloorY = volcanic.stomachFloorY;
    col.stomachCeilingY = volcanic.stomachCeilingY;
    if (volcanic.hasStomach)
        col.stomachFloorSurface = VolcanicMountain::sampleStomachFloorBlock(worldX, worldZ);
    col.volcanicSpike = volcanic.hasSpikes();
    col.volcanicSpikeSpanCount = volcanic.spikeSpanCount;
    for (int i = 0; i < volcanic.spikeSpanCount; ++i)
        col.volcanicSpikeSpans[i] = volcanic.spikeSpans[i];

    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    col.pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);

    // Preserve the dynamic floor separately from the pillar height so the
    // LOD mesher can sample the exact pillar side materials per Y layer.
    col.dynamicFloorH = HellTerrain::sampleBaseFloorHeight(worldX, worldZ);
    const int pillarExtra = HellTerrain::getPillarExtraHeight(worldX, worldZ);
    col.hasPillar = pillarExtra > 0;
    col.floorH = col.hasPillar
                     ? std::min(Chunk::HEIGHT - 2, col.dynamicFloorH + pillarExtra)
                     : col.dynamicFloorH;

    // Climate + biome blend are only needed when a surface actually uses them,
    // and are shared between the hell and continent surfaces.
    bool haveBlend = false;
    BiomeBlend blend{};
    auto getBlend = [&]() -> const BiomeBlend &
    {
        if (!haveBlend)
        {
            const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);
            blend = BiomeManager::getBlend(terrain, climate, col.pDepth);
            haveBlend = true;
        }
        return blend;
    };

    const bool pillarBiome =
        HellTerrain::getPillarBiomeMask(static_cast<float>(worldX), static_cast<float>(worldZ)) > 0.0f;
    col.hellSurface = (pillarBiome || col.floorH <= Setting::hellCanyonRimY)
                          ? HellTerrain::sampleBlock(worldX, worldZ, col.floorH)
                          : BiomeManager::blendedTopBlock(getBlend(), worldX, worldZ);

    const int rawContTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
    DesertSpikeColumnSample desertSpike{};
    if (rawContTop > 0 && volcanic.mask <= 0.0f)
    {
        desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
        col.desertSpike = desertSpike.hasSpikes();
        col.desertSpikeSpanCount = desertSpike.spikeSpanCount;
        for (int i = 0; i < desertSpike.spikeSpanCount; ++i)
            col.desertSpikeSpans[i] = desertSpike.spikeSpans[i];
    }

    col.contTop = (rawContTop > 0)
        ? (volcanic.mask > 0.0f
            ? VolcanicMountain::applyTerrainHeight(rawContTop, volcanic)
            : DesertSpike::applyTerrainHeight(rawContTop, desertSpike))
        : 0;
    if (col.contTop > 0 && !volcanic.hollow)
    {
        // Reuse rawContTop instead of letting sampleBodyBottomAt() resample the
        // surface height a second time. The body slab stays anchored at the
        // raw continent height; volcanic height only adds rock above it.
        col.contBot = std::max(ContinentTerrain::minBodyBottomY(col.floorH),
                               ContinentTerrain::estimateBodyBottom(rawContTop, col.pDepth,
                                                                    worldX, worldZ));
        if (col.contTop >= col.contBot)
        {
            if (volcanic.mask > 0.0f)
                col.contSurface = VolcanicMountain::sampleBodyBlock(
                    worldX, worldZ, col.contTop, volcanic.mask);
            else if (desertSpike.mask > 0.0f)
                col.contSurface = DesertSpike::sampleBodyBlock(
                    worldX, worldZ, col.contTop, col.contTop,
                    desertSpike.mask, desertSpike.rockMask);
            else
                col.contSurface = BiomeManager::blendedTopBlock(getBlend(), worldX, worldZ);
        }
    }
    else if (volcanic.hollow)
    {
        // Continent is punched out all the way through its body; only the
        // independent spike spans (if any) remain above the hell floor.
        col.contTop = 0;
        col.contBot = 0;
        col.contSurface = BlockType::Air;
    }

    return col;
}

bool TerrainGenerator::isSolidAt(int worldX, int worldZ, int y)
{
    // Hell Underworld & Canyon Floor
    int baseFloorY = sampleHellFloorAt(worldX, worldZ);
    if (y <= baseFloorY)
        return true;

    const VolcanicColumnSample volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);
    if (volcanic.hasSpikeAt(y))
        return true;
    if (volcanic.hasStomach)
    {
        if (y <= volcanic.stomachFloorY)
            return true;
        if (y < volcanic.stomachCeilingY)
            return false;
    }
    if (volcanic.hollow)
        return false;

    // Tier 2: Continent & stem support (+ raised volcanic mountain cap)
    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    if (volcanic.mask > 0.0f)
    {
        const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
        if (rawTop > 0)
        {
            const int volcanicTop = VolcanicMountain::applyTerrainHeight(rawTop, volcanic);
            if (y > volcanicTop)
                return false;
            if (y > rawTop)
                return true;
        }
    }
    else
    {
        const DesertSpikeColumnSample desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
        if (desertSpike.hasSpikeAt(y))
            return true;
        if (desertSpike.mask > 0.0f)
        {
            const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
            if (rawTop > 0)
            {
                const int dTop = DesertSpike::applyTerrainHeight(rawTop, desertSpike);
                if (y > dTop)
                    return false;
                if (y > rawTop)
                    return true;
            }
        }
    }
    return ContinentTerrain::isSolidAt(worldX, worldZ, y, terrain, baseFloorY);
}

void TerrainGenerator::generateBaseTerrain(Chunk &chunk, const ColumnGrid &cache)
{
    for (int x = 0; x < Chunk::SIZE; ++x)
    {
        for (int z = 0; z < Chunk::SIZE; ++z)
        {
            const int worldX = chunk.chunkX * Chunk::SIZE + x;
            const int worldZ = chunk.chunkZ * Chunk::SIZE + z;

            const ColumnCache &col = cache[x][z];

            // TIER 1 — HELL UNDERWORLD, CANYON & LAVA VEIN NETWORK
            int baseFloorY = 0;
            HellTerrain::generateColumnBase(chunk, x, z, worldX, worldZ,
                                            col.floorH, col.canyonDepthRatio, col.crackIntensity,
                                            baseFloorY);
            chunk.heightMap[x][z] = baseFloorY;

            // TIER 2 — CONTINENT REALM & HOURGLASS STEM PILLARS
            if (!col.volcanic.hollow)
            {
                ContinentTerrain::generateColumnBase(chunk, x, z, worldX, worldZ,
                                                     col.terrain, col.pDepth, baseFloorY);

                // Raise the volcanic column with the union-of-mountains height
                // field, then replace mountain stone with hell rock inside the
                // core (mixed with Stone across the outer transition band).
                if (col.volcanic.mask > 0.0f)
                {
                    const int rawTop = chunk.heightMap[x][z];
                    if (rawTop > baseFloorY)
                    {
                        const int volcanicTop = VolcanicMountain::applyTerrainHeight(
                            rawTop, col.volcanic);
                        if (volcanicTop > rawTop)
                        {
                            for (int y = rawTop + 1; y <= volcanicTop; ++y)
                                chunk.blocks[x][y][z] = BlockType::Stone;
                            chunk.heightMap[x][z] = volcanicTop;
                        }

                        const int topY = std::min(Chunk::HEIGHT - 1, chunk.heightMap[x][z]);
                        for (int y = baseFloorY + 1; y <= topY; ++y)
                        {
                            if (chunk.blocks[x][y][z] == BlockType::Stone)
                            {
                                chunk.blocks[x][y][z] = VolcanicMountain::sampleBodyBlock(
                                    worldX, worldZ, y, col.volcanic.mask);
                            }
                        }
                    }
                }
                else if (col.desertSpike.mask > 0.0f)
                {
                    const int rawTop = chunk.heightMap[x][z];
                    if (rawTop > baseFloorY)
                    {
                        const int dTop = DesertSpike::applyTerrainHeight(rawTop, col.desertSpike);
                        if (dTop > rawTop)
                        {
                            for (int y = rawTop + 1; y <= dTop; ++y)
                                chunk.blocks[x][y][z] = BlockType::Stone;
                            chunk.heightMap[x][z] = dTop;
                        }
                        const int topY = std::min(Chunk::HEIGHT - 1, chunk.heightMap[x][z]);
                        for (int y = baseFloorY + 1; y <= topY; ++y)
                        {
                            if (chunk.blocks[x][y][z] == BlockType::Stone)
                            {
                                chunk.blocks[x][y][z] = DesertSpike::sampleBodyBlock(
                                    worldX, worldZ, y, topY,
                                    col.desertSpike.mask, col.desertSpike.rockMask);
                            }
                        }
                    }
                }
            }

            // Desert Spike tall rocky spires.
            for (int i = 0; i < col.desertSpike.spikeSpanCount; ++i)
            {
                const DesertSpikeSpan &span = col.desertSpike.spikeSpans[i];
                const int spikeBottom = std::max(baseFloorY + 1, span.bottomY);
                const int spikeTop = std::min(Chunk::HEIGHT - 1, span.topY);
                for (int y = spikeBottom; y <= spikeTop; ++y)
                {
                    chunk.blocks[x][y][z] = DesertSpike::sampleSpikeBlock(
                        worldX, worldZ, y, spikeBottom, spikeTop);
                }
            }

            // Subterranean volcanic stomach chamber: solid basin + lava/crust floor
            // and a domed cavern carved beneath the mountain roof.
            if (col.volcanic.hasStomach)
            {
                const int sFloor = std::clamp(col.volcanic.stomachFloorY, 1, Chunk::HEIGHT - 2);
                const int sCeil = std::clamp(col.volcanic.stomachCeilingY, sFloor + 1, Chunk::HEIGHT - 1);
                for (int y = baseFloorY + 1; y < sFloor; ++y)
                {
                    chunk.blocks[x][y][z] = VolcanicMountain::sampleBodyBlock(
                        worldX, worldZ, y, 1.0f);
                }
                chunk.blocks[x][sFloor][z] = VolcanicMountain::sampleStomachFloorBlock(
                    worldX, worldZ);
                for (int y = sFloor + 1; y < sCeil; ++y)
                {
                    chunk.blocks[x][y][z] = BlockType::Air;
                }
                if (col.volcanic.hollow && sFloor > chunk.heightMap[x][z])
                    chunk.heightMap[x][z] = sFloor;
            }

            // Inward-pointing spikes (mouth rim, inner shaft and outer biome
            // perimeter). Written after the continent so overhanging sections
            // stay visible over the void.
            for (int i = 0; i < col.volcanic.spikeSpanCount; ++i)
            {
                const VolcanicSpikeSpan &span = col.volcanic.spikeSpans[i];
                const int spikeBottom = std::max(baseFloorY + 1, span.bottomY);
                const int spikeTop = std::min(Chunk::HEIGHT - 1, span.topY);
                for (int y = spikeBottom; y <= spikeTop; ++y)
                {
                    chunk.blocks[x][y][z] = VolcanicMountain::sampleSpikeBlock(
                        worldX, worldZ, y, span.topY);
                }
            }

        }
    }
}

void TerrainGenerator::generateSurface(Chunk &chunk, const ColumnGrid &cache)
{
    for (int x = 0; x < Chunk::SIZE; ++x)
    {
        for (int z = 0; z < Chunk::SIZE; ++z)
        {
            const int worldX = chunk.chunkX * Chunk::SIZE + x;
            const int worldZ = chunk.chunkZ * Chunk::SIZE + z;

            const ColumnCache &col = cache[x][z];

            // Only stone tower/outcrop columns are finalized by
            // HellTerrain::generateColumnBase. Non-tower columns keep the
            // dynamic underlying hell biome floor and normal surface pass.
            if (col.pillarExtraHeight > 0)
                continue;

            // Volcanic Mountain columns are already fully materialized by the
            // base pass (hell-rock body, stone transition and rock spikes).
            if (col.volcanic.mask > 0.0f || col.volcanic.hasSpikes())
                continue;
            if (col.desertSpike.mask > 0.0f || col.desertSpike.hasSpikes())
                continue;

            // Blend sudah di-cache di buildColumnCache — tidak perlu hitung ulang
            const BiomeBlend &blend = col.biomeBlend;

            int layerDepth = 0;

            for (int y = Chunk::HEIGHT - 1; y >= 0; --y)
            {
                BlockType bt = chunk.blocks[x][y][z];
                if (bt == BlockType::Air)
                    continue;

                const bool airAbove = (y + 1 >= Chunk::HEIGHT) ||
                                      (chunk.blocks[x][y + 1][z] == BlockType::Air);

               
                // Tier 1 — Hell Canyon / Underworld surface
                if (bt == BlockType::Basalt || bt == BlockType::Obsidian || bt == BlockType::Ash ||
                    bt == BlockType::Cinder || bt == BlockType::Lava ||
                    (y <= Setting::hellCanyonFloorY + 2 && col.canyonDepthRatio > 0.07f))
                {
                    if (airAbove)
                    {
                        HellTerrain::generateColumnSurface(chunk, x, z, y, worldX, worldZ, col.canyonDepthRatio, col.crackIntensity);
                    }
                }
                // Tier 2 — Normal continent surface
                else if (bt == BlockType::Stone)
                {
                    if (airAbove)
                    {
                        chunk.blocks[x][y][z] = BiomeManager::blendedTopBlock(blend, worldX, worldZ);
                        layerDepth = 3;
                    }
                    else if (layerDepth > 0)
                    {
                        chunk.blocks[x][y][z] = BiomeManager::blendedMiddleBlock(blend, worldX, worldZ);
                        --layerDepth;
                    }
                }
            }
        }
    }
}

void TerrainGenerator::generateCaves(Chunk &chunk, const ColumnGrid &cache)
{
    for (int x = 0; x < Chunk::SIZE; ++x)
    {
        for (int z = 0; z < Chunk::SIZE; ++z)
        {
            const int worldX = chunk.chunkX * Chunk::SIZE + x;
            const int worldZ = chunk.chunkZ * Chunk::SIZE + z;

            const ColumnCache &col = cache[x][z];
            if (col.pillarExtraHeight > 0)
                continue;
            if (col.volcanic.hollow || col.volcanic.mask > 0.0f || col.volcanic.hasSpikes())
                continue;
            if (col.desertSpike.mask > 0.0f || col.desertSpike.hasSpikes())
                continue;

            const int surfaceH = chunk.heightMap[x][z];

            int caveMax = std::min(90, static_cast<int>(surfaceH * 0.70f));

            if (col.isIsland)
            {
                // Pakai surfaceH aktual (heightMap sudah dihitung di generateBaseTerrain)
                // supaya estimasi bodyBottom konsisten dengan generateColumnBase
                const int estimatedBodyBottom =
                    ContinentTerrain::estimateBodyBottom(surfaceH, col.pDepth, worldX, worldZ);

                caveMax = std::min(caveMax, estimatedBodyBottom - 2);
            }

            if (caveMax <= 5)
                continue;

            for (int y = 5; y < caveMax; ++y)
            {
                // Skip columns that cannot be carved: air is already empty and
                // without a vertical stone neighbour the carve is a no-op.
                if (chunk.blocks[x][y][z] == BlockType::Air)
                    continue;
                const bool hasNeighborStone =
                    (y > 0 && chunk.blocks[x][y - 1][z] == BlockType::Stone) ||
                    (y < Chunk::HEIGHT - 1 &&
                     chunk.blocks[x][y + 1][z] == BlockType::Stone);
                if (!hasNeighborStone)
                    continue;

                const float cave = FBMNoise::generate(worldX + y * 2, worldZ + y * 2, 3,
                                                      0.5f, 0.045f, Setting::seed);
                if (cave > 0.72f)
                    chunk.blocks[x][y][z] = BlockType::Air;
            }
        }
    }
}
