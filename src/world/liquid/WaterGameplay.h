#pragma once

#include "LiquidType.h"

#include <algorithm>
#include <glm/glm.hpp>

class World;

// Water container (bucket, tank, reservoir) storing actual liquid volume.
struct WaterContainer {
    LiquidType type     = LiquidType::None;
    float      volume   = 0.0f;
    float      capacity = 1.0f;

    float availableSpace() const { return std::max(0.0f, capacity - volume); }
    bool  isEmpty() const { return volume <= 1e-5f; }
    bool  isFull()  const { return availableSpace() <= 1e-5f; }

    float collectFrom(World &world, int x, int y, int z, float maxAmount);
    float releaseTo(World &world, int x, int y, int z, float maxAmount);
};

// Water pump transferring liquid volume between inputPos and outputPos.
struct WaterPump {
    glm::ivec3 inputPos{0};
    glm::ivec3 outputPos{0};
    float      transferRate = 1.0f;
    bool       enabled      = true;
    bool       powered      = true;
    float      totalTransferred = 0.0f;

    float update(World &world, float dt);
};

// Buoyancy & drag sample for an entity AABB inside liquid volumes.
struct BuoyancySample {
    float      submersion      = 0.0f;
    float      displacedVolume = 0.0f;
    LiquidType dominantLiquid  = LiquidType::None;
};

namespace WaterBuoyancy {
    BuoyancySample sampleAABB(World &world, const glm::vec3 &minBounds,
                              const glm::vec3 &maxBounds);

    BuoyancySample applyToBody(World &world, const glm::vec3 &position,
                               float halfWidth, float height,
                               glm::vec3 &velocity, float bodyDensity,
                               float dt);
} // namespace WaterBuoyancy
