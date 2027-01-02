#pragma once

#include "LiquidType.h"
#include "WaterCell.h"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class World;

// Lightweight, PhysEx-inspired integer-mass liquid simulation.
//
// Design
// ------
// - Integer mass units (0..16 per voxel) -> ZERO floating-point drift.
// - Static lakes pay 0 bytes of velocity/pressure/temperature overhead.
// - Strict per-tick task budget (kMaxCellsPerTick = 64 at 20 TPS).
// - Per-cell cooldown blacklist prevents settled cells from ping-pong waking.
// - Both Water and Lava share the same solver (Lava ticks slower for viscosity).
class LiquidDynamics {
public:
    LiquidDynamics();

    void reset();

    // Terrain & liquid event hooks.
    void notifyBlockChanged(World &world, int x, int y, int z);
    void notifyLiquidChanged(World &world, int x, int y, int z);
    void wakeNeighborhood(World &world, int x, int y, int z, int radius = 1);

    // Push displaced integer mass into nearby connected non-solid cells.
    // Returns the mass actually displaced.
    uint8_t displaceLiquid(World &world, int x, int y, int z,
                           LiquidType type, uint8_t mass);

    // Explicit drainage boundary cells.
    void setDrainCell(int x, int y, int z, bool enabled);
    bool isDrainCell(int x, int y, int z) const;

    // Advance by frame dt (fixed 20 TPS, at most 1 tick per frame).
    void update(World &world, float dt);

    // Execute exactly one fixed simulation tick (deterministic tests).
    void stepOnce(World &world);

    // Conservation diagnostics (tracked in integer mass, exposed as voxel volume).
    const WaterDiagnostics &diagnostics() const { return diag_; }
    void recordInjectedVolume(double vol);
    void recordDrainedVolume(double vol);
    void syncCurrentVolume(World &world);

    size_t pendingCount() const { return activeCount_; }

private:
    struct Cell {
        int      x = 0;
        int      y = 0;
        int      z = 0;
        uint64_t key = 0;
    };

    class FlatKeySet {
    public:
        static constexpr size_t   kCapacity = 8192;
        static constexpr size_t   kMask     = kCapacity - 1;
        static constexpr uint64_t kEmpty    = 0;
        static constexpr uint64_t kTomb     = 1;

        FlatKeySet() : slots_(kCapacity, kEmpty) {}

        void clear() {
            slots_.assign(kCapacity, kEmpty);
            count_ = 0;
        }
        bool insert(uint64_t key);
        void erase(uint64_t key);

    private:
        std::vector<uint64_t> slots_;
        size_t count_ = 0;

        static uint64_t sanitize(uint64_t key) { return (key < 2) ? (key + 2) : key; }
        static size_t hash(uint64_t key) {
            key ^= key >> 33;
            key *= 0xff51afd7ed558ccdULL;
            key ^= key >> 33;
            return static_cast<size_t>(key) & kMask;
        }
    };

    static constexpr float    kTickInterval           = 1.0f / 20.0f; // 20 TPS
    static constexpr float    kMaxDtAccum             = 0.10f;
    static constexpr int      kMaxCellsPerTick        = 64;   // PhysEx TASK_LIMIT
    static constexpr size_t   kMaxActiveCells         = 2048;
    static constexpr uint32_t kBlacklistCooldownTicks = 12;   // ~0.6s cooldown

    std::vector<Cell> activeQueue_;
    std::vector<Cell> workingQueue_;
    FlatKeySet        activeSet_;
    size_t            activeCount_ = 0;
    uint32_t          tickNumber_  = 0;
    float             accum_       = 0.0f;

    std::unordered_map<uint64_t, uint32_t> blacklist_;
    std::unordered_set<uint64_t>           drainCells_;
    WaterDiagnostics                       diag_;

    static uint64_t cellKey(int x, int y, int z);
    void clearBlacklistNear(int x, int y, int z, int radius);
    void enqueue(World &world, int x, int y, int z, bool ignoreBlacklist = false);
    int  processCell(World &world, int x, int y, int z, bool &outKeepActive);
};
