#include "TerrainSampler.h"

#include "../noise/FBMNoise.h"
#include "../noise/RidgeNoise.h"
#include "../noise/CellularNoise.h"
#include "../noise/Noise.h"

#include <algorithm>
#include <cmath>

#include "../../core/Setting.h"

TerrainSample TerrainSampler::sample(int worldX, int worldZ)
{
    TerrainSample terrain;

    //  CONTINENTALNESS
    //  0 = ocean / coast
    //  1 = deep inland
    terrain.continentalness =
        (FBMNoise::generate(worldX, worldZ, 4, 0.5f,
                            Setting::continentalScale, Setting::seed) +
         1.0f) *
        0.5f;

    //  PEAKS
    //  0 = valley / flat
    //  1 = sharp mountain ridge
    terrain.peaks = RidgeNoise::generate(
        worldX, worldZ, 5, 0.5f, Setting::peaksScale, Setting::seed + 100);

    //  EROSION
    //  0 = rough / eroded
    //  1 = smooth / intact
    terrain.erosion =
        (FBMNoise::generate(worldX, worldZ, 4, 0.5f,
                            Setting::erosionScale, Setting::seed + 200) +
         1.0f) *
        0.5f;

    //  RIVER
    //  0 = exactly at the river center
    //  1 = far away from a river
    terrain.river = std::abs(FBMNoise::generate(
        worldX, worldZ, 3, 0.5f, Setting::riverScale, Setting::seed + 300));

    //  CLIFF EROSION MASK
    //  Rough FBM noise to break cliff edges so they are not perfectly flat.
    //  Value range 0.0 to 1.0: used to shift terrace boundaries per column.
    //  Also reused below for the rough coastline perturbation so no extra
    //  heavy FBM taps are needed there.
    terrain.cliffMask =
        (FBMNoise::generate(worldX, worldZ, 3, 0.7f,
                            Setting::cliffErosionScale, Setting::seed + 800) +
         1.0f) *
        0.5f;

    //  PLATEAU MASK
    //  Large-scale ridge noise — high at plateau tops, approaching 0
    //  at edges and valleys. Determines the location and shape of plateaus.
    //  Low frequency = wide and massive plateaus.
    const float rawPlateau = RidgeNoise::generate(
        worldX, worldZ, 4, 0.6f,
        Setting::plateauScale, Setting::seed + 600);

    // Rough, irregular coastline: only perturb the contour band around the
    // threshold so interiors and mountain placement stay stable. Reuse the
    // already-sampled cliffMask + one cheap interpolated noise tap.
    float plateau = rawPlateau;
    const float edgeDist = std::abs(rawPlateau - Setting::plateauThreshold);
    if (edgeDist < Setting::continentEdgeRoughRange)
    {
        float edgeMask = 1.0f - edgeDist / Setting::continentEdgeRoughRange;
        edgeMask = edgeMask * edgeMask * (3.0f - 2.0f * edgeMask);

        const float bays = terrain.cliffMask * 2.0f - 1.0f;
        const float nicks = Noise::smooth(
            worldX * Setting::continentEdgeFineScale,
            worldZ * Setting::continentEdgeFineScale,
            Setting::seed + 620);

        plateau += edgeMask * (bays * Setting::continentEdgeRoughAmp +
                               nicks * Setting::continentEdgeFineAmp);
    }
    terrain.plateau = plateau;

    //  PILLAR RIDGE
    //  Rougher ridge noise at higher frequency than plateau noise.
    //  Used to select stone pillar positions under cliff edges.
    terrain.pillar = RidgeNoise::generate(
        worldX, worldZ, 3, 0.5f,
        Setting::pillarScale, Setting::seed + 700);

    // ─────────────────────────────────────────
    //  DOMAIN WARP
    //  Offset koordinat sample sebelum masuk ke cellular/mountain noise,
    //  biar silhouette island nggak radial-simetris sempurna.
    // ─────────────────────────────────────────
    float warpX = FBMNoise::generate(worldX, worldZ, 3, 0.5f,
                                     Setting::islandWarpScale, Setting::seed + 900);
    float warpZ = FBMNoise::generate(worldX, worldZ, 3, 0.5f,
                                     Setting::islandWarpScale, Setting::seed + 950);

    float warpedX = worldX + warpX * Setting::islandWarpStrength;
    float warpedZ = worldZ + warpZ * Setting::islandWarpStrength;

    // ─────────────────────────────────────────
    //  ISLAND CELLULAR PLACEMENT
    //  F1 nentuin jarak ke center pulau terdekat (buat radial falloff).
    //  cellId nentuin variasi ukuran/tinggi unik per-pulau.
    // ─────────────────────────────────────────
    CellularSample islandCell = CellularNoise::generate(
        warpedX, warpedZ, Setting::islandCellScale, Setting::seed + 1000);

    terrain.islandF1 = islandCell.f1;
    terrain.islandF2 = islandCell.f2;
    terrain.islandCellId = islandCell.cellId;

    // ─────────────────────────────────────────
    //  ISLAND MOUNTAIN
    //  Ridge noise freq lebih tinggi, dipakai buat spike di atas anchor island.
    // ─────────────────────────────────────────
    terrain.islandMountain = RidgeNoise::generate(
        warpedX, warpedZ, 4, 0.55f,
        Setting::islandMountainScale, Setting::seed + 1100);

    // ─────────────────────────────────────────
    //  MOUNTAIN MASSIF
    //  Low-freq FBM → lebar base gunung.
    //  Dikali ridge noise freq lebih tinggi → puncak tajam di tengah.
    //  Range 0..1 setelah remap.
    // ─────────────────────────────────────────
    const float massifBase =
        (FBMNoise::generate(worldX, worldZ, 5, 0.55f,
                            Setting::massifScale, Setting::seed + 1300) + 1.0f) * 0.5f;

    const float massifRidge =
        RidgeNoise::generate(worldX, worldZ, 4, 0.5f,
                             Setting::massifRidgeScale, Setting::seed + 1400);

    // Modulate: hanya kolom yang massifBase tinggi yang bisa tumbuh jadi gunung
    terrain.mountainMassif = std::clamp(massifBase * massifRidge, 0.0f, 1.0f);

    return terrain;
}