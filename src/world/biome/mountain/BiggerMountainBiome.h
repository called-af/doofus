#pragma once

#include "../Biome.h"

// Sub-biome "Bigger Mountain" — gunung yang lebih besar dari Mountain biasa.
// Jarang muncul: hanya kolom dengan puncak di atas snowline RockPalette yang
// masuk kategori ini. Gemuk dan tinggi, dan hanya puncaknya yang bersalju /
// ber-es, termasuk lembah es di antara punggungan puncak.
class BiggerMountainBiome : public Biome
{
public:
    const char* getName() override { return "Bigger Mountain"; }
    BlockType getTopBlock() override;
    BlockType getMiddleBlock() override;
    BlockType getBottomBlock() override;
    float idealTemp() const override { return 0.10f; }
    float idealHumidity() const override { return 0.55f; }
    float idealPeaks() const override { return 1.00f; }
};
