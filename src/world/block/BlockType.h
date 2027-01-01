#ifndef DOOFUS_BLOCKTYPE_H
#define DOOFUS_BLOCKTYPE_H

#include <cstdint>

enum class BlockType : uint8_t {
    Air,
    Grass,
    Dirt,
    Stone,
    Sand,
    Basalt,
    Obsidian,
    Ash,
    Cinder,
    RedSand,
    Sandstone,
    Terracotta,
    OakLog,
    BirchLog,
    OakLeaves,
    BirchLeaves,
    PineLeaves,

    // ── Plains rocks ──────────────────────────────────────────────────
    MossyStone,   // Batu Lumut — batu berlumut pinggir danau/lereng basah
    Granite,      // Granit — batu beku abu muda, bongkah exposed plains
    Clay,         // Lempung — endapan biru-abu dasar danau/lahan basah

    // ── Desert rocks ──────────────────────────────────────────────────
    Siltstone,    // Batu Lanau — dinding ngarai gurun berlapis tan
    Gypsum,       // Gipsum — batu pucat krem gurun tepi
    Laterite,     // Laterit — merah besi berkarat sabana gurun

    // ── Hell (volcanic) rocks ─────────────────────────────────────────
    Scoria,       // Skoria — batuan porous merah gelap pinggir lava
    SulfurStone,  // Batu Belerang — kuning belerang dekat ventil vulkanik
    SmolderRock,  // Batu Membara — batu hitam retak bara panas

    // ── Snow biome blocks ──────────────────────────────────────────────
    Snow,         // Salju — permukaan block salju putih
    Ice,          // Es — danau/bebatuan beku biru muda
    FrostStone,   // Batu Beku — batu abu-biru berlapis kristal es

    // ── Desert terrace & oasis rocks ──────────────────────────────────
    Travertine,      // Travertin — batu mata air oasis berpori, gradasi krem→tan
    BandedSandstone, // Batupasir Berlapis — dinding terrace gradasi tan→karat
    OasisMarble,     // Marmer Oasis — batu hijau pucat waterline oasis

    // ── Mountain gradient rocks (lereng → puncak) ──────────────────────
    Schist,        // Batu Sekis — hijau-abu berkilau mika, lereng bawah
    Gneiss,        // Gneiss — band terang/gelap dramatis, lereng tengah
    SummitMarble,  // Marmer Puncak — putih-biru es dekat puncak bersalju

    // ── Oasis palm vegetation ──────────────────────────────────────────
    PalmLog,       // Batang palem — cokelat hangat beruas
    PalmLeaves,    // Daun palem — hijau tropis menjuntai
    Coconut        // Kelapa — buah kelapa cokelat berserat di bawah tajuk
};

#endif