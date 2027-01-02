#include "LiquidDynamics.h"
#include "../World.h"
#include "LiquidStorage.h"
#include "../block/BlockType.h"

#include <algorithm>
#include <queue>

// ── FlatKeySet ────────────────────────────────────────────────────────────────

bool LiquidDynamics::FlatKeySet::insert(uint64_t key) {
    key = sanitize(key);
    if (count_ >= kCapacity - (kCapacity >> 3))
        return false;

    size_t idx = hash(key);
    size_t firstTomb = kCapacity;

    for (size_t probe = 0; probe < kCapacity; ++probe) {
        const uint64_t cur = slots_[idx];
        if (cur == key)
            return false;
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
    activeQueue_.reserve(256);
    workingQueue_.reserve(256);
}

void LiquidDynamics::reset() {
    activeQueue_.clear();
    workingQueue_.clear();
    activeSet_.clear();
    blacklist_.clear();
    drainCells_.clear();
    activeCount_ = 0;
    tickNumber_ = 0;
    accum_ = 0.0f;
    diag_ = WaterDiagnostics{};
}

uint64_t LiquidDynamics::cellKey(int x, int y, int z) {
    const uint64_t ux = static_cast<uint64_t>(static_cast<uint32_t>(x) & 0x1FFFFFu);
    const uint64_t uz = static_cast<uint64_t>(static_cast<uint32_t>(z) & 0x1FFFFFu);
    const uint64_t uy = static_cast<uint64_t>(static_cast<uint32_t>(y) & 0x7FFu);
    return (ux << 32) | (uz << 11) | uy;
}

void LiquidDynamics::clearBlacklistNear(int x, int y, int z, int radius) {
    for (int dx = -radius; dx <= radius; ++dx)
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dz = -radius; dz <= radius; ++dz)
                blacklist_.erase(cellKey(x + dx, y + dy, z + dz));
}

void LiquidDynamics::enqueue(World &world, int x, int y, int z, bool ignoreBlacklist) {
    if (activeCount_ >= kMaxActiveCells)
        return;
    if (y < 0 || y >= LiquidStorage::HEIGHT)
        return;
    if (world.getLiquid(x, y, z) == LiquidType::None)
        return;

    const uint64_t key = cellKey(x, y, z);
    if (!ignoreBlacklist) {
        auto it = blacklist_.find(key);
        if (it != blacklist_.end()) {
            if (static_cast<int32_t>(it->second - tickNumber_) > 0)
                return;
            blacklist_.erase(it);
        }
    } else {
        blacklist_.erase(key);
    }

    if (!activeSet_.insert(key))
        return;

    activeQueue_.push_back({x, y, z, key});
    ++activeCount_;
}

void LiquidDynamics::wakeNeighborhood(World &world, int x, int y, int z, int radius) {
    for (int dx = -radius; dx <= radius; ++dx)
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dz = -radius; dz <= radius; ++dz)
                enqueue(world, x + dx, y + dy, z + dz, false);
}

void LiquidDynamics::notifyBlockChanged(World &world, int x, int y, int z) {
    clearBlacklistNear(x, y, z, 2);
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz)
                enqueue(world, x + dx, y + dy, z + dz, true);
}

void LiquidDynamics::notifyLiquidChanged(World &world, int x, int y, int z) {
    clearBlacklistNear(x, y, z, 1);
    wakeNeighborhood(world, x, y, z, 1);
}

void LiquidDynamics::setDrainCell(int x, int y, int z, bool enabled) {
    const uint64_t key = cellKey(x, y, z);
    if (enabled) drainCells_.insert(key);
    else         drainCells_.erase(key);
}

bool LiquidDynamics::isDrainCell(int x, int y, int z) const {
    return drainCells_.find(cellKey(x, y, z)) != drainCells_.end();
}

void LiquidDynamics::recordInjectedVolume(double vol) {
    diag_.injectedVolume += vol;
    diag_.recomputeError();
}

void LiquidDynamics::recordDrainedVolume(double vol) {
    diag_.drainedVolume += vol;
    diag_.recomputeError();
}

void LiquidDynamics::syncCurrentVolume(World &world) {
    diag_.currentVolume = world.computeTotalLiquidVolume();
    diag_.activeCells = activeCount_;
    diag_.recomputeError();
}

uint8_t LiquidDynamics::displaceLiquid(World &world, int x, int y, int z,
                                       LiquidType type, uint8_t mass) {
    if (type == LiquidType::None || mass == 0)
        return 0;

    static constexpr int kDirs[6][3] = {
        { 0, 1, 0},
        { 1, 0, 0}, {-1, 0, 0}, { 0, 0, 1}, { 0, 0,-1},
        { 0,-1, 0}
    };

    struct Node { int x, y, z, dist; };
    std::queue<Node> q;
    std::unordered_set<uint64_t> visited;

    visited.insert(cellKey(x, y, z));
    for (const auto &d : kDirs) {
        const int nx = x + d[0], ny = y + d[1], nz = z + d[2];
        if (ny < 0 || ny >= LiquidStorage::HEIGHT) continue;
        if (visited.insert(cellKey(nx, ny, nz)).second)
            q.push({nx, ny, nz, 1});
    }

    int remaining = mass;
    int displaced = 0;
    constexpr int kMaxDist = 6;
    constexpr int kMaxVisited = 128; // PhysEx FLUID_DISPLACEMENT_LIMIT

    while (!q.empty() && remaining > 0 && static_cast<int>(visited.size()) <= kMaxVisited) {
        const Node n = q.front();
        q.pop();

        if (!world.isSolid(n.x, n.y, n.z)) {
            const LiquidType dstType = world.getLiquid(n.x, n.y, n.z);
            if (dstType == LiquidType::None || dstType == type) {
                const int dstMass = (dstType == type) ? world.getLiquidMass(n.x, n.y, n.z) : 0;
                const int cap = static_cast<int>(LiquidStorage::kFullMass) - dstMass;
                if (cap > 0) {
                    const int add = std::min(remaining, cap);
                    world.setLiquidMass(n.x, n.y, n.z, type, static_cast<uint8_t>(dstMass + add));
                    clearBlacklistNear(n.x, n.y, n.z, 1);
                    enqueue(world, n.x, n.y, n.z, true);
                    remaining -= add;
                    displaced += add;
                }
            }
        }

        if (n.dist < kMaxDist && remaining > 0) {
            for (const auto &d : kDirs) {
                const int nx = n.x + d[0], ny = n.y + d[1], nz = n.z + d[2];
                if (ny < 0 || ny >= LiquidStorage::HEIGHT) continue;
                if (world.isSolid(nx, ny, nz)) continue;
                if (visited.insert(cellKey(nx, ny, nz)).second)
                    q.push({nx, ny, nz, n.dist + 1});
            }
        }
    }

    diag_.displacedVolume += static_cast<double>(displaced) / LiquidStorage::kFullMass;
    if (remaining > 0)
        diag_.drainedVolume += static_cast<double>(remaining) / LiquidStorage::kFullMass;
    diag_.recomputeError();
    return static_cast<uint8_t>(displaced);
}

int LiquidDynamics::processCell(World &world, int x, int y, int z, bool &outKeepActive) {
    outKeepActive = false;

    const LiquidType type = world.getLiquid(x, y, z);
    if (type == LiquidType::None)
        return 0;

    int mass = world.getLiquidMass(x, y, z);
    if (mass <= 0)
        return 0;

    // Drainage boundary.
    if (isDrainCell(x, y, z)) {
        world.setLiquidMass(x, y, z, LiquidType::None, 0);
        recordDrainedVolume(static_cast<double>(mass) / LiquidStorage::kFullMass);
        clearBlacklistNear(x, y, z, 1);
        wakeNeighborhood(world, x, y, z, 1);
        return mass;
    }

    // Lava ticks slower than water for natural thick viscosity.
    if (type == LiquidType::Lava && (tickNumber_ & 1u) != 0u) {
        outKeepActive = true;
        return 0;
    }

    // Lava × Water reaction.
    static constexpr int kDirs6[6][3] = {
        { 0,-1, 0}, { 0, 1, 0},
        { 1, 0, 0}, {-1, 0, 0}, { 0, 0, 1}, { 0, 0,-1}
    };
    if (type == LiquidType::Lava) {
        for (const auto &d : kDirs6) {
            if (world.getLiquid(x + d[0], y + d[1], z + d[2]) == LiquidType::Water) {
                const bool deep = (mass >= 14);
                world.setLiquidMass(x, y, z, LiquidType::None, 0);
                recordDrainedVolume(static_cast<double>(mass) / LiquidStorage::kFullMass);
                world.setBlock(x, y, z, deep ? BlockType::Obsidian : BlockType::Stone);
                return mass;
            }
        }
    }

    int moved = 0;
    constexpr int kFull = static_cast<int>(LiquidStorage::kFullMass);

    // 1. Vertical gravity fall (exact integer mass conservation).
    if (y > 0 && !world.isSolid(x, y - 1, z)) {
        const LiquidType belowType = world.getLiquid(x, y - 1, z);
        if (belowType == LiquidType::None || belowType == type) {
            const int belowMass = (belowType == type) ? world.getLiquidMass(x, y - 1, z) : 0;
            const int cap = kFull - belowMass;
            if (cap > 0) {
                const int transfer = std::min(mass, cap);
                mass -= transfer;
                moved += transfer;
                world.setLiquidMass(x, y - 1, z, type, static_cast<uint8_t>(belowMass + transfer));
                enqueue(world, x, y - 1, z, true);
                if (y + 1 < LiquidStorage::HEIGHT && world.getLiquid(x, y + 1, z) == type)
                    enqueue(world, x, y + 1, z, true);
            }
        }
    }

    if (mass <= 0) {
        world.setLiquidMass(x, y, z, LiquidType::None, 0);
        return moved;
    }

    // 2. Horizontal equalization (PhysEx-style integer leveling).
    static constexpr int kDirs4[4][2] = {
        { 1, 0}, {-1, 0}, { 0, 1}, { 0,-1}
    };

    for (int d = 0; d < 4 && mass > 0; ++d) {
        const int nx = x + kDirs4[d][0];
        const int nz = z + kDirs4[d][1];
        if (world.isSolid(nx, y, nz))
            continue;

        const LiquidType nbType = world.getLiquid(nx, y, nz);
        if (nbType != LiquidType::None && nbType != type)
            continue;

        const int nbMass = (nbType == type) ? world.getLiquidMass(nx, y, nz) : 0;
        const int diff = mass - nbMass;

        bool canDrop = false;
        if (diff == 1 && nbMass == 0 && y > 0 && !world.isSolid(nx, y - 1, nz)) {
            const LiquidType underNb = world.getLiquid(nx, y - 1, nz);
            canDrop = (underNb == LiquidType::None ||
                       (underNb == type && world.getLiquidMass(nx, y - 1, nz) < kFull));
        }

        if (diff < 2 && !canDrop)
            continue;

        const int want = canDrop ? 1 : std::max(1, diff / 2);
        const int transfer = std::min({want, mass, kFull - nbMass});
        if (transfer <= 0)
            continue;

        mass -= transfer;
        moved += transfer;
        world.setLiquidMass(nx, y, nz, type, static_cast<uint8_t>(nbMass + transfer));

        const bool strong = (transfer >= 2);
        enqueue(world, nx, y, nz, strong);
        if (strong) {
            for (const auto &w : kDirs4)
                enqueue(world, x + w[0], y, z + w[1], true);
            if (y + 1 < LiquidStorage::HEIGHT && world.getLiquid(x, y + 1, z) == type)
                enqueue(world, x, y + 1, z, true);
        }
    }

    world.setLiquidMass(x, y, z, mass > 0 ? type : LiquidType::None,
                        static_cast<uint8_t>(mass));

    if (mass > 0 && moved > 0) {
        outKeepActive = true;
    } else if (mass > 0) {
        // Put settled cell into cooldown blacklist (PhysEx pattern).
        blacklist_[cellKey(x, y, z)] = tickNumber_ + kBlacklistCooldownTicks;
    }

    return moved;
}

void LiquidDynamics::stepOnce(World &world) {
    ++tickNumber_;
    if ((tickNumber_ & 63u) == 0u && !blacklist_.empty()) {
        for (auto it = blacklist_.begin(); it != blacklist_.end();) {
            if (static_cast<int32_t>(it->second - tickNumber_) <= 0)
                it = blacklist_.erase(it);
            else
                ++it;
        }
    }

    if (activeQueue_.empty()) {
        diag_.lastStepFlux = 0.0;
        diag_.activeCells = 0;
        return;
    }

    workingQueue_.swap(activeQueue_);
    activeQueue_.clear();

    const size_t total = workingQueue_.size();
    const size_t limit = std::min<size_t>(total, kMaxCellsPerTick);
    int stepMass = 0;

    for (size_t i = 0; i < limit; ++i) {
        const Cell c = workingQueue_[i];
        activeSet_.erase(c.key);
        --activeCount_;

        bool keepActive = false;
        stepMass += processCell(world, c.x, c.y, c.z, keepActive);
        if (keepActive)
            enqueue(world, c.x, c.y, c.z, false);
    }

    for (size_t i = limit; i < total; ++i)
        activeQueue_.push_back(workingQueue_[i]);

    workingQueue_.clear();
    diag_.lastStepFlux = static_cast<double>(stepMass) / LiquidStorage::kFullMass;
    diag_.activeCells = activeCount_;
}

void LiquidDynamics::update(World &world, float dt) {
    if (activeCount_ == 0) {
        accum_ = 0.0f;
        return;
    }
    if (dt > 0.0f)
        accum_ = std::min(accum_ + dt, kMaxDtAccum);
    if (accum_ < kTickInterval)
        return;
    accum_ -= kTickInterval;

    stepOnce(world);
}
