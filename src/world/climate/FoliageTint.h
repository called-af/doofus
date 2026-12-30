#pragma once

#include "ClimateSampler.h"

#include <algorithm>

// CPU-side biome tint lookup for foliage (grass & leaves).
//
// The heavy climate / biome computation runs here on the meshing worker
// threads. The result is a single colormap UV that rides along in the vertex
// data, and the fragment shader only samples a small biome colormap texture
// with it — the Minecraft grass colormap approach. This keeps the GPU free of
// any per-pixel noise evaluation.
namespace FoliageTint {

// Texture atlas layers that receive the biome colormap tint.
// 0 grass top, 1 grass side overlay, 18/19/20 oak/birch/pine leaves.
inline bool isTintedLayer(int layer)
{
    return layer == 0 || layer == 1 || layer == 18 || layer == 19 ||
           layer == 20;
}

// Compute the biome colormap uv (u = temperature, v = humidity) for a given
// world position. Elevation cooling is baked into the temperature coordinate
// so high mountains resolve to the cold/dark region of the colormap.
inline void computeUV(int worldX, int worldZ, float worldY, float &outU, float &outV)
{
    const ClimateSample climate = ClimateSampler::sample(worldX, worldZ);

    float temp = climate.temperature;

    // Elevation cooling — only real mountain heights read as cold climate,
    // ordinary hills and plains keep their bright temperate tint.
    const float slopeCool = std::clamp((worldY - 168.0f) / 87.0f, 0.0f, 1.0f) * 0.26f;
    const float peakCool   = std::clamp((worldY - 226.0f) / 64.0f,  0.0f, 1.0f) * 0.16f;

    outU = std::clamp(temp - slopeCool - peakCool, 0.0f, 1.0f);
    outV = std::clamp(climate.humidity, 0.0f, 1.0f);
}

} // namespace FoliageTint

