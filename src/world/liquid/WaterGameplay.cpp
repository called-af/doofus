#include "WaterGameplay.h"
#include "../World.h"
#include "LiquidStorage.h"

#include <algorithm>
#include <cmath>

// ── WaterContainer ───────────────────────────────────────────────────────────

float WaterContainer::collectFrom(World &world, int x, int y, int z, float maxAmount) {
    if (maxAmount <= 0.0f || isFull())
        return 0.0f;

    const LiquidType cellType = world.getLiquid(x, y, z);
    if (cellType == LiquidType::None)
        return 0.0f;
    if (type != LiquidType::None && type != cellType)
        return 0.0f;

    const uint8_t cellMass = world.getLiquidMass(x, y, z);
    if (cellMass == 0)
        return 0.0f;

    const float cellVol = static_cast<float>(cellMass) / LiquidStorage::kFullMass;
    const float taken = std::min({maxAmount, availableSpace(), cellVol});
    if (taken <= 0.0f)
        return 0.0f;

    const int takeMass = std::clamp(
        static_cast<int>(std::lround(taken * LiquidStorage::kFullMass)), 1, static_cast<int>(cellMass));
    const float actualTaken = static_cast<float>(takeMass) / LiquidStorage::kFullMass;

    volume += actualTaken;
    type = cellType;

    const uint8_t remMass = static_cast<uint8_t>(cellMass - takeMass);
    world.setLiquidMass(x, y, z, remMass > 0 ? cellType : LiquidType::None, remMass, true);
    world.recordLiquidDrained(actualTaken);
    return actualTaken;
}

float WaterContainer::releaseTo(World &world, int x, int y, int z, float maxAmount) {
    if (maxAmount <= 0.0f || isEmpty() || type == LiquidType::None)
        return 0.0f;
    if (world.isSolid(x, y, z))
        return 0.0f;

    const LiquidType dstType = world.getLiquid(x, y, z);
    if (dstType != LiquidType::None && dstType != type)
        return 0.0f;

    const uint8_t dstMass = (dstType == type) ? world.getLiquidMass(x, y, z) : 0;
    const float dstCap = static_cast<float>(LiquidStorage::kFullMass - dstMass) / LiquidStorage::kFullMass;
    const float poured = std::min({maxAmount, volume, dstCap});
    if (poured <= 0.0f)
        return 0.0f;

    const float added = world.injectLiquid(x, y, z, type, poured);
    volume -= added;
    if (volume <= 1e-5f) {
        volume = 0.0f;
        type = LiquidType::None;
    }
    return added;
}

// ── WaterPump ────────────────────────────────────────────────────────────────

float WaterPump::update(World &world, float dt) {
    if (!enabled || !powered || dt <= 0.0f || transferRate <= 0.0f)
        return 0.0f;

    const LiquidType srcType = world.getLiquid(inputPos.x, inputPos.y, inputPos.z);
    if (srcType == LiquidType::None)
        return 0.0f;
    if (world.isSolid(outputPos.x, outputPos.y, outputPos.z))
        return 0.0f;

    const LiquidType dstType = world.getLiquid(outputPos.x, outputPos.y, outputPos.z);
    if (dstType != LiquidType::None && dstType != srcType)
        return 0.0f;

    const uint8_t srcMass = world.getLiquidMass(inputPos.x, inputPos.y, inputPos.z);
    const uint8_t dstMass = (dstType == srcType)
        ? world.getLiquidMass(outputPos.x, outputPos.y, outputPos.z)
        : 0;
    const int dstCap = static_cast<int>(LiquidStorage::kFullMass) - dstMass;
    const int wantMass = static_cast<int>(std::lround(transferRate * dt * LiquidStorage::kFullMass));
    const int moveMass = std::min({wantMass, static_cast<int>(srcMass), dstCap});
    if (moveMass <= 0)
        return 0.0f;

    const uint8_t newSrc = static_cast<uint8_t>(srcMass - moveMass);
    world.setLiquidMass(inputPos.x, inputPos.y, inputPos.z,
                        newSrc > 0 ? srcType : LiquidType::None, newSrc, true);
    world.setLiquidMass(outputPos.x, outputPos.y, outputPos.z,
                        srcType, static_cast<uint8_t>(dstMass + moveMass), true);

    const float movedVol = static_cast<float>(moveMass) / LiquidStorage::kFullMass;
    totalTransferred += movedVol;
    return movedVol;
}

// ── WaterBuoyancy ────────────────────────────────────────────────────────────

namespace WaterBuoyancy {

BuoyancySample sampleAABB(World &world, const glm::vec3 &minBounds,
                          const glm::vec3 &maxBounds) {
    BuoyancySample out;
    const float boxVol = std::max(1e-6f,
        (maxBounds.x - minBounds.x) *
        (maxBounds.y - minBounds.y) *
        (maxBounds.z - minBounds.z));

    const int minX = static_cast<int>(std::floor(minBounds.x));
    const int maxX = static_cast<int>(std::floor(maxBounds.x));
    const int minY = static_cast<int>(std::floor(minBounds.y));
    const int maxY = static_cast<int>(std::floor(maxBounds.y));
    const int minZ = static_cast<int>(std::floor(minBounds.z));
    const int maxZ = static_cast<int>(std::floor(maxBounds.z));

    float overlapSum = 0.0f;
    float waterVol = 0.0f;
    float lavaVol = 0.0f;

    for (int x = minX; x <= maxX; ++x) {
        for (int z = minZ; z <= maxZ; ++z) {
            for (int y = minY; y <= maxY; ++y) {
                const LiquidType t = world.getLiquid(x, y, z);
                if (t == LiquidType::None) continue;
                const float vol = world.getLiquidVolume(x, y, z);
                if (vol <= 0.0f) continue;

                const float ox = std::max(0.0f, std::min(maxBounds.x, x + 1.0f) - std::max(minBounds.x, static_cast<float>(x)));
                const float oz = std::max(0.0f, std::min(maxBounds.z, z + 1.0f) - std::max(minBounds.z, static_cast<float>(z)));
                const float oy = std::max(0.0f, std::min(maxBounds.y, static_cast<float>(y) + vol) - std::max(minBounds.y, static_cast<float>(y)));
                const float overlap = ox * oy * oz;
                if (overlap <= 0.0f) continue;

                overlapSum += overlap;
                if (t == LiquidType::Water) waterVol += overlap;
                else if (t == LiquidType::Lava) lavaVol += overlap;
            }
        }
    }

    if (overlapSum > 0.0f) {
        out.displacedVolume = overlapSum;
        out.submersion = std::clamp(overlapSum / boxVol, 0.0f, 1.0f);
        out.dominantLiquid = (waterVol >= lavaVol) ? LiquidType::Water : LiquidType::Lava;
    }
    return out;
}

BuoyancySample applyToBody(World &world, const glm::vec3 &position,
                           float halfWidth, float height,
                           glm::vec3 &velocity, float bodyDensity,
                           float dt) {
    const glm::vec3 minB(position.x - halfWidth, position.y, position.z - halfWidth);
    const glm::vec3 maxB(position.x + halfWidth, position.y + height, position.z + halfWidth);

    const BuoyancySample s = sampleAABB(world, minB, maxB);
    if (s.submersion <= 0.0f || dt <= 0.0f)
        return s;

    const float fluidDensity = (s.dominantLiquid == LiquidType::Lava) ? 2.6f : 1.0f;
    const float safeDensity  = std::max(0.1f, bodyDensity);

    constexpr float kGravity = 22.0f;
    velocity.y += (fluidDensity / safeDensity) * kGravity * s.submersion * dt;

    const float dragCoeff = (s.dominantLiquid == LiquidType::Lava ? 6.0f : 3.0f) * s.submersion;
    velocity *= std::exp(-dragCoeff * dt);
    return s;
}

} // namespace WaterBuoyancy
