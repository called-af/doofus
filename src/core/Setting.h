// Setting.h
// Global engine settings

#ifndef DOOFUS_SETTING_H
#define DOOFUS_SETTING_H

#pragma once
#include <string>

class Setting
{
public:
  // WINDOW

  static inline int windowWidth = 1280;
  static inline int windowHeight = 720;

  static inline bool fullscreen = false;
  static inline bool vsync = false;

  // FONT

  static inline std::string fontPath =
      "assets/fonts/JetBrains_Mono,Space_Grotesk/JetBrains_Mono/static/"
      "JetBrainsMono-Regular.ttf";

  static inline int fontSize = 20;

  // CAMERA

  static inline float fov = 90.0f;

  // Small near plane so close objects are not clipped
  static inline float nearPlane = 0.1f;
  // Far plane aligned with active LOD distance
  static inline float farPlane = 2000.0f;

  static inline float mouseSensitivity = 0.1f;

  static inline float cameraEyeHeight = 1.7f;

  static inline float defaultYaw = -90.0f;
  static inline float defaultPitch = 0.0f;

  static inline float spawnX = 0.0f;
  static inline float spawnY = 80.0f;
  static inline float spawnZ = 0.0f;

  // WORLD

  // Full-detail chunk render distance.
  static inline int renderDistance = 12;

  // LOD SYSTEM (Level 1 to 5)

  // Maximum active LOD level:
  //   0 = Disabled (only regular chunks)
  //   1 = LOD 1 only (~256m)
  //   2 = LOD 1 & 2 (voxel blocky, ~352m)
  //   3 = LOD 1, 2 & 3 (analytical multi-span, ~512m, recommended default)
  //   4 = Up to LOD 4 (~768m)
  //   5 = Up to LOD 5 (~1088m)
  static inline int maxLODLevel = 3;

  // Ring distance offsets in chunks (relative to renderDistance).
  // Kept moderate and close for high FPS, fast loading, and immediate visual clarity.
  static inline int lod1Distance = 4;   // LOD 1: rd + 4  chunks (~256 blocks)
  static inline int lod2Distance = 10;  // LOD 2: rd + 10 chunks (~352 blocks)
  static inline int lod3Distance = 20;  // LOD 3: rd + 20 chunks (~512 blocks)
  static inline int lod4Distance = 36;  // LOD 4: rd + 36 chunks (~768 blocks)
  static inline int lod5Distance = 56;  // LOD 5: rd + 56 chunks (~1088 blocks)

  static inline int getLODMaxChunkDistance(int level)
  {
      switch (level)
      {
      case 1: return renderDistance + lod1Distance;
      case 2: return renderDistance + lod2Distance;
      case 3: return renderDistance + lod3Distance;
      case 4: return renderDistance + lod4Distance;
      case 5: return renderDistance + lod5Distance;
      default: return renderDistance;
      }
  }

  static inline int getLODMinChunkDistance(int level)
  {
      switch (level)
      {
      case 1: return renderDistance;
      case 2: return renderDistance + lod1Distance;
      case 3: return renderDistance + lod2Distance;
      case 4: return renderDistance + lod3Distance;
      case 5: return renderDistance + lod4Distance;
      default: return renderDistance;
      }
  }

  //  Worker threads
  //
  //  Thread count is capped to avoid overloading the CPU while the game runs.
  //  Optimal value: (physical CPU count - 1), minimum 2.
  //  This value is read by ChunkWorker during initialisation.
  // 0 = auto (up to four workers, leaving CPU time for render/main thread).
  static inline int maxWorkerThreads = 0;

  // Maximum chunk meshes dispatched per frame (prevents hitching)
  static inline int maxMeshDispatchPerFrame = 6;

  // CLOUDS

  static inline bool enableClouds = true;
  static inline float cloudCoverage = 0.55f;  // 0 = clear, 1 = overcast
  // Smooth cloud deck is a single flat sheet, so only the base height matters.
  // Detail octaves and the horizon fade scale with Setting::renderDistance.
  static inline float cloudHeight = 420.0f;   // world Y of the cloud sheet
  static inline float cloudSpeed = 1.0f;      // wind animation multiplier

  // LIGHTWEIGHT REAL-TIME SHADOWS
  // One small directional shadow map around the player. Nearby chunks and the
  // player cast real shadows onto terrain, blocks, and the player; distant LOD
  // rings are not rendered into the map.
  static inline bool  enableShadows         = true;
  static inline int   shadowMapResolution   = 1024;
  static inline float shadowRadius          = 80.0f;  // half-size in world blocks
  static inline float shadowDepthExtent     = 384.0f; // light-space depth range
  static inline float shadowStrength        = 0.68f;

  // WORLD HEIGHT

  static constexpr int worldHeight = 640;

  // SEED

  static inline int seed = 1234;

  static inline float daySpeed = 4.0f;

  // BIOME

  static inline float biomeScale = 0.00167f;  // 0.005 / 3 → 3× wider biomes
  static inline float plainsChance = 0.5f;

  // TERRAIN

  static inline int baseTerrainHeight = 12;
  static inline float terrainScale = 0.008f;
  static inline int terrainAmplitude = 90;

  // MOUNTAIN

  static inline float mountainScale = 0.0002f;
  static inline int mountainHeight = 130;

  // CONTINENT LAKES (water-filled hollows on Plains and Mountain)
  static constexpr float continentLakeCellSize      = 220.0f;
  static constexpr float continentLakeSpawnChance   = 0.86f;
  static constexpr int   continentLakeMinRadius     = 28;
  static constexpr int   continentLakeMaxRadius     = 74;
  static constexpr int   continentLakeMinDepth      = 3;
  static constexpr int   continentLakeMaxDepth      = 18;
  static constexpr int   continentLakeMaxCarve      = 36;
  static constexpr int   continentLakeMinHeight     = 48;
  static constexpr int   continentLakeReliefMargin  = 4; // rim min >= center - margin
  static constexpr int   continentLakeAvgRelief     = 1; // rim avg >= center + relief
  static constexpr int   continentLakeSiteAttempts  = 16;

  // MEGA INLAND SEA-LAKES (huge sea-like lakes filling very large Plains/Mountain hollows)
  static constexpr float continentSeaLakeCellSize   = 680.0f;
  static constexpr float continentSeaLakeSpawnChance = 0.78f;
  static constexpr int   continentSeaLakeMinRadius  = 115;
  static constexpr int   continentSeaLakeMaxRadius  = 215;
  static constexpr int   continentSeaLakeMinDepth   = 14;
  static constexpr int   continentSeaLakeMaxDepth   = 32;
  static constexpr int   continentSeaLakeMaxCarve   = 56;
  static constexpr int   continentSeaLakeMinRelief  = 8; // rim avg - center must be a big hollow
  static constexpr int   continentSeaLakeAttempts   = 18;

  // VOLCANIC MOUNTAIN (hell-rock biome on tall continent peaks)
  // One roll per macro cell; only cells containing a tall peak qualify.
  // Slightly rarer and spaced farther apart than before.
  static constexpr float volcanicMountainCellSize          = 1100.0f;
  static constexpr float volcanicMountainSpawnChance       = 0.38f;
  static constexpr float volcanicMountainMinHeight         = 285.0f;
  static constexpr float volcanicMountainMinRadius         = 260.0f;
  static constexpr float volcanicMountainMaxRadius         = 360.0f;
  static constexpr float volcanicMountainWarpStrength      = 36.0f;
  static constexpr float volcanicMountainCoreFraction      = 0.60f;
  // Union of several mountains: one dominant central peak plus satellite
  // peaks merged by max into a single multi-summit volcanic massif.
  static constexpr int   volcanicMountainPeakCount                = 7;
  static constexpr float volcanicMountainCentralPeakHeight        = 165.0f;
  static constexpr float volcanicMountainCentralPeakRadiusFactor  = 0.54f;
  static constexpr float volcanicMountainSatelliteMinHeight       = 70.0f;
  static constexpr float volcanicMountainSatelliteMaxHeight       = 125.0f;
  static constexpr float volcanicMountainSatelliteMinRadiusFactor = 0.28f;
  static constexpr float volcanicMountainSatelliteMaxRadiusFactor = 0.42f;
  static constexpr float volcanicMountainSatelliteMinOffsetFactor = 0.22f;
  static constexpr float volcanicMountainSatelliteMaxOffsetFactor = 0.52f;

  // Randomized surrounding hills around the volcanic massif.
  static constexpr int   volcanicMountainMinHills           = 6;
  static constexpr int   volcanicMountainMaxHills           = 14;
  static constexpr float volcanicMountainHillMinHeight      = 28.0f;
  static constexpr float volcanicMountainHillMaxHeight      = 72.0f;
  static constexpr float volcanicMountainHillMinRadiusFactor = 0.16f;
  static constexpr float volcanicMountainHillMaxRadiusFactor = 0.30f;
  static constexpr float volcanicMountainHillMinOffsetFactor = 0.48f;
  static constexpr float volcanicMountainHillMaxOffsetFactor = 0.90f;

  // Central through-hole punched down past the continent body.
  static constexpr float volcanicMountainMinHoleRadius     = 28.0f;
  static constexpr float volcanicMountainMaxHoleRadius     = 45.0f;

  // Subterranean volcanic stomach chamber below the crater mouth.
  static constexpr int   volcanicStomachFloorY             = 26;
  static constexpr float volcanicStomachMinRadiusFactor    = 2.4f;
  static constexpr float volcanicStomachMaxRadiusFactor    = 3.1f;
  static constexpr float volcanicStomachMinDomeHeight      = 95.0f;
  static constexpr float volcanicStomachMaxDomeHeight      = 135.0f;
  // Scattered hell-rock spikes across the inner/slope volcanic terrain.
  static constexpr int   volcanicMountainSpikeCount        = 24;
  static constexpr float volcanicMountainSpikeMinHeight    = 28.0f;
  static constexpr float volcanicMountainSpikeMaxHeight    = 85.0f;
  static constexpr float volcanicMountainSpikeMinBaseRadius = 6.0f;
  static constexpr float volcanicMountainSpikeMaxBaseRadius = 13.5f;
  static constexpr float volcanicMountainSpikeMinLean      = 0.45f;
  static constexpr float volcanicMountainSpikeMaxLean      = 1.05f;
  static constexpr float volcanicMountainSpikeHeightBias   = 1.25f;

  // Additional spikes inside the crater mouth, rooted along the inner shaft
  // wall at varying depths and pointing inward/up toward the mouth centre.
  static constexpr int   volcanicMountainMouthSpikeCount        = 18;
  static constexpr float volcanicMountainMouthSpikeMinHeight   = 18.0f;
  static constexpr float volcanicMountainMouthSpikeMaxHeight   = 48.0f;
  static constexpr float volcanicMountainMouthSpikeMinBaseRadius = 3.5f;
  static constexpr float volcanicMountainMouthSpikeMaxBaseRadius = 7.5f;
  static constexpr float volcanicMountainMouthSpikeMinLean     = 0.40f;
  static constexpr float volcanicMountainMouthSpikeMaxLean     = 0.90f;
  static constexpr float volcanicMountainMouthSpikeMaxDepth    = 75.0f;

  // Scattered large spikes across the outer volcanic slopes & hills.
  static constexpr int   volcanicMountainPerimeterSpikeCount        = 36;
  static constexpr float volcanicMountainPerimeterSpikeMinHeight   = 35.0f;
  static constexpr float volcanicMountainPerimeterSpikeMaxHeight   = 105.0f;
  static constexpr float volcanicMountainPerimeterSpikeMinBaseRadius = 7.0f;
  static constexpr float volcanicMountainPerimeterSpikeMaxBaseRadius = 15.0f;
  static constexpr float volcanicMountainPerimeterSpikeMinLean     = 0.50f;
  static constexpr float volcanicMountainPerimeterSpikeMaxLean     = 1.15f;

  // FROST MOUNTAIN (snow/ice massif on the tallest continent peaks)
  // Rarer and taller than the volcanic mountain, and its macro cells keep a
  // large minimum separation from any spawned volcanic mountain so the two
  // variants never share a horizon.
  static constexpr float frostMountainCellSize            = 1200.0f;  // larger cells → rarer spawn
  static constexpr float frostMountainCellPhase           = 40.0f;   // grid offset vs volcanic cells
  static constexpr float frostMountainSpawnChance         = 0.35f;   // rarer: was 0.60
  static constexpr float frostMountainMinVolcanicSeparation = 1700.0f; // farther: was 1200
  static constexpr float frostMountainMinHeight           = 290.0f;  // higher than volcanic (285)
  static constexpr float frostMountainMinRadius           = 280.0f;  // similar to volcanic range
  static constexpr float frostMountainMaxRadius           = 380.0f;
  static constexpr float frostMountainWarpStrength        = 36.0f;
  static constexpr float frostMountainCoreFraction        = 0.55f;
  static constexpr float frostMountainBlendWidth         = 0.45f;
  // Broad, gently-sloping massif with a jagged multi-peak spine (inspired by
  // alpine / Dragonspine silhouettes). The old smoothstep clipped almost the
  // whole cone into a flat mesa; now the full radius tapers smoothly from a
  // small walkable summit down to a long rounded foot.
  static constexpr float frostMountainCentralPeakHeight        = 185.0f;  // taller than volcanic (165)
  static constexpr float frostMountainCentralPeakRadiusFactor  = 0.90f;   // wide, gentle main cone
  static constexpr float frostMountainSummitFlatFraction       = 0.05f;   // small walkable summit cap
  static constexpr float frostMountainSummitExponent           = 1.45f;   // steep upper faces, gentle foot
  static constexpr float frostMountainMouthRadiusFactor        = 0.08f;
  static constexpr float frostMountainMouthDepth               = 6.0f;
  // Broad pedestal dome under the summit chain: keeps the lower flanks long
  // and soft so the mountain blends into surrounding Mountain/Plains.
  static constexpr float frostMountainBaseDomeHeight           = 72.0f;
  static constexpr float frostMountainBaseDomeRadiusFactor     = 1.04f;
  // Jagged spine shoulders: lower peaks stepping down along a slightly curved
  // ridge on both sides of the main summit.
  static constexpr int   frostMountainSpinePeaksPerSide        = 2;
  static constexpr float frostMountainSpineMinHeightFactor     = 0.56f;
  static constexpr float frostMountainSpineMaxHeightFactor     = 0.82f;
  static constexpr float frostMountainSpineMinRadiusFactor     = 0.34f;
  static constexpr float frostMountainSpineMaxRadiusFactor     = 0.48f;
  static constexpr float frostMountainSpineMinOffsetFactor     = 0.20f;
  static constexpr float frostMountainSpineMaxOffsetFactor     = 0.42f;
  static constexpr float frostMountainSpineCurveFactor         = 0.10f;
  // No satellite summits — single peak only.
  static constexpr int   frostMountainSatelliteMinCount   = 0;
  static constexpr int   frostMountainSatelliteMaxCount   = 0;
  static constexpr float frostMountainSatelliteMinHeight  = 0.0f;
  static constexpr float frostMountainSatelliteMaxHeight  = 0.0f;
  static constexpr float frostMountainSatelliteMinRadiusFactor = 0.30f;
  static constexpr float frostMountainSatelliteMaxRadiusFactor = 0.46f;
  static constexpr float frostMountainSatelliteMinOffsetFactor = 0.30f;
  static constexpr float frostMountainSatelliteMaxOffsetFactor = 0.55f;
  // No shoulder bumps — flanks stay clean for the star silhouette.
  static constexpr float frostMountainShoulderMinHeight       = 0.0f;
  static constexpr float frostMountainShoulderMaxHeight       = 0.0f;
  static constexpr float frostMountainShoulderMinRadiusFactor = 0.68f;
  static constexpr float frostMountainShoulderMaxRadiusFactor = 0.90f;
  static constexpr float frostMountainShoulderMinOffsetFactor = 0.48f;
  static constexpr float frostMountainShoulderMaxOffsetFactor = 0.66f;
  // Small talus hills only around the outer foot.
  static constexpr int   frostMountainMinHills             = 5;
  static constexpr int   frostMountainMaxHills             = 10;
  static constexpr float frostMountainHillMinHeight       = 18.0f;
  static constexpr float frostMountainHillMaxHeight       = 50.0f;
  static constexpr float frostMountainHillMinRadiusFactor = 0.20f;
  static constexpr float frostMountainHillMaxRadiusFactor = 0.38f;
  static constexpr float frostMountainHillMinOffsetFactor = 0.60f;
  static constexpr float frostMountainHillMaxOffsetFactor = 1.00f;
  // Star arms + canyon valleys:
  //   armCount     — number of arms (star points), equals number of canyons
  //   armStrength  — fraction of base height added along each arm ridge
  //   canyonDepth  — fraction of base height carved into each inter-arm valley
  //   canyonWidth  — angular half-width of each canyon in radians
  //   canyonRadialFade — how far out from center the canyons are deep (0-1)
  static constexpr int   frostMountainArmCount         = 5;
  static constexpr float frostMountainArmStrength      = 0.18f;
  static constexpr float frostMountainCanyonDepth      = 0.34f;
  static constexpr float frostMountainCanyonWidth      = 0.50f;  // radians
  static constexpr float frostMountainCanyonRadialFade = 0.50f;
  // 5 rock ribs = one per arm, separated by spruce-floored canyons.
  static constexpr int   frostMountainRidgeCount    = 5;
  static constexpr float frostMountainRidgeStrength = 0.15f;
  // Cirque bowl carved into one flank: ice-spike cluster sits at its head and
  // a flat frozen lake fills its floor.
  static constexpr float frostMountainCirqueHalfWidth = 0.62f;   // radians
  static constexpr float frostMountainCirqueInnerFrac = 0.34f;
  static constexpr float frostMountainCirqueOuterFrac = 0.80f;
  static constexpr float frostMountainCirqueCarve     = 0.28f;
  static constexpr float frostMountainLakeStart       = 0.48f;  // cirque mask where ice starts
  static constexpr float frostMountainLakeFull         = 0.98f;  // cirque mask where lake is flat
  // Clustered rock outcrops / boulders poking out of the snow slopes, with
  // radial fracture cracks in the surrounding snow.
  static constexpr float frostMountainBoulderClusterCellSize = 80.0f;
  static constexpr float frostMountainBoulderClusterChance   = 0.74f;
  static constexpr int   frostMountainBoulderClusterMinCount = 4;
  static constexpr int   frostMountainBoulderClusterMaxCount = 8;
  static constexpr float frostMountainBoulderClusterSpread   = 24.0f;
  static constexpr float frostMountainBoulderMinRadius   = 4.0f;
  static constexpr float frostMountainBoulderMaxRadius   = 16.0f;
  static constexpr float frostMountainBoulderMinHeight   = 5.5f;
  static constexpr float frostMountainBoulderMaxHeight   = 21.0f;
  static constexpr float frostMountainBoulderHeightToRadius = 1.35f;
  static constexpr float frostMountainBoulderMinOffset   = 35.0f;
  static constexpr float frostMountainBoulderCrackReach  = 1.85f;
  static constexpr float frostMountainBoulderCrackWidth  = 1.15f;
  static constexpr float frostMountainBoulderCrackDepth  = 2.10f;
  // Ice spike cluster at the cirque head: one giant, a few medium, many small.
  static constexpr int   frostMountainGiantSpikeCount       = 1;
  static constexpr float frostMountainGiantSpikeMinHeight  = 62.0f;
  static constexpr float frostMountainGiantSpikeMaxHeight   = 88.0f;
  static constexpr float frostMountainGiantSpikeMinRadius  = 9.0f;
  static constexpr float frostMountainGiantSpikeMaxRadius  = 13.0f;
  static constexpr int   frostMountainMediumSpikeMinCount  = 3;
  static constexpr int   frostMountainMediumSpikeMaxCount  = 5;
  static constexpr float frostMountainMediumSpikeMinHeight = 26.0f;
  static constexpr float frostMountainMediumSpikeMaxHeight = 48.0f;
  static constexpr float frostMountainMediumSpikeMinRadius = 5.0f;
  static constexpr float frostMountainMediumSpikeMaxRadius = 8.0f;
  static constexpr int   frostMountainSmallSpikeMinCount   = 9;
  static constexpr int   frostMountainSmallSpikeMaxCount   = 16;
  static constexpr float frostMountainSmallSpikeMinHeight  = 9.0f;
  static constexpr float frostMountainSmallSpikeMaxHeight   = 20.0f;
  static constexpr float frostMountainSmallSpikeMinRadius  = 2.5f;
  static constexpr float frostMountainSmallSpikeMaxRadius  = 4.5f;
  // Serac rows along the broken glacier slope inside the cirque band.
  static constexpr int   frostMountainSeracMinCount    = 8;
  static constexpr int   frostMountainSeracMaxCount    = 12;
  static constexpr float frostMountainSeracMinHeight   = 14.0f;
  static constexpr float frostMountainSeracMaxHeight   = 30.0f;
  static constexpr float frostMountainSeracMinRadius   = 4.0f;
  static constexpr float frostMountainSeracMaxRadius   = 7.0f;
  // Hanging icicles under the shoulder cliffs (spans taper downward).
  static constexpr int   frostMountainIcicleMinCount   = 8;
  static constexpr int   frostMountainIcicleMaxCount   = 14;
  static constexpr float frostMountainIcicleMinHeight  = 10.0f;
  static constexpr float frostMountainIcicleMaxHeight  = 24.0f;
  static constexpr float frostMountainIcicleMinRadius  = 1.5f;
  static constexpr float frostMountainIcicleMaxRadius  = 3.2f;
  // Foreground talus spikes: moderate count, always guaranteed (min ≥ 4).
  // These sit at 0.80-1.10× outerRadius — right at the foot of the massif.
  static constexpr int   frostMountainForegroundSpikeMinCount  = 4;    // was 5 — but was actually rare
  static constexpr int   frostMountainForegroundSpikeMaxCount  = 8;
  static constexpr float frostMountainForegroundSpikeMinHeight = 10.0f;
  static constexpr float frostMountainForegroundSpikeMaxHeight = 22.0f;
  static constexpr float frostMountainForegroundSpikeMinRadius = 2.5f;
  static constexpr float frostMountainForegroundSpikeMaxRadius = 5.0f;
  // Outer talus spikes: sparse (2-5), scattered at 0.90-1.20× outerRadius so
  // a few lone ice pillars frame the very foot.  Rare enough to feel natural,
  // guaranteed enough to always be present.
  static constexpr int   frostMountainOuterTalusSpikeMinCount  = 2;
  static constexpr int   frostMountainOuterTalusSpikeMaxCount  = 5;
  static constexpr float frostMountainOuterTalusSpikeMinHeight = 7.0f;
  static constexpr float frostMountainOuterTalusSpikeMaxHeight = 16.0f;
  static constexpr float frostMountainOuterTalusSpikeMinRadius = 1.8f;
  static constexpr float frostMountainOuterTalusSpikeMaxRadius = 4.0f;
  static constexpr float frostMountainOuterTalusMinDist        = 0.90f; // × outerRadius
  static constexpr float frostMountainOuterTalusMaxDist        = 1.18f; // × outerRadius
  // Shared spike shaping: lean magnitude and height bias.
  static constexpr float frostMountainSpikeMinLean      = 0.35f;
  static constexpr float frostMountainSpikeMaxLean      = 0.85f;
  static constexpr float frostMountainSpikeHeightBias   = 1.20f;

  // DESERT SPIKE (tall rocky spires spawned only inside very wide Desert)
  static constexpr float desertSpikeCellSize          = 720.0f;
  static constexpr float desertSpikeSpawnChance       = 0.38f;
  static constexpr float desertSpikeMinRadius         = 65.0f;
  static constexpr float desertSpikeMaxRadius         = 105.0f;
  static constexpr float desertSpikeWarpStrength      = 22.0f;
  static constexpr int   desertSpikeMinCount          = 10;
  static constexpr int   desertSpikeMaxCount          = 18;
  static constexpr float desertSpikeMinHeight         = 75.0f;
  static constexpr float desertSpikeMaxHeight         = 175.0f;
  static constexpr float desertSpikeMinBaseRadius     = 12.0f;
  static constexpr float desertSpikeMaxBaseRadius     = 28.0f;
  static constexpr float desertSpikeMinLean           = 0.05f;
  static constexpr float desertSpikeMaxLean           = 0.28f;

  // DESERT SUB-BIOMES (Canyon, Oasis, Badlands)
  // One randomized feature per coarse cell, placed only inside desert climate.
  static constexpr float desertFeatureCellSize        = 720.0f;
  static constexpr float desertFeatureSpawnChance     = 0.58f;
  static constexpr float desertFeatureCanyonShare     = 0.28f;
  static constexpr float desertFeatureOasisShare      = 0.36f;
  static constexpr float desertFeatureMesaShare       = 0.00f;
  // Remaining share = Badlands.

  // Canyon carving + natural arches. Moderate terraced depth with gentle
  // walls and an opening that leads out into nearby lowland.
  static constexpr int   desertCanyonMinHalfLength    = 104;
  static constexpr int   desertCanyonMaxHalfLength    = 148;
  static constexpr int   desertCanyonMinHalfWidth     = 8;
  static constexpr int   desertCanyonMaxHalfWidth     = 14;
  static constexpr int   desertCanyonMinWallWidth     = 36;
  static constexpr int   desertCanyonMaxWallWidth     = 56;
  static constexpr int   desertCanyonMinTransitionWidth = 28;
  static constexpr int   desertCanyonMaxTransitionWidth = 46;
  static constexpr int   desertCanyonMinRimLift       = 4;
  static constexpr int   desertCanyonMaxRimLift       = 10;
  static constexpr int   desertCanyonMinFloorY        = 24;
  static constexpr int   desertCanyonFloorClearance   = 6;
  static constexpr int   desertCanyonMinCliffHeight   = 22;
  static constexpr int   desertCanyonMinDepth         = 42;
  static constexpr int   desertCanyonMaxDepth         = 72;

  // Oasis basins sit on high desert ground at the foot of mountains, with
  // wide elongated Voronoi travertine pools, cascading waterfalls, and rim walls.
  static constexpr float desertOasisMinRadius         = 86.0f;
  static constexpr float desertOasisMaxRadius         = 118.0f;
  static constexpr int   desertOasisMinSurfaceY       = 150;
  static constexpr int   desertOasisMaxSurfaceY       = 330;
  static constexpr float desertOasisMaxPeaks          = 0.82f;
  static constexpr int   desertOasisMinDepth          = 2;
  static constexpr int   desertOasisMaxDepth          = 5;

  // Mesa buttes / Badlands fins. Badlands forms a large mountain massif with
  // tall ridged fins (keeping the banded badlands silhouette), plus an outer
  // material skirt blending into neighboring biomes.
  static constexpr float desertMesaMinRadius          = 92.0f;
  static constexpr float desertMesaMaxRadius          = 138.0f;
  static constexpr float desertMesaTransitionWidth    = 30.0f;
  static constexpr float desertBadlandsMinRadius      = 145.0f;
  static constexpr float desertBadlandsMaxRadius      = 195.0f;
  static constexpr float desertBadlandsTransitionWidth = 40.0f;
  static constexpr float desertBadlandsMinMassifHeight = 55.0f;
  static constexpr float desertBadlandsMaxMassifHeight = 105.0f;
  static constexpr float desertBadlandsMinFinHeight    = 80.0f;
  static constexpr float desertBadlandsMaxFinHeight    = 185.0f;

  // CLIMATE

  // Mega-scale climate: ~3.3x wider biome regions and much farther biome spacing.
  static inline float temperatureScale = 0.00045f;
  static inline float humidityScale = 0.00045f;

  // Domain warp untuk climate sampling — membuat garis batas biome bergelombang alami
  static constexpr float climateWarpScale    = 0.0008f;  // frekuensi warp (lebih kecil = warp lebih lebar)
  static constexpr float climateWarpStrength = 60.0f;    // amplitudo warp dalam blok

  // BIOME RULES

  static inline float mountainThreshold = 0.74f;
  static constexpr float mountainCoreThreshold = 0.0088f;

  // Keep the original desert climate rules. The mega climate scale above makes
  // each desert region huge, while these bounds leave room for other biomes.
  static inline float desertTemperature = 0.55f;
  static inline float desertHumidity = 0.45f;

  // Lebar zona transisi antar biome dalam satuan noise unit
  // Lebih besar = zona blend lebih lebar dan halus
  static constexpr float mountainBlendWidth = 0.10f;
  static constexpr float climateBlendWidth  = 0.055f;
  static constexpr float biomeBlendRadius   = 0.7f;

  // Scale noise untuk dithering blok di zona transisi
  static constexpr float biomeBlendNoiseScale = 0.055f;

  // Di tepi island (pDepth < edgePlainsDepth), weight plains di-boost ke 1
  // pDepth range 0..1 (0=tepi, 1=tengah). Mengikuti batas zona edge terrain.
  static constexpr float edgePlainsDepth = 0.50f;

  // CONTINENTALNESS

  static inline float continentalScale = 0.0018f;
  static inline int continentalHeight = 8;

  // PEAKS & VALLEYS

  static inline float peaksScale = 0.010f;
  static inline int peakHeight = 100;  // lebih tinggi dari 60

  // EROSION

  static inline float erosionScale = 0.003f;
  static inline float erosionStrength = 5.0f;

  // RIVERS

  static inline float riverScale = 0.004f;
  static inline float riverThreshold = 0.015f;
  static inline int riverDepth = 20;

  // CAVES

  static inline float caveScale = 0.0009f;
  static inline float caveThreshold = 0.1f;
  static inline int caveMinY = 5;
  static inline int caveMaxY = 90;

  // PILLARS

  static constexpr float pillarScale = 0.000010f;
  static constexpr float pillarThreshold = 0.00045f;

  //  PLATEAU — primary control for island shape

  static constexpr float plateauScale = 0.00048f;  // lebih kecil = plateau lebih lebar
  // Low threshold so the island is wide from the start
  static constexpr float plateauThreshold = 0.38f;  // lebih rendah = lebih banyak area jadi daratan

  static constexpr int plateauBaseHeight = 85;
  static constexpr int plateauHeight = 70;  // lebih tinggi dari 45

  // Terraces
  static constexpr int terraceCount = 3;
  static constexpr int terraceHeight = 12;

  // Pillars
  static constexpr int pillarMinHeight = 20;

  // Cliffs
  static constexpr float cliffErosionScale = 0.015f;
  static constexpr float cliffErosionStr = 5.0f;

  // Valleys
  static constexpr float valleyDepth = 45.0f;

  // Island
  static constexpr float islandCorePillarThreshold = 0.40f;
  static constexpr float islandEdgeCutoff = 0.02f;  // lebih rendah = tepi pulau lebih lebar
  static constexpr int islandFloorGuard = 22;

  // ISLAND (cellular placement)

  static constexpr float islandCellScale = 0.004f;  // lebih kecil = tiap pulau lebih besar

  static constexpr float islandEdgeRadius = 0.70f;  // lebih besar = daratan lebih lebar sebelum drop-off

  static constexpr float islandMinRadiusScale = 0.5f; 
  static constexpr float islandMaxRadiusScale = 1.8f;  

  static constexpr int islandMinTopHeight = 70;
  static constexpr int islandMaxTopHeight = 130;
  static constexpr int islandMinThickness = 8;
  static constexpr int islandMaxThickness = 40;

  static constexpr float islandMountainScale = 0.02f;
  static constexpr int islandMountainMaxHeight = 60;
  static constexpr float islandMountainCellIdGate = 0.6f;

  static constexpr float islandWarpScale = 0.003f;
  static constexpr float islandWarpStrength = 40.0f;

  static constexpr float pillarMinSpawnStrength = 0.18f;

  // MOUNTAIN MASSIF

  // Low-freq scale untuk base gunung yang lebar (lebih kecil = gunung lebih lebar)
  static constexpr float massifScale = 0.00035f;
  // Ridge scale untuk puncak tajam di atas massif base
  static constexpr float massifRidgeScale = 0.0018f;
  // Threshold: kolom di bawah ini tidak tumbuh jadi gunung
  static constexpr float massifThreshold = 0.18f;
  // Ketinggian maksimal tambahan di atas flat plateau
  static constexpr int massifMaxHeight = 220;
  // Seberapa tajam transisi dari bukit ke gunung (power curve)
  static constexpr float massifSharpness = 2.2f;

  // ISLAND EDGE VARIATION

  // FBM medium-freq untuk undulasi naik-turun di tepi piringan
  static constexpr float edgeUndulationScale = 0.012f;
  // Amplitudo undulasi dalam blok (seberapa jauh naik/turun)
  static constexpr int edgeUndulationAmp = 28;
  // Ridge noise untuk cliff crack / tebing terjal di tepi
  static constexpr float edgeCliffScale = 0.008f;
  // Kedalaman drop cliff maksimal
  static constexpr int edgeCliffDrop = 22;
  // Noise kecil untuk bump/tonjolan acak di tepi
  static constexpr float edgeBumpScale = 0.025f;
  static constexpr int edgeBumpAmp = 14;
  // Crag & fracture: bikin pinggir continent pecah-pecah, nggak mulus.
  // Crag pakai satu tap value-noise murah, fracture reuse bump/undulation.
  static constexpr float edgeCragScale = 0.045f;
  static constexpr int edgeCragAmp = 18;
  static constexpr int edgeFractureAmp = 8;

  // CONTINENT EDGE ROUGHNESS (silhouette / garis pantai)
  // Distorsi hanya di pita dekat plateauThreshold, jadi bagian dalam tetap stabil.
  // Reuse cliffMask + satu value-noise murah -> tidak nambah beban FBM berat.
  static constexpr float continentEdgeRoughRange = 0.14f;
  static constexpr float continentEdgeRoughAmp = 0.050f;
  static constexpr float continentEdgeFineScale = 0.035f;
  static constexpr float continentEdgeFineAmp = 0.025f;

  // EDGE PERFORATION / THINNING
  // Makin keluar (mendekati cutoff) rim makin tipis dan berlubang-lubang.
  // Batas zona edge diperlebar supaya pinggir yang tipis/berlubang menutupi
  // area yang lebih luas sebelum masuk ke dataran dalam.
  static constexpr float continentEdgeZoneDepth = 0.50f;
  static constexpr float islandEdgeHoleDepth = 0.50f;
  static constexpr float islandEdgeHoleCut = 0.18f;

  // STEM OUTER TRIM
  // The hourglass stem keeps its waist and central supporting foot, but its
  // outermost flare is removed so the rough/holey continent rim stays only
  // on the top body instead of hanging down near the hell floor.
  static constexpr float islandStemEdgeDepth = 0.25f;
  // Same waist threshold as before (1 - 0.55 * (1 - islandEdgeCutoff)),
  // keeping the hourglass silhouette intact while trimming the outer skirt.
  static constexpr float islandStemWaistDepth = 0.461f;
  // Low smooth foot fillet around the stem base: widens the footprint into
  // hell without a vertical cut, then ramps into the hourglass foot over
  // islandStemBlendHeight blocks while rock noise fades out toward the floor.
  static constexpr float islandStemBlendBand = 0.07f;
  static constexpr int   islandStemBlendHeight = 12;
  // Vertical material fade above the hell floor: the lowest stem blocks are
  // mostly volcanic hell rock and dither into normal continent stone upward.
  static constexpr int   continentBaseBlendHeight = 26;
  static constexpr float continentBaseBlendStrength = 0.92f;

  // ISLAND RIM / SADDLE FILL

  // Tepi piringan mulai tipis dari pDepth ini ke bawah (power curve makin tajam)
  static constexpr float rimThinPower = 4.2f;   // lebih besar = tepi makin tipis/lancip
  // Ramp dari flat ke bukit: smoothDepth di mana ramp mulai
  static constexpr float hillRampStart = 0.15f;
  // Smoothing amount (blok) dari flat ke bukit
  static constexpr int hillRampHeight = 30;
  // Fill valley antar bukit: angkat floor dari saddle dip
  // 0 = tidak ada fill, 1 = penuh rata dengan puncak
  static constexpr float saddleFillStrength = 0.65f;

  // Variasi ketebalan rim atas per-kolom (noise modulation)
  // Scale rendah = variasi lebar/organik, bukan pixelated
  static constexpr float rimVariationScale = 0.006f;
  // Amplitudo variasi dalam blok — di tepi bisa mencapai nilai ini, di tengah lebih kecil
  static constexpr int rimVariationAmp = 30;
  // Bias negatif supaya rim cenderung menipis keluar, bukan menebal acak
  static constexpr float rimThinBias = 0.32f;

  // 2-TIER VERTICAL REALM ( Normal / Hell)

  // Tier 1 — Hell (Bottom Fiery Underworld & Canyon Realm)
  static constexpr float hellCanyonWidth = 130.0f;
  static constexpr float hellSpineWarpScale1 = 0.0018f;
  static constexpr float hellSpineWarpScale2 = 0.012f;
    static constexpr int hellCanyonFloorY = 8;
  static constexpr int hellCanyonRimY = 45;
  static constexpr float hellLavaThreshold = 0.55f;
  static constexpr float hellSpikeNoiseScale = 0.06f;

  // Crack / Fissure Network Parameters (Interconnected Magma Vein Network)
  static constexpr float hellCrackScale = 0.055f;       // lebih rapat, banyak vein / sungai lava
  static constexpr float hellCrackWarpScale = 0.014f;   // Frequency of domain warping for jagged fracture lines
  static constexpr float hellCrackWarpStrength = 12.5f; // Distortion strength of tectonic cracks
  static constexpr float hellCrackWidth = 0.22f;        // lebih lebar agar vein terasa padat dan berkelok
  static constexpr float hellLavaCrackThreshold = 0.68f; // lebih longgar, banyak jalur lava
  static constexpr float hellCinderThreshold = 0.52f;    // cinder lebih cepat muncul di tepian vein
  static constexpr float hellObsidianThreshold = 0.34f;  // obsidian lebih sering di tepian
  static constexpr float hellAshThreshold = 0.16f;       // ash deposits near veins

  // Hell Floor Base (Global underworld bedrock) 
  static constexpr int   hellFloorBaseY    = 14;
  static constexpr int   hellFloorDepth    = 6;
  static constexpr float hellFloorWarpAmp  = 3.0f;
  static constexpr float hellFloorWarpScale = 0.018f;

  // Base Terrain Small Hills
  static constexpr float baseHillScale1    = 0.007f; 
  static constexpr float baseHillScale2    = 0.018f; 
  static constexpr int   baseHillHeight    = 20;

  // Hell Dataran (Wide flat plains of Obsidian/Basalt/Ash)
  static constexpr float hellPlainScale     = 0.003f;  // lower scale = bigger plains
  static constexpr float hellPlainThreshold = 0.15f;   // lower = more plain coverage (~60% of floor)
  static constexpr int   hellPlainHeight    = 18;
  static constexpr int   hellPlainDepth     = 5;

  // Hell Lava Pool (Large pools placed on grid)
  static constexpr float hellPoolGridSize    = 256.0f;
  static constexpr float hellPoolSpawnChance = 0.50f;
  static constexpr float hellPoolMinRadius   = 20.0f;
  static constexpr float hellPoolMaxRadius   = 48.0f;
  static constexpr int   hellPoolSurfaceY    = 12;
  static constexpr int   hellPoolDepth       = 5;

  // Hell Ravine Void (Elongated jagged ravines instead of round holes)
  static constexpr float hellRavineScale      = 0.007f;  // frequency of ravine ridge noise
  static constexpr float hellRavineScale2     = 0.011f;  // second direction for crossing ravines
  static constexpr float hellRavineThreshold  = 0.80f;   // how sharp/thin the ravine ridge is
  static constexpr float hellRavineWarpScale  = 0.018f;
  static constexpr float hellRavineWarpStr    = 12.0f;   // warp strength → jagged non-straight walls
  static constexpr float hellRavineDensity    = 0.28f;   // fraction of floor that has ravines (lower = rarer)

  // Sparse grass only along the continent-foot <-> hell transition zone.
  // At most 3% grass inside the transition (97% basalt/obsidian/etc).
  static constexpr float hellGrassTransitionHalfWidth = 0.012f; // plateau band around foot
  static constexpr float hellGrassPatchScale     = 0.018f;
  static constexpr float hellGrassPatchThreshold = 0.55f;
  static constexpr float hellGrassMaxCoverage    = 0.03f; // cap 3% grass inside transition

  // Hell Pillar Stone Biome (Zhangjiajie-style tall stone pillars)
  // A coarse cell rolls the spawn chance only where hell is wide/open and
  // no continent covers it. Each spawned cell contains one pillar field.
  static constexpr float hellPillarSpawnChance     = 0.80f;  // 80% of eligible broad-hell cells
  static constexpr float hellPillarCellSize        = 800.0f; // macro cell size in blocks
  static constexpr float hellPillarCenterJitter    = 0.04f;  // fraction of cell size
  static constexpr float hellPillarMinRadius       = 470.0f;
  static constexpr float hellPillarMaxRadius       = 540.0f;
  static constexpr float hellPillarWarpStrength    = 16.0f;
  static constexpr float hellPillarMinProvince     = 0.50f;  // minimum hell province mask
  static constexpr float hellPillarProvinceBlend   = 0.30f;
  static constexpr float hellPillarContinentMargin = 0.025f; // keep cluster clear of continent foot
  static constexpr float hellPillarCenterMinMask   = 0.72f;  // spawned cells need a real core
  static constexpr float hellPillarCoreMask        = 0.03f;  // footprint must stay inside region

  // Pillar layout: one random scatter of at least 10 fat, very tall pillars
  // inside the biome core, with a minimum ~100-block spacing between centers.
  static constexpr int   hellPillarClusterMinCount     = 10;
  static constexpr int   hellPillarClusterMaxCount     = 11;
  static constexpr float hellPillarMinSpacing          = 100.0f; // min center distance in blocks
  static constexpr float hellPillarPlacementRadius     = 300.0f; // random scatter disk radius (blocks)
  static constexpr int   hellPillarPlacementAttempts   = 24;      // whole-layout retries
  static constexpr int   hellPillarPlacementTries      = 900;     // per-pillar candidate tries
  static constexpr float hellPillarCloseChance         = 0.30f;   // chance a new pillar tucks near an existing one
  static constexpr float hellPillarCloseMaxDistance    = 140.0f;  // close-pair distance upper bound (blocks)
  static constexpr float hellPillarFarMinDistance      = 170.0f;  // far pillars stay at least this far from others
  static constexpr float hellPillarTowerMinRadius      = 28.0f; // guaranteed diameter >= 50 blocks
  static constexpr float hellPillarTowerMaxRadius      = 34.0f; // diameter up to ~80 blocks with rough lobes
  static constexpr float hellPillarFootprintRoughness  = 0.22f;
  static constexpr int   hellPillarMinHeight           = 150;
  static constexpr int   hellPillarMaxHeight           = 360;
  static constexpr float hellPillarTopRoughness        = 9.0f;
  // Wall ledges/terraces: each pillar gets 3-4 irregular steps of 4-8 blocks.
  static constexpr float hellPillarLedgeMinLevels      = 3.0f;
  static constexpr float hellPillarLedgeMaxLevels      = 4.0f;
  static constexpr float hellPillarLedgeMinStep        = 4.0f;
  static constexpr float hellPillarLedgeMaxStep        = 8.0f;
  // Recursive Voronoi desiccation cracks: a primary Voronoi partition is
  // recursively refined inside every resulting cell, with thinner cracks of
  // higher order (width ratio 1.0 : 0.8 : 0.6 for orders 1 : 2 : 3).
  static constexpr int   hellPillarCrackIterations          = 3;
  static constexpr float hellPillarCrackPrimaryDensity      = 0.00045f; // primary seeds per block^2
  static constexpr float hellPillarCrackDensityMultiplier   = 4.0f;     // seed density multiplier per order
  static constexpr float hellPillarCrackPrimaryHalfWidth    = 0.90f;    // order-1 crack half-width (blocks)
  static constexpr float hellPillarCrackOrderWidthStep      = 0.20f;    // -20% relative width per order
  static constexpr float hellPillarCrackDomainScale         = 1.22f;    // domain radius / pillar radius
  static constexpr float hellPillarCrackDepth               = 1.0f;     // blocks recessed into the rock
  // Domain warp bends straight Voronoi edges into jagged fracture lines.
  static constexpr float hellPillarCrackWarpAmplitude       = 2.30f;
  static constexpr float hellPillarCrackWarpScale           = 0.032f;
  static constexpr float hellPillarCrackWarpDetailAmplitude = 0.75f;
  static constexpr float hellPillarCrackWarpDetailScale     = 0.115f;
  // Grass only caps the summit part of each pillar; Dirt sits under it.
  static constexpr float hellPillarGrassTopDepth        = 18.0f; // blocks below summit
  static constexpr int   hellPillarDirtDepth            = 3;
  // Side-wall veins: branching periodic Voronoi network on the wall face
  // (unwrapped angle around the pillar, vertical Y).
  static constexpr int   hellPillarSideVeinCellsAround  = 12;
  static constexpr float hellPillarSideVeinCellHeight   = 16.0f;
  static constexpr float hellPillarSideVeinWidth        = 0.10f;
  static constexpr float hellPillarSideVeinShell        = 6.0f;
  static constexpr float hellPillarBaseTransitionHeight = 32.0f; // random stone/volcanic mix at base
  // Jagged hell-rock spikes/ thorns leaning outward around each pillar foot.
  // Built purely from volcanic hell materials (no lava, stone, grass or dirt).
  static constexpr int   hellPillarSpikeCount         = 16;
  static constexpr float hellPillarSpikeMinHeight     = 12.0f;
  static constexpr float hellPillarSpikeMaxHeight     = 54.0f;
  static constexpr float hellPillarSpikeMinBaseRadius = 4.0f;
  static constexpr float hellPillarSpikeMaxBaseRadius = 9.0f;
  static constexpr float hellPillarSpikeMinLean       = 0.45f;
  static constexpr float hellPillarSpikeMaxLean       = 0.95f;
  static constexpr float hellPillarSpikeAnchorMin     = 0.74f;
  static constexpr float hellPillarSpikeAnchorMax     = 0.96f;
  static constexpr float hellPillarSpikeHeightBias    = 1.20f;

  // FOG

  // Fog start and end aligned with active LOD distances for smooth horizon fading
  static inline float fogStart = 350.0f;
  static inline float fogEnd = 550.0f;

  static inline float getFogEnd()
  {
      int maxChunks = (maxLODLevel > 0) ? getLODMaxChunkDistance(std::min(5, maxLODLevel)) : renderDistance;
      return static_cast<float>(maxChunks * 16);
  }

  static inline float getFogStart()
  {
      return getFogEnd() * 0.70f;
  }

  // PLAYER

  static inline float moveSpeed = 100.0f;
  static inline float jumpForce = 80.0f;
  static inline float gravity = -20.0f;
  static inline float reachDistance = 6.0f;

  static inline int breakCooldown = 5;
  static inline int placeCooldown = 5;
};

#endif
