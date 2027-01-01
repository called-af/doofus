#include "LiquidDynamics.h"
#include "../World.h"
#include "LiquidStorage.h"
#include "../block/BlockType.h"

#include <algorithm>
#include <cmath>

// ── FlatKeySet ────────────────────────────────────────────────────────────────

bool LiquidDynamics::FlatKeySet::insert(uint64_t key) {
    key = sanitize(key);
    if (count_ >= kCapacity - (kCapacity >> 3)) // keep load <= 87.5%
        return false;

    size_t idx = hash(key);
    size_t firstTomb = kCapacity;

    for (size_t probe = 0; probe < kCapacity; ++probe) {
        const uint64_t cur = slots_[idx];
        if (cur == key)
            return false; // already present
        if (cur == kEmpty) {
            slots_[firstTomb < kCapacity ? firstTomb : idx] = key;
            ++count_;
            return true;
        }
        if (cur == kTomb && firstTomb == kCapacity)
            firstTomb = idx;
        idx = (idx + 1) & kMask;
    }
    return false;
}

void LiquidDynamics::FlatKeySet::erase(uint64_t key) {
    key = sanitize(key);
    size_t idx = hash(key);
    for (size_t probe = 0; probe < kCapacity; ++probe) {
        const uint64_t cur = slots_[idx];
        if (cur == kEmpty)
            return;
        if (cur == key) {
            slots_[idx] = kTomb;
            --count_;
            return;
        }
        idx = (idx + 1) & kMask;
    }
}

// ── LiquidDynamics ────────────────────────────────────────────────────────────

LiquidDynamics::LiquidDynamics() {
    for (auto &slot : wheel_)
        slot.reserve(64);
    overflow_.reserve(64);
}

void LiquidDynamics::reset() {
    for (auto &slot : wheel_)
        slot.clear();
    overflow_.clear();
    pending_.clear();
    pendingCount_ = 0;
    currentTick_  = 0;
    accum_        = 0.0f;
}

uint64_t LiquidDynamics::cellKey(int x, int y, int z) {
    const uint64_t ux = static_cast<uint64_t>(static_cast<uint32_t>(x) & 0x1FFFFFu);
    const uint64_t uz = static_cast<uint64_t>(static_cast<uint32_t>(z) & 0x1FFFFFu);
    const uint64_t uy = static_cast<uint64_t>(static_cast<uint32_t>(y) & 0x7FFu);
    return (ux << 32) | (uz << 11) | uy;
}

int LiquidDynamics::delayToTicks(double seconds) {
    if (seconds <= 0.0)
        return 1;
    const int ticks = static_cast<int>(std::ceil(seconds / kTickInterval));
    return std::clamp(ticks, 1, kWheelSlots - 1);
}

void LiquidDynamics::schedule(World &world, int x, int y, int z, double delaySeconds) {
    if (pendingCount_ >= kMaxPending)
        return;

    const LiquidType type = world.getLiquid(x, y, z);
    if (type == LiquidType::None)
        return;

    const uint64_t key = cellKey(x, y, z);
    if (!pending_.insert(key))
        return;

    const int slot = static_cast<int>((currentTick_ + delayToTicks(delaySeconds)) & kWheelMask);
    wheel_[slot].push_back({x, y, z, key});
    ++pendingCount_;
}

void LiquidDynamics::scheduleNeighborhood(World &world, int x, int y, int z,
                                          double delaySeconds) {
    static constexpr int kOffsets[7][3] = {
        { 0, 0, 0}, { 1, 0, 0}, {-1, 0, 0},
        { 0, 0, 1}, { 0, 0,-1}, { 0, 1, 0}, { 0,-1, 0}
    };
    for (const auto &o : kOffsets)
        schedule(world, x + o[0], y + o[1], z + o[2], delaySeconds);
}

void LiquidDynamics::notifyBlockChanged(World &world, int x, int y, int z) {
    scheduleNeighborhood(world, x, y, z, 0.0);
}

void LiquidDynamics::notifyLiquidChanged(World &world, int x, int y, int z) {
    const LiquidType type = world.getLiquid(x, y, z);
    const double delay = (type != LiquidType::None)
        ? LiquidProperties::get(type).flowInterval
        : 0.0;
    scheduleNeighborhood(world, x, y, z, delay);
}

int LiquidDynamics::columnHeight(World &world, int x, int y, int z,
                                 LiquidType type) const {
    int h = 0;
    while (y >= 0 && world.getLiquid(x, y, z) == type) { ++h; --y; }
    return h;
}

bool LiquidDynamics::retainedBelow(World &world, int x, int y, int z,
                                   LiquidType type, int count) const {
    for (int i = 1; i <= count; ++i) {
        if (y - i < 0 || world.getLiquid(x, y - i, z) != type)
            return false;
    }
    return true;
}

void LiquidDynamics::process(World &world, int x, int y, int z) {
    const LiquidType type = world.getLiquid(x, y, z);
    if (type == LiquidType::None) return;

    static constexpr int kDirs4[4][2] = {
        { 1, 0}, {-1, 0}, { 0, 1}, { 0,-1}
    };
    static constexpr int kDirs6[6][3] = {
        { 0,-1, 0}, { 0, 1, 0},
        { 1, 0, 0}, {-1, 0, 0}, { 0, 0, 1}, { 0, 0,-1}
    };

    const bool isSource = world.isLiquidSource(x, y, z);

    // ── Lava × Water interaction (applies to source lava too) ────────────
    if (type == LiquidType::Lava) {
        for (const auto &d : kDirs6) {
            if (world.getLiquid(x + d[0], y + d[1], z + d[2]) == LiquidType::Water) {
                world.setLiquid(x, y, z, LiquidType::None);
                world.setBlock(x, y, z, isSource ? BlockType::Obsidian
                                                 : BlockType::Stone);
                return;
            }
        }
    }

    const LiquidProperties &props = LiquidProperties::get(type);
    const int maxSpread = std::max(1, props.maxSpread);

    // Helper: spread horizontally into empty non-solid neighbours with nextLevel,
    // preferring drop-off neighbours (downhill seeking) when any exist.
    auto spreadLaterally = [&](int nextLevel) {
        if (nextLevel > maxSpread)
            return;

        bool canSpread[4] = {};
        bool isDropoff[4] = {};
        bool anyDropoff   = false;

        for (int d = 0; d < 4; ++d) {
            const int nx = x + kDirs4[d][0];
            const int nz = z + kDirs4[d][1];
            if (world.isSolid(nx, y, nz))
                continue;

            const LiquidType nb = world.getLiquid(nx, y, nz);
            if (nb == LiquidType::None) {
                canSpread[d] = true;
                if (y > 0 && !world.isSolid(nx, y - 1, nz) &&
                    world.getLiquid(nx, y - 1, nz) == LiquidType::None) {
                    isDropoff[d] = true;
                    anyDropoff = true;
                }
            } else if (nb == type && !world.isLiquidSource(nx, y, nz)) {
                const int nbLevel = world.getLiquidLevel(nx, y, nz);
                if (nbLevel > nextLevel)
                    world.setLiquidLevel(nx, y, nz, type, static_cast<uint8_t>(nextLevel));
            }
        }

        for (int d = 0; d < 4; ++d) {
            if (!canSpread[d])
                continue;
            if (anyDropoff && !isDropoff[d])
                continue;
            const int nx = x + kDirs4[d][0];
            const int nz = z + kDirs4[d][1];
            world.setLiquidLevel(nx, y, nz, type, static_cast<uint8_t>(nextLevel));
        }
    };

    // ── Source cells (permanent lakes / springs / lava pools) ────────────
    // Never drained or moved, but will spill out when adjacent walls or
    // floors are broken.
    if (isSource) {
        if (y > 0 && !world.isSolid(x, y - 1, z)) {
            const LiquidType below = world.getLiquid(x, y - 1, z);
            if (below == LiquidType::None) {
                world.setLiquidLevel(x, y - 1, z, type, 1);
                return;
            }
            if (below != type)
                return;
        }
        spreadLaterally(1);
        return;
    }

    // ── Flowing cells: verify feeder & update level / drain if dry ───────
    const bool fedFromAbove =
        (y + 1 < LiquidStorage::HEIGHT && world.getLiquid(x, y + 1, z) == type);

    int expectedLevel = 255;
    if (fedFromAbove) {
        // Falling liquid resets spread distance so waterfalls form pools.
        expectedLevel = 1;
    } else {
        int minNbLevel = 255;
        for (int d = 0; d < 4; ++d) {
            const int nx = x + kDirs4[d][0];
            const int nz = z + kDirs4[d][1];
            if (world.getLiquid(nx, y, nz) != type)
                continue;
            const int nbLevel = world.isLiquidSource(nx, y, nz)
                ? 0
                : static_cast<int>(world.getLiquidLevel(nx, y, nz));
            if (nbLevel < minNbLevel)
                minNbLevel = nbLevel;
        }
        if (minNbLevel < maxSpread)
            expectedLevel = minNbLevel + 1;
    }

    if (expectedLevel > maxSpread) {
        // Lost feeder (e.g. hole was plugged) — drain naturally.
        world.setLiquid(x, y, z, LiquidType::None);
        return;
    }

    const int myLevel = static_cast<int>(world.getLiquidLevel(x, y, z));
    if (myLevel != expectedLevel) {
        world.setLiquidLevel(x, y, z, type, static_cast<uint8_t>(expectedLevel));
        return;
    }

    // ── Gravity (waterfalls drop straight down before fanning out) ───────
    if (y > 0 && !world.isSolid(x, y - 1, z)) {
        const LiquidType below = world.getLiquid(x, y - 1, z);
        if (below == LiquidType::None) {
            world.setLiquidLevel(x, y - 1, z, type, 1);
            return;
        }
        if (below != type)
            return;
    }

    // ── Lateral spread with downhill preference ──────────────────────────
    // Don't spread sideways while suspended in mid-air above empty space.
    if (y > 0 && !world.isSolid(x, y - 1, z) &&
        world.getLiquid(x, y - 1, z) == LiquidType::None)
        return;

    spreadLaterally(expectedLevel + 1);
}

void LiquidDynamics::update(World &world, float dt) {
    if (pendingCount_ == 0) {
        accum_ = 0.0f;
        return;
    }

    if (dt > 0.0f)
        accum_ = std::min(accum_ + dt, kMaxDtAccum);

    // Run at most one simulation tick per render frame to prevent catch-up spikes.
    if (accum_ < kTickInterval)
        return;
    accum_ -= kTickInterval;

    currentTick_ = (currentTick_ + 1) & kWheelMask;
    auto &bucket = wheel_[currentTick_];
    if (bucket.empty())
        return;

    // Move bucket out so newly scheduled cells for next ticks don't collide.
    overflow_.swap(bucket);
    bucket.clear();

    const size_t total = overflow_.size();
    const size_t limit = std::min<size_t>(total, kMaxEventsPerTick);

    for (size_t i = 0; i < limit; ++i) {
        const Cell c = overflow_[i];
        pending_.erase(c.key);
        --pendingCount_;
        process(world, c.x, c.y, c.z);
    }

    // Defer any excess cells to the next tick (keeps frame time flat).
    if (limit < total) {
        auto &nextBucket = wheel_[(currentTick_ + 1) & kWheelMask];
        for (size_t i = limit; i < total; ++i)
            nextBucket.push_back(overflow_[i]);
    }

    overflow_.clear();
}
