#include "TerrainGenerator.h"

#include "biome/BiomeManager.h"
#include "climate/ClimateSampler.h"
#include "terrain/RockPalette.h"
#include "terrain/TerrainSampler.h"
#include "vegetation/PlainsVegetation.h"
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
            c.family = BiomeManager::blendFamily(c.biomeBlend);
            c.rockPatch = RockPalette::bodyPatch(worldX, worldZ);

            // Volcanic Mountain overlay (rolls + layout are cached per cell).
            c.volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);

            // Frost Mountain overlay — never overlaps a volcanic column.
            if (c.volcanic.mask <= 0.0f)
                c.frost = FrostMountain::sampleColumn(worldX, worldZ);

            // Desert sub-biome overlay (canyon / oasis / mesa / badlands) and
            // the existing Desert Spike overlay. A desert sub-biome feature
            // owns its footprint; Desert Spike fills the remaining desert.
            if (c.volcanic.mask <= 0.0f && c.frost.mask <= 0.0f && c.isIsland)
            {
                c.desertTerrain = DesertTerrain::sampleColumn(worldX, worldZ, &c.terrain);
                if (!c.desertTerrain.active())
                    c.desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
            }

            // Inland water-filled hollows: only normal Mountain/Plains
            // highlands, never under any specialized overlay. Avoid gating by
            // per-column blend family here so a large lake never punches holes
            // inside its own water surface when a small patch leans toward Desert.
            if (c.isIsland && c.volcanic.mask <= 0.0f && c.frost.mask <= 0.0f &&
                c.pillarExtraHeight <= 0 && !c.desertTerrain.active() &&
                c.desertSpike.mask <= 0.0f)
            {
                c.lake = ContinentLakes::sampleColumn(worldX, worldZ, &c.terrain, -1, true);
            }
        }
    }

    return grid;
}

void TerrainGenerator::generate(Chunk &chunk)
{
    for (int x = 0; x < Chunk::SIZE; ++x)
    {
        for (int z = 0; z < Chunk::SIZE; ++z)
        {
            chunk.heightMap[x][z] = 0;
            for (int y = 0; y < Chunk::HEIGHT; ++y)
                chunk.blocks[x][y][z] = BlockType::Air;
        }
    }
    chunk.liquids.reset();

    const ColumnGrid cache = buildColumnCache(chunk);

    generateBaseTerrain(chunk, cache);
    generateSurface(chunk, cache);
    generateCaves(chunk, cache);
    PlainsVegetation::generateChunk(chunk);

    // Solid blocks always take priority over liquid cells.
    chunk.sanitizeLiquids();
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
    const FrostColumnSample frost = FrostMountain::sampleColumn(worldX, worldZ);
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
        if (volcanic.mask <= 0.0f && frost.mask > 0.0f)
        {
            const int frostH = FrostMountain::applyTerrainHeight(rawContinentH, frost);
            topH = frost.hasSpikes() ? std::max(frostH, frost.highestSpikeTop()) : frostH;
        }
        else if (volcanic.mask <= 0.0f)
        {
            const DesertTerrainColumnSample desert = DesertTerrain::sampleColumn(worldX, worldZ);
            if (desert.active())
            {
                topH = DesertTerrain::applyTerrainHeight(rawContinentH, desert);
            }
            else
            {
                const DesertSpikeColumnSample desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
                if (desertSpike.mask > 0.0f)
                {
                    topH = std::max(topH, DesertSpike::applyTerrainHeight(rawContinentH, desertSpike));
                }
                else if (HellTerrain::getPillarExtraHeight(worldX, worldZ) <= 0)
                {
                    const ContinentLakeColumnSample lake = ContinentLakes::sampleColumn(
                        worldX, worldZ, &terrain, rawContinentH, true);
                    if (lake.active)
                        topH = lake.highestSolidTop();
                }
                if (desertSpike.hasSpikes())
                    topH = std::max(topH, desertSpike.highestSpikeTop());
            }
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
    const FrostColumnSample frost = FrostMountain::sampleColumn(worldX, worldZ);
    if (const FrostSpikeSpan *frostSpan = frost.spikeSpanAt(y))
        return FrostMountain::sampleSpikeBlock(worldX, worldZ, y, *frostSpan);

    const int baseFloorY = sampleHellFloorAt(worldX, worldZ);
    if (volcanic.hasStomach)
    {
        if (y == volcanic.stomachFloorY)
            {
                if (VolcanicMountain::sampleStomachFloorLiquid(worldX, worldZ) != LiquidType::None)
                    return BlockType::Air;
                return VolcanicMountain::sampleStomachFloorBlock(worldX, worldZ);
            }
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

    if (volcanic.mask <= 0.0f && frost.mask > 0.0f && y > baseFloorY)
    {
        const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
        const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
        if (rawTop > 0)
        {
            const int frostTop = FrostMountain::applyTerrainHeight(rawTop, frost);
            if (y > frostTop)
                return BlockType::Air;
            // Keep queries in sync with generated voxels: below rawTop the
            // continent body/stem is only solid where ContinentTerrain puts it.
            if (y <= rawTop &&
                !ContinentTerrain::isSolidAt(worldX, worldZ, y, terrain, baseFloorY))
                return BlockType::Air;
            if (y == frostTop)
                return FrostMountain::sampleSurfaceBlock(
                    worldX, worldZ, frostTop,
                    frost.mask, frost.cirqueMask, frost.lakeMask, frost.canyonMask,
                    frost.boulderMask, frost.crackMask);
            if (y >= frostTop - 3)
                return FrostMountain::sampleVeneerBlock(
                    worldX, worldZ, y, frostTop,
                    frost.mask, frost.cirqueMask, frost.lakeMask, frost.canyonMask,
                    frost.boulderMask, frost.crackMask);
            return FrostMountain::sampleBodyBlock(
                worldX, worldZ, y, frostTop, frost.mask, frost.cirqueMask, frost.canyonMask);
        }
    }
    else if (volcanic.mask <= 0.0f && y > baseFloorY)
    {
        const DesertTerrainColumnSample desert = DesertTerrain::sampleColumn(worldX, worldZ);
        if (desert.active())
        {
            const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
            const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
            if (rawTop > 0)
            {
                if (y > desert.highestSolidTop())
                    return BlockType::Air;
                const float raw = (terrain.plateau - Setting::plateauThreshold) /
                                  (1.0f - Setting::plateauThreshold);
                const float pRaw = std::clamp(raw, 0.0f, 1.0f);
                const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
                int bodyBottom = std::max(
                    ContinentTerrain::minBodyBottomY(baseFloorY),
                    ContinentTerrain::estimateBodyBottom(rawTop, pDepth, worldX, worldZ));
                // Carry extra body rock just below any carved oasis/canyon
                // floor so thin-rim lowlands keep a solid underside.
                if (desert.groundTop - 2 < bodyBottom)
                    bodyBottom = std::max(baseFloorY + 1, desert.groundTop - 2);
                if (y >= bodyBottom)
                    return DesertTerrain::sampleBlockAt(worldX, worldZ, y, desert);
            }
        }
        else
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
                                                        desertSpike.mask, desertSpike.rockMask,
                                                        desertSpike.transition);
                }
            }
        }
    }

    if (HellTerrain::getPillarBiomeMask(static_cast<float>(worldX), static_cast<float>(worldZ)) > 0.0f ||
        y <= Setting::hellCanyonRimY)
    {
        if (HellTerrain::sampleLiquidAt(worldX, worldZ, y) != LiquidType::None)
            return BlockType::Air;
        return HellTerrain::sampleBlock(worldX, worldZ, y);
    }

    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);

    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                      (1.0f - Setting::plateauThreshold);
    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);

    const BiomeBlend blend = BiomeManager::getBlend(terrain, climate, pDepth);
    const BiomeFamily family = BiomeManager::blendFamily(blend);
    const float patch = RockPalette::bodyPatch(worldX, worldZ);
    const int topY = sampleHeightAt(worldX, worldZ);

    // Inland lake columns: exact water/bed/body query matching generation.
    const ContinentLakeColumnSample lake = ContinentLakes::sampleColumn(
        worldX, worldZ, &terrain, -1);
    if (lake.active)
    {
        if (y > lake.highestSolidTop())
            return BlockType::Air;
        if (y > lake.groundTop)
            return BlockType::Air;

        int bodyBottom = std::max(
            ContinentTerrain::minBodyBottomY(baseFloorY),
            ContinentTerrain::estimateBodyBottom(lake.rawHeight, pDepth, worldX, worldZ));
        if (lake.groundTop - 2 < bodyBottom)
            bodyBottom = std::max(baseFloorY + 1, lake.groundTop - 2);
        if (y < bodyBottom)
            return ContinentTerrain::isSolidAt(worldX, worldZ, y, terrain, baseFloorY)
                ? BlockType::Stone : BlockType::Air;

        if (y == lake.groundTop)
            return ContinentLakes::sampleTopBlock(worldX, worldZ, lake);
        if (y >= lake.groundTop - 3)
            return ContinentLakes::sampleSubBlock(worldX, worldZ, y, lake);

        const int bodyGradientBottom = std::max(1, lake.groundTop - 4 - 72);
        if (y >= bodyGradientBottom)
        {
            if (family == BiomeFamily::Mountain)
                return RockPalette::mountainBodyBlock(
                    worldX, worldZ, y, lake.groundTop, patch);
            if (family == BiomeFamily::Plains)
                return RockPalette::plainsBodyBlock(
                    worldX, worldZ, y, lake.groundTop, patch);
        }
        return BlockType::Stone;
    }

    if (family == BiomeFamily::Mountain)
        return RockPalette::mountainTopBlock(worldX, worldZ, y, topY, patch);
    if (family == BiomeFamily::Plains)
        return RockPalette::plainsExposedTopBlock(worldX, worldZ);
    return BiomeManager::blendedTopBlock(blend, worldX, worldZ);
}

LiquidType TerrainGenerator::sampleLiquidAt(int worldX, int worldZ, int y)
{
    // Hell surface liquid (fissure lava) lives at the dynamic hell floor top.
    if (HellTerrain::sampleLiquidAt(worldX, worldZ, y) != LiquidType::None)
        return HellTerrain::sampleLiquidAt(worldX, worldZ, y);

    const VolcanicColumnSample volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);
    if (volcanic.hasStomach && y == volcanic.stomachFloorY)
        return VolcanicMountain::sampleStomachFloorLiquid(worldX, worldZ);

    if (volcanic.hasSpikeAt(y) || volcanic.spikeSpanAt(y))
        return LiquidType::None;

    const FrostColumnSample frost = FrostMountain::sampleColumn(worldX, worldZ);
    if (frost.hasSpikeAt(y))
        return LiquidType::None;

    // Water overlays on the continent tier.
    if (volcanic.mask > 0.0f || frost.mask > 0.0f || volcanic.hollow)
        return LiquidType::None;

    const TerrainSample terrain = TerrainSampler::sample(worldX, worldZ);
    const int rawContTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
    if (rawContTop <= 0)
        return LiquidType::None;

    const DesertTerrainColumnSample desert = DesertTerrain::sampleColumn(
        worldX, worldZ, &terrain, rawContTop);
    if (desert.active())
        return DesertTerrain::sampleLiquidAt(worldX, worldZ, y, desert);

    const DesertSpikeColumnSample desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
    if (desertSpike.mask > 0.0f)
        return LiquidType::None;

    const ContinentLakeColumnSample lake = ContinentLakes::sampleColumn(
        worldX, worldZ, &terrain, rawContTop, true);
    if (lake.active)
        return ContinentLakes::sampleLiquidAt(worldX, worldZ, y, lake);

    return LiquidType::None;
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
    col.stomachFloorLiquid = VolcanicMountain::sampleStomachFloorLiquid(worldX, worldZ);
    if (volcanic.hasStomach)
    {
        if (col.stomachFloorLiquid != LiquidType::None)
            col.stomachFloorSurface = VolcanicMountain::sampleSolidBlock(
                worldX, worldZ, volcanic.stomachFloorY - 1);
        else
            col.stomachFloorSurface = VolcanicMountain::sampleStomachFloorBlock(worldX, worldZ);
    }
    col.volcanicSpike = volcanic.hasSpikes();
    col.volcanicSpikeSpanCount = volcanic.spikeSpanCount;
    for (int i = 0; i < volcanic.spikeSpanCount; ++i)
        col.volcanicSpikeSpans[i] = volcanic.spikeSpans[i];

    // Frost Mountain overlay — mutually exclusive with a volcanic column.
    const FrostColumnSample frost = FrostMountain::sampleColumn(worldX, worldZ);
    col.frostMask = frost.mask;
    col.frost = frost.mask > 0.0f;
    col.frostSpike = frost.hasSpikes();
    col.frostSpikeSpanCount = frost.spikeSpanCount;
    for (int i = 0; i < frost.spikeSpanCount; ++i)
        col.frostSpikeSpans[i] = frost.spikeSpans[i];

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

    // Family-aware top block (snow cap / gradasi batu gunung / bongkah plains)
    auto familyTop = [&](int surfaceY) -> BlockType
    {
        const BiomeBlend &b = getBlend();
        const BiomeFamily family = BiomeManager::blendFamily(b);
        const float patch = RockPalette::bodyPatch(worldX, worldZ);
        if (family == BiomeFamily::Mountain)
            return RockPalette::mountainTopBlock(worldX, worldZ, surfaceY, surfaceY, patch);
        if (family == BiomeFamily::Plains)
            return RockPalette::plainsExposedTopBlock(worldX, worldZ);
        return BiomeManager::blendedTopBlock(b, worldX, worldZ);
    };

    const bool pillarBiome =
        HellTerrain::getPillarBiomeMask(static_cast<float>(worldX), static_cast<float>(worldZ)) > 0.0f;
    col.hellLiquid = col.hasPillar
        ? LiquidType::None
        : HellTerrain::sampleLiquidAt(worldX, worldZ, col.floorH);
    if (col.hellLiquid != LiquidType::None)
        col.hellSurface = HellTerrain::sampleBlock(worldX, worldZ, col.floorH - 1);
    else if (pillarBiome || col.floorH <= Setting::hellCanyonRimY)
        col.hellSurface = HellTerrain::sampleBlock(worldX, worldZ, col.floorH);
    else
        col.hellSurface = familyTop(col.floorH);

    const int rawContTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
    DesertSpikeColumnSample desertSpike{};
    DesertTerrainColumnSample desertTerrain{};
    if (rawContTop > 0 && volcanic.mask <= 0.0f && frost.mask <= 0.0f)
    {
        desertTerrain = DesertTerrain::sampleColumn(worldX, worldZ, &terrain, rawContTop);
        if (!desertTerrain.active())
        {
            desertSpike = DesertSpike::sampleColumn(worldX, worldZ);
            col.desertSpike = desertSpike.hasSpikes();
            col.desertSpikeSpanCount = desertSpike.spikeSpanCount;
            for (int i = 0; i < desertSpike.spikeSpanCount; ++i)
                col.desertSpikeSpans[i] = desertSpike.spikeSpans[i];
        }
    }
    col.desertTerrain = desertTerrain;

    ContinentLakeColumnSample lake{};
    if (rawContTop > 0 && volcanic.mask <= 0.0f && frost.mask <= 0.0f &&
        !col.hasPillar && !desertTerrain.active() && desertSpike.mask <= 0.0f)
    {
        lake = ContinentLakes::sampleColumn(worldX, worldZ, &terrain, rawContTop, true);
        col.lake = lake;
    }

    col.contTop = (rawContTop > 0)
        ? (volcanic.mask > 0.0f
            ? VolcanicMountain::applyTerrainHeight(rawContTop, volcanic)
            : (frost.mask > 0.0f
                ? FrostMountain::applyTerrainHeight(rawContTop, frost)
                : (desertSpike.mask > 0.0f
                    ? DesertSpike::applyTerrainHeight(rawContTop, desertSpike)
                    : (desertTerrain.active()
                        ? DesertTerrain::applyTerrainHeight(rawContTop, desertTerrain)
                        : rawContTop))))
        : 0;
    if (lake.active)
        col.contTop = lake.highestSolidTop();
    if (col.contTop > 0 && !volcanic.hollow)
    {
        // Reuse rawContTop instead of letting sampleBodyBottomAt() resample the
        // surface height a second time. The body slab stays anchored at the
        // raw continent height; volcanic height only adds rock above it.
        col.contBot = std::max(ContinentTerrain::minBodyBottomY(col.floorH),
                               ContinentTerrain::estimateBodyBottom(rawContTop, col.pDepth,
                                                                    worldX, worldZ));
        if (desertTerrain.active() && desertTerrain.groundTop - 2 < col.contBot)
            col.contBot = std::max(col.floorH + 1, desertTerrain.groundTop - 2);
        if (col.contTop >= col.contBot)
        {
            if (lake.active)
            {
                col.contSurface = ContinentLakes::sampleTopBlock(worldX, worldZ, lake);
            }
            else if (volcanic.mask > 0.0f)
                col.contSurface = VolcanicMountain::sampleBodyBlock(
                    worldX, worldZ, col.contTop, volcanic.mask);
            else if (frost.mask > 0.0f)
                col.contSurface = FrostMountain::sampleSurfaceBlock(
                    worldX, worldZ, col.contTop,
                    frost.mask, frost.cirqueMask, frost.lakeMask, frost.canyonMask,
                    frost.boulderMask, frost.crackMask);
            else if (desertSpike.mask > 0.0f)
                col.contSurface = DesertSpike::sampleBodyBlock(
                    worldX, worldZ, col.contTop, col.contTop,
                    desertSpike.mask, desertSpike.rockMask,
                    desertSpike.transition);
            else if (desertTerrain.active())
                col.contSurface = DesertTerrain::sampleGroundBlock(
                    worldX, worldZ, desertTerrain.groundTop, desertTerrain);
            else
                col.contSurface = familyTop(col.contTop);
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
    if (y < baseFloorY)
        return true;
    if (y == baseFloorY)
    {
        // A hell lava fissure surface occupies the floor top as a liquid;
        // otherwise the floor block itself is solid.
        if (HellTerrain::sampleLiquidAt(worldX, worldZ, y) != LiquidType::None)
            return false;
        return true;
    }

    const VolcanicColumnSample volcanic = VolcanicMountain::sampleColumn(worldX, worldZ);
    if (volcanic.hasSpikeAt(y))
        return true;
    const FrostColumnSample frost = FrostMountain::sampleColumn(worldX, worldZ);
    if (frost.hasSpikeAt(y))
        return true;
    if (volcanic.hasStomach)
    {
        if (y < volcanic.stomachFloorY)
            return true;
        if (y == volcanic.stomachFloorY)
            return VolcanicMountain::sampleStomachFloorLiquid(worldX, worldZ) ==
                   LiquidType::None;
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
    else if (frost.mask > 0.0f)
    {
        const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
        if (rawTop > 0)
        {
            const int frostTop = FrostMountain::applyTerrainHeight(rawTop, frost);
            if (y > frostTop)
                return false;
            if (y > rawTop)
                return true;
        }
    }
    else
    {
        const DesertTerrainColumnSample desert = DesertTerrain::sampleColumn(worldX, worldZ);
        if (desert.active())
        {
            if (y > desert.highestSolidTop())
                return false;
            const int rawTop = ContinentTerrain::sampleHeightAt(worldX, worldZ, terrain);
            if (rawTop > 0)
            {
                const float raw = (terrain.plateau - Setting::plateauThreshold) /
                                  (1.0f - Setting::plateauThreshold);
                const float pRaw = std::clamp(raw, 0.0f, 1.0f);
                const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
                int bodyBottom = std::max(
                    ContinentTerrain::minBodyBottomY(baseFloorY),
                    ContinentTerrain::estimateBodyBottom(rawTop, pDepth, worldX, worldZ));
                if (desert.groundTop - 2 < bodyBottom)
                    bodyBottom = std::max(baseFloorY + 1, desert.groundTop - 2);
                if (y >= bodyBottom)
                    return DesertTerrain::sampleBlockAt(worldX, worldZ, y, desert) != BlockType::Air;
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
            else
            {
                const ContinentLakeColumnSample lake = ContinentLakes::sampleColumn(
                    worldX, worldZ, &terrain, -1);
                if (lake.active)
                {
                    if (y > lake.highestSolidTop())
                        return false;
                    const float raw = (terrain.plateau - Setting::plateauThreshold) /
                                      (1.0f - Setting::plateauThreshold);
                    const float pRaw = std::clamp(raw, 0.0f, 1.0f);
                    const float pDepth = pRaw * pRaw * (3.0f - 2.0f * pRaw);
                    int bodyBottom = std::max(
                        ContinentTerrain::minBodyBottomY(baseFloorY),
                        ContinentTerrain::estimateBodyBottom(
                            lake.rawHeight, pDepth, worldX, worldZ));
                    if (lake.groundTop - 2 < bodyBottom)
                        bodyBottom = std::max(baseFloorY + 1, lake.groundTop - 2);
                    if (y >= bodyBottom)
                        return ContinentLakes::sampleBlockAt(worldX, worldZ, y, lake) !=
                               BlockType::Air;
                }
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
                                    col.desertSpike.mask, col.desertSpike.rockMask,
                                    col.desertSpike.transition);
                            }
                        }
                    }
                }
                else if (col.frost.mask > 0.0f)
                {
                    // Raise the frost column with the union-of-mountains height
                    // field, then dress the whole column with the layered
                    // snow/ice/rock gradient (rough dithered banding).
                    const int rawTop = chunk.heightMap[x][z];
                    if (rawTop > baseFloorY)
                    {
                        const int frostTop = FrostMountain::applyTerrainHeight(
                            rawTop, col.frost);
                        if (frostTop > rawTop)
                        {
                            for (int y = rawTop + 1; y <= frostTop; ++y)
                                chunk.blocks[x][y][z] = BlockType::Stone;
                            chunk.heightMap[x][z] = frostTop;
                        }

                        const int topY = std::min(Chunk::HEIGHT - 1, chunk.heightMap[x][z]);
                        for (int y = baseFloorY + 1; y <= topY; ++y)
                        {
                            if (chunk.blocks[x][y][z] == BlockType::Stone)
                            {
                                chunk.blocks[x][y][z] = FrostMountain::sampleBodyBlock(
                                    worldX, worldZ, y, topY,
                                    col.frost.mask, col.frost.cirqueMask,
                                    col.frost.canyonMask);
                            }
                        }

                        // Surface block + 3-block veneer (frozen lake / snow cap /
                        // frost-stone under rock tops), matching the normal pass.
                        chunk.blocks[x][topY][z] = FrostMountain::sampleSurfaceBlock(
                            worldX, worldZ, topY,
                            col.frost.mask, col.frost.cirqueMask, col.frost.lakeMask,
                            col.frost.canyonMask, col.frost.boulderMask,
                            col.frost.crackMask);
                        const int veneerLo = std::max(baseFloorY + 1, topY - 3);
                        for (int y = topY - 1; y >= veneerLo; --y)
                        {
                            chunk.blocks[x][y][z] = FrostMountain::sampleVeneerBlock(
                                worldX, worldZ, y, topY,
                                col.frost.mask, col.frost.cirqueMask, col.frost.lakeMask,
                                col.frost.canyonMask, col.frost.boulderMask,
                                col.frost.crackMask);
                        }
                    }
                }
                else if (col.desertTerrain.active())
                {
                    const int rawTop = chunk.heightMap[x][z];
                    if (rawTop > baseFloorY)
                    {
                        const DesertTerrainColumnSample &desert = col.desertTerrain;
                        int bodyBottom = std::max(
                            ContinentTerrain::minBodyBottomY(baseFloorY),
                            ContinentTerrain::estimateBodyBottom(rawTop, col.pDepth, worldX, worldZ));
                        if (desert.groundTop - 2 < bodyBottom)
                            bodyBottom = std::max(baseFloorY + 1, desert.groundTop - 2);
                        const int newTop = std::clamp(desert.highestSolidTop(), 1, Chunk::HEIGHT - 2);
                        const int topLimit = std::min(Chunk::HEIGHT - 1,
                                                      std::max(rawTop, newTop));
                        for (int y = bodyBottom; y <= topLimit; ++y)
                        {
                            if (y <= desert.groundTop)
                            {
                                chunk.blocks[x][y][z] = DesertTerrain::sampleGroundBlock(
                                    worldX, worldZ, y, desert);
                            }
                            else if (desert.waterTop > desert.groundTop &&
                                     y <= desert.waterTop)
                            {
                                // Oasis water lives in liquid storage.
                                chunk.blocks[x][y][z] = BlockType::Air;
                                chunk.setLiquidSource(x, y, z, LiquidType::Water);
                            }
                            else if (desert.bridgeSpanAt(y))
                            {
                                chunk.blocks[x][y][z] = DesertTerrain::sampleBridgeBlock(
                                    worldX, worldZ, y, desert);
                            }
                            else
                            {
                                chunk.blocks[x][y][z] = BlockType::Air;
                            }
                        }
                        chunk.heightMap[x][z] = newTop;
                    }
                }
                else if (col.lake.active)
                {
                    const int rawTop = chunk.heightMap[x][z];
                    if (rawTop > baseFloorY)
                    {
                        const ContinentLakeColumnSample &lake = col.lake;
                        const int groundTop = std::clamp(lake.groundTop, 1, Chunk::HEIGHT - 2);
                        const int waterTop = std::clamp(lake.waterTop, -1, Chunk::HEIGHT - 2);
                        const int newTop = std::clamp(lake.highestSolidTop(), 1, Chunk::HEIGHT - 2);

                        int bodyBottom = std::max(
                            ContinentTerrain::minBodyBottomY(baseFloorY),
                            ContinentTerrain::estimateBodyBottom(rawTop, col.pDepth, worldX, worldZ));
                        if (groundTop - 2 < bodyBottom)
                            bodyBottom = std::max(baseFloorY + 1, groundTop - 2);

                        // Clear the original raw column above the carved bed and
                        // refill up to the flat lake water surface.
                        const int clearTop = std::clamp(std::max({rawTop, newTop, groundTop}), 1,
                                                        Chunk::HEIGHT - 2);
                        for (int y = groundTop + 1; y <= clearTop; ++y)
                        {
                            chunk.blocks[x][y][z] = BlockType::Air;
                            if (waterTop > groundTop && y <= waterTop)
                                chunk.setLiquidSource(x, y, z, LiquidType::Water);
                        }

                        // Carved ground: bed / veneer / body matching sampleBlockAt.
                        const int bodyGradientBottom = std::max(1, groundTop - 4 - 72);
                        for (int y = bodyBottom; y <= groundTop; ++y)
                        {
                            BlockType bt;
                            if (y == groundTop)
                                bt = ContinentLakes::sampleTopBlock(worldX, worldZ, lake);
                            else if (y >= groundTop - 3)
                                bt = ContinentLakes::sampleSubBlock(worldX, worldZ, y, lake);
                            else if (y >= bodyGradientBottom)
                                bt = (col.family == BiomeFamily::Mountain)
                                         ? RockPalette::mountainBodyBlock(
                                               worldX, worldZ, y, groundTop, col.rockPatch)
                                         : RockPalette::plainsBodyBlock(
                                               worldX, worldZ, y, groundTop, col.rockPatch);
                            else
                                bt = BlockType::Stone;
                            chunk.blocks[x][y][z] = bt;
                        }
                        chunk.heightMap[x][z] = newTop;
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
                if (spikeTop >= spikeBottom && spikeTop > chunk.heightMap[x][z])
                    chunk.heightMap[x][z] = spikeTop;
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
                if (VolcanicMountain::sampleStomachFloorLiquid(worldX, worldZ) != LiquidType::None)
                {
                    // Lava fills the stomach floor from liquid storage.
                    chunk.blocks[x][sFloor][z] = BlockType::Air;
                    chunk.setLiquidSource(x, sFloor, z, LiquidType::Lava);
                }
                else
                {
                    chunk.blocks[x][sFloor][z] = VolcanicMountain::sampleStomachFloorBlock(
                        worldX, worldZ);
                }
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
                if (spikeTop >= spikeBottom && spikeTop > chunk.heightMap[x][z])
                    chunk.heightMap[x][z] = spikeTop;
            }

            // Frost Mountain ice spikes (cirque cluster, seracs, hanging
            // icicles and foreground framing spires).
            for (int i = 0; i < col.frost.spikeSpanCount; ++i)
            {
                const FrostSpikeSpan &span = col.frost.spikeSpans[i];
                const int spikeBottom = std::max(baseFloorY + 1, span.bottomY);
                const int spikeTop = std::min(Chunk::HEIGHT - 1, span.topY);
                for (int y = spikeBottom; y <= spikeTop; ++y)
                {
                    chunk.blocks[x][y][z] = FrostMountain::sampleSpikeBlock(
                        worldX, worldZ, y, span);
                }
                if (spikeTop >= spikeBottom && spikeTop > chunk.heightMap[x][z])
                    chunk.heightMap[x][z] = spikeTop;
            }

        }
    }

    // Solid terrain wins over a liquid in the same cell (e.g. a continent
    // stem block written on top of a generated hell lava cell).
    chunk.sanitizeLiquids();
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
            // Frost Mountain columns are likewise fully materialized by the
            // base pass (layered snow/ice body, frozen lake and ice spikes).
            if (col.frost.mask > 0.0f || col.frost.hasSpikes())
                continue;
            if (col.desertSpike.mask > 0.0f || col.desertSpike.hasSpikes())
                continue;

            // Desert Canyon / Oasis / Mesa / Badlands materials are written by
            // the base pass, so skip the normal biome surface over them.
            if (col.desertTerrain.active())
                continue;

            // Inland lake beds and water are fully materialized by the base pass.
            if (col.lake.active)
                continue;

            // Blend sudah di-cache di buildColumnCache — tidak perlu hitung ulang
            const BiomeBlend &blend = col.biomeBlend;

            int layerDepth = 0;
            int topSurfaceY = -1;
            int bodyTopY = -1;

            for (int y = Chunk::HEIGHT - 1; y >= 0; --y)
            {
                BlockType bt = chunk.blocks[x][y][z];
                if (bt == BlockType::Air)
                    continue;

                bool airAbove = (y + 1 >= Chunk::HEIGHT) ||
                                (chunk.blocks[x][y + 1][z] == BlockType::Air);
                if (y + 1 < Chunk::HEIGHT &&
                    chunk.getLiquid(x, y + 1, z) != LiquidType::None)
                    airAbove = false;

               
                // Tier 1 — Hell Canyon / Underworld surface
                if (bt == BlockType::Basalt || bt == BlockType::Obsidian || bt == BlockType::Ash ||
                    bt == BlockType::Cinder ||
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
                        topSurfaceY = y;
                        chunk.blocks[x][y][z] =
                            (col.family == BiomeFamily::Mountain)
                                ? RockPalette::mountainTopBlock(worldX, worldZ, y, y, col.rockPatch)
                                : ((col.family == BiomeFamily::Plains)
                                       ? RockPalette::plainsExposedTopBlock(worldX, worldZ)
                                       : BiomeManager::blendedTopBlock(blend, worldX, worldZ));
                        layerDepth = 3;
                    }
                    else if (layerDepth > 0)
                    {
                        const int veneerTopY = (topSurfaceY > 0) ? topSurfaceY : y + 1;
                        chunk.blocks[x][y][z] =
                            (col.family == BiomeFamily::Mountain)
                                ? RockPalette::mountainMiddleBlock(worldX, worldZ, y, veneerTopY, col.rockPatch)
                                : ((col.family == BiomeFamily::Plains)
                                       ? RockPalette::plainsMiddleBlock(worldX, worldZ, y)
                                       : BiomeManager::blendedMiddleBlock(blend, worldX, worldZ));
                        if (--layerDepth == 0)
                            bodyTopY = y - 1;
                    }
                }
            }

            // Body pass — gradasi batuan kasar di bawah lapisan permukaan.
            // Band Y + dither per blok membuat perpindahan material terbaca
            // sebagai gradasi berlapis yang kasar, bukan garis rata sempurna.
            if (topSurfaceY > 0 && bodyTopY < 0)
                bodyTopY = topSurfaceY - 4;
            if (bodyTopY > 0)
            {
                const int colTop = (topSurfaceY > 0) ? topSurfaceY : bodyTopY + 4;
                const int bodyBottom = std::max(1, bodyTopY - 72);
                for (int y = std::min(bodyTopY, Chunk::HEIGHT - 1); y >= bodyBottom; --y)
                {
                    if (chunk.blocks[x][y][z] != BlockType::Stone)
                        continue;
                    chunk.blocks[x][y][z] =
                        (col.family == BiomeFamily::Mountain)
                            ? RockPalette::mountainBodyBlock(worldX, worldZ, y, colTop, col.rockPatch)
                            : ((col.family == BiomeFamily::Desert)
                                   ? RockPalette::desertBodyBlock(worldX, worldZ, y, colTop, col.rockPatch)
                                   : RockPalette::plainsBodyBlock(worldX, worldZ, y, colTop, col.rockPatch));
                }
            }
        }
    }
}

void TerrainGenerator::generateCaves(Chunk &chunk, const ColumnGrid &cache)
{
    // Batuan palet baru tetap bisa dihuni gua — perlakukan seperti Stone.
    auto isCarvableRock = [](BlockType t) -> bool
    {
        switch (t)
        {
        case BlockType::Stone:
        case BlockType::Granite:
        case BlockType::MossyStone:
        case BlockType::Clay:
        case BlockType::Schist:
        case BlockType::Gneiss:
        case BlockType::SummitMarble:
        case BlockType::BandedSandstone:
        case BlockType::Siltstone:
        case BlockType::Gypsum:
        case BlockType::Laterite:
        case BlockType::Travertine:
        case BlockType::OasisMarble:
        case BlockType::Snow:
        case BlockType::Ice:
        case BlockType::FrostStone:
        case BlockType::Scoria:
        case BlockType::SulfurStone:
        case BlockType::SmolderRock:
            return true;
        default:
            return false;
        }
    };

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
            if (col.frost.mask > 0.0f || col.frost.hasSpikes())
                continue;
            if (col.desertSpike.mask > 0.0f || col.desertSpike.hasSpikes())
                continue;
            if (col.desertTerrain.active())
                continue;
            if (col.lake.active)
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
                    (y > 0 && isCarvableRock(chunk.blocks[x][y - 1][z])) ||
                    (y < Chunk::HEIGHT - 1 &&
                     isCarvableRock(chunk.blocks[x][y + 1][z]));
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
