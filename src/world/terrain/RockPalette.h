#pragma once

#include "../block/BlockType.h"
#include "../noise/FBMNoise.h"
#include "../../core/Setting.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

// Per-Y rough gradient rock placement, shared by voxel generation and the LOD
// mesher so both paths resolve identical materials for a world position.
//
// Design: smooth column patches (veins/clusters at ~33-block scale) combined
// with per-block white-noise dither. The dither jitters band boundaries by a few
// blocks, which is what makes the mountain / desert strata read as a rough,
// natural gradient instead of flat horizontal stripes.
namespace RockPalette {

// Cheap deterministic per-block white noise in [0,1).
inline float dither3(int x, int y, int z, uint32_t salt)
{
    uint32_t h = static_cast<uint32_t>(Setting::seed) ^ salt;
    h ^= static_cast<uint32_t>(x) * 0x27d4eb2du;
    h ^= static_cast<uint32_t>(y) * 0x165667b1u;
    h ^= static_cast<uint32_t>(z) * 0x9e3779b9u;
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return static_cast<float>((h ^ (h >> 16)) & 0x00FFFFFFu) / 16777216.0f;
}

// Smooth per-column patch value in [0,1). Compute once per column, not per block.
inline float columnPatch(int wx, int wz, uint32_t salt)
{
    const float n = FBMNoise::generate(
        static_cast<float>(wx) * 0.030f,
        static_cast<float>(wz) * 0.030f,
        2, 0.5f, 1.0f, Setting::seed + static_cast<int>(salt));
    return std::clamp(0.5f + 0.5f * n, 0.0f, 0.9999f);
}

// Shared column patch used by terrain body placement. Cached per column
// because voxel material loops call it once for every Y block of a column.
inline float bodyPatch(int wx, int wz)
{
    static thread_local int lastWx = std::numeric_limits<int>::min();
    static thread_local int lastWz = std::numeric_limits<int>::min();
    static thread_local uint32_t lastSeed = 0;
    static thread_local float lastValue = 0.5f;
    const uint32_t seed = static_cast<uint32_t>(Setting::seed);
    if (wx == lastWx && wz == lastWz && seed == lastSeed)
        return lastValue;
    lastWx = wx;
    lastWz = wz;
    lastSeed = seed;
    lastValue = columnPatch(wx, wz, 8600u);
    return lastValue;
}

// ── Snowline ───────────────────────────────────────────────────────────────
// Salju/es hanya muncul di gunung yang puncaknya benar-benar tinggi.
// Kolom dengan topY di bawah ambang ini tetap batu telanjang.
inline constexpr int kSnowMinTopY      = 470;  // salju mulai muncul
inline constexpr int kIceValleyMinTopY = 540;  // lembah es puncak tertinggi

// ── Mountain gradient (kedalaman relatif: dasar gelap → dekat permukaan
//    terang; pucak pucat hanya tipis di gunung tertinggi) ──────────────────
inline BlockType mountainBodyBlock(int wx, int wz, int y, int topY, float patch)
{
    const int depth = std::max(0, topY - y);
    const float band = static_cast<float>(depth) +
                       (dither3(wx, y, wz, 8102u) - 0.5f) * 4.0f + patch * 2.0f;

    // Mahkota bawah salju: dominan gneiss, marmer cuma urat tipis.
    if (topY >= kSnowMinTopY && band <= 7.0f)
    {
        const float d = dither3(wx, y, wz, 8104u);
        if (d < 0.12f) return BlockType::SummitMarble;
        if (d < 0.30f) return BlockType::FrostStone;
        return BlockType::Gneiss;
    }
    if (band <= 9.0f)   // dekat permukaan — paling terang
        return patch > 0.78f ? BlockType::Granite : BlockType::Gneiss;
    if (band <= 42.0f)  // lereng tengah
        return patch > 0.50f ? BlockType::Gneiss : BlockType::Schist;
    if (band <= 96.0f)  // lereng bawah
        return patch > 0.86f ? BlockType::Granite : BlockType::Schist;
    if (patch > 0.90f) return BlockType::Granite;
    return BlockType::Stone; // dasar gunung — paling gelap
}

inline BlockType mountainTopBlock(int wx, int wz, int y, int topY, float patch)
{
    const int depth = std::max(0, topY - y);

    // Lembah beku: hanya gunung tertinggi, kolom cekung (patch rendah)
    // menjadi cekungan es di puncak, punggungan tetap salju.
    if (topY >= kIceValleyMinTopY && depth <= 1)
        return patch < 0.34f ? BlockType::Ice : BlockType::Snow;
    if (topY >= kSnowMinTopY && depth <= 2)
    {
        const float d = dither3(wx, y, wz, 8111u);
        if (d < 0.10f) return BlockType::FrostStone; // batu beku menyembul
        if (d > 0.95f) return BlockType::Ice;       // pinggiran es, jarang
        return BlockType::Snow;
    }
    // Pita sub-salju: gneiss dengan urat marmer/beku tipis (tidak putih total).
    if (topY >= kSnowMinTopY - 45 && depth <= 1)
    {
        const float d = dither3(wx, y, wz, 8112u);
        if (d < 0.14f) return BlockType::FrostStone;
        if (d < 0.28f) return BlockType::SummitMarble;
        return BlockType::Gneiss;
    }
    if (depth > 3)
        return mountainBodyBlock(wx, wz, y, topY, patch);
    // Puncak batu telanjang di gunung biasa.
    if (depth <= 1)
        return patch > 0.62f ? BlockType::Gneiss : BlockType::Schist;
    return dither3(wx, y, wz, 8113u) > 0.70f ? BlockType::Schist
                                              : BlockType::Grass; // lereng rumput
}

inline BlockType mountainMiddleBlock(int wx, int wz, int y, int topY, float patch)
{
    const int depth = std::max(0, topY - y);
    if (topY >= kSnowMinTopY && depth <= 3)
        return dither3(wx, y, wz, 8122u) > 0.70f ? BlockType::FrostStone
                                                   : BlockType::Gneiss;
    if (depth <= 3)
        return patch > 0.55f ? BlockType::Gneiss : BlockType::Schist;
    return dither3(wx, y, wz, 8121u) > 0.92f ? BlockType::Granite
                                               : BlockType::Stone;
}

// ── Plains body: seperti sebelumnya — bongkah granit, lumut, kantong lempung.
// Gradasi kedalaman tidak dipakai di plains (khusus jalur gunung saja).
inline BlockType plainsBodyBlock(int wx, int wz, int y, int topY, float patch)
{
    (void)topY;
    if (patch > 0.80f)
        return dither3(wx, y, wz, 8202u) > 0.45f ? BlockType::MossyStone
                                                   : BlockType::Granite;
    if (patch < 0.12f) return BlockType::Clay;
    if (dither3(wx, y, wz, 8203u) > 0.93f) return BlockType::Granite;
    return BlockType::Stone;
}

inline BlockType plainsMiddleBlock(int wx, int wz, int y)
{
    const float d = dither3(wx, y, wz, 8212u);
    if (d > 0.94f) return BlockType::MossyStone;
    if (d < 0.04f) return BlockType::Clay;
    return BlockType::Dirt;
}

// Permukaan plains: umumnya rumput, sesekali bongkah batu tersembul.
inline BlockType plainsExposedTopBlock(int wx, int wz)
{
    const float patch = columnPatch(wx, wz, 8221u);
    if (patch > 0.90f) return BlockType::Granite;
    if (patch < 0.045f) return BlockType::MossyStone;
    return BlockType::Grass;
}

// ── Desert body strata — kembali ke band Y seperti sebelumnya (desert tidak
//    memakai gradasi kedalaman; itu khusus jalur gunung / bigger mountain).
inline BlockType desertBodyBlock(int wx, int wz, int y, int topY, float patch)
{
    (void)topY;
    const float band = static_cast<float>(y) +
                       (dither3(wx, y, wz, 8302u) - 0.5f) * 5.0f + patch * 3.0f;
    float layer = std::fmod(band * 0.16f, 1.0f);
    if (layer < 0.0f) layer += 1.0f;
    if (layer < 0.25f) return BlockType::BandedSandstone;
    if (layer < 0.50f) return BlockType::Siltstone;
    if (layer < 0.75f)
        return patch > 0.5f ? BlockType::Gypsum : BlockType::Sandstone;
    return BlockType::Laterite;
}

// ── Hell / volcanic rock dressing (skoria, belerang, membara) ──────────────
inline BlockType hellBodyBlock(int wx, int wz, int y, BlockType base, float patch)
{
    if (base == BlockType::Grass || base == BlockType::Air)
        return base;
    if (y <= 4) return BlockType::Scoria;       // kerak tepi laut lava
    if (patch > 0.82f) return BlockType::SulfurStone; // vein belerang
    if (patch < 0.10f) return BlockType::SmolderRock; // retakan bara
    const float d = dither3(wx, y, wz, 8402u);
    if (base == BlockType::Basalt  && d > 0.88f) return BlockType::Scoria;
    if (base == BlockType::Obsidian && d < 0.06f) return BlockType::SmolderRock;
    if (base == BlockType::Cinder   && d > 0.55f) return BlockType::Scoria;
    if (base == BlockType::Ash      && d > 0.94f) return BlockType::SulfurStone;
    return base;
}

// ── LOD side wall materials ────────────────────────────────────────────────
// True when a LOD span surface belongs to the desert family. Active desert
// features (canyon/mesa/badlands/oasis) are sampled straight from the voxel
// DesertTerrain sampler instead of these helpers.
inline bool isDesertSurface(BlockType t)
{
    switch (t)
    {
    case BlockType::Sand:
    case BlockType::RedSand:
    case BlockType::Sandstone:
    case BlockType::Terracotta:
    case BlockType::Siltstone:
    case BlockType::BandedSandstone:
    case BlockType::Gypsum:
    case BlockType::Laterite:
    case BlockType::Travertine:
    case BlockType::OasisMarble:
        return true;
    default:
        return false;
    }
}

// Body material below the surface veneer, mirroring the voxel body pass.
// topY is the top of the visible wall span (the column surface).
inline BlockType lodWallBlock(BlockType surface, int wx, int wz, int y,
                              int topY, float patch)
{
    switch (surface)
    {
    case BlockType::Grass:
        return (topY >= 320)
            ? mountainBodyBlock(wx, wz, y, topY, patch) // tebing gunung tinggi
            : plainsBodyBlock(wx, wz, y, topY, patch);
    case BlockType::Stone:
    case BlockType::Snow:
    case BlockType::Ice:
    case BlockType::FrostStone:
    case BlockType::SummitMarble:
        return mountainBodyBlock(wx, wz, y, topY, patch);
    default:
        return surface;
    }
}

// Veneer: the three blocks directly under the surface block, mirroring the
// voxel generateSurface middle layer so LOD cliff tops match close geometry.
inline BlockType lodVeneerBlock(BlockType surface, int wx, int wz, int y,
                                int topY, float patch)
{
    switch (surface)
    {
    case BlockType::Grass:
        return (topY >= 320)
            ? mountainMiddleBlock(wx, wz, y, topY, patch)
            : plainsMiddleBlock(wx, wz, y);
    case BlockType::Stone:
    case BlockType::Snow:
    case BlockType::Ice:
    case BlockType::FrostStone:
    case BlockType::SummitMarble:
        return mountainMiddleBlock(wx, wz, y, topY, patch);
    default:
        return BlockType::Sandstone; // pita bawah permukaan bukit pasir
    }
}

// Full side-wall fallback: desert surfaces use the depth strata palette,
// everything else follows the mountain/plains body gradient.
inline BlockType lodSideBlock(BlockType surface, int wx, int wz, int y,
                              int topY, float patch)
{
    if (isDesertSurface(surface))
        return desertBodyBlock(wx, wz, y, topY, patch);
    return lodWallBlock(surface, wx, wz, y, topY, patch);
}

} // namespace RockPalette
