#pragma once

#include "LiquidType.h"

#include <array>
#include <cstdint>
#include <vector>

class World;

// Overhauled zero-allocation, fixed-tick liquid simulation (v2).
//
// Why this is much faster than v1:
// 1. Fixed 20 TPS accumulator — runs on steady ticks instead of every render
//    frame (zero wasted CPU at high FPS).
// 2. Fixed timing wheel (64 tick slots) — O(1) schedule & pop, replacing
//    std::priority_queue.
// 3. Flat open-addressing key set — zero per-cell heap allocations, replacing
//    std::unordered_set<uint64_t>.
// 4. Hard per-tick event budget — keeps worst-case frame time flat even when
//    a large dam or cave wall is breached.
class LiquidDynamics {
public:
    LiquidDynamics();

    void reset();

    // Called by World when blocks or liquids change.
    void notifyBlockChanged(World &world, int x, int y, int z);
    void notifyLiquidChanged(World &world, int x, int y, int z);

    // Advance simulation by real elapsed frame time (dt in seconds).
    void update(World &world, float dt);

    size_t pendingCount() const { return pendingCount_; }

private:
    struct Cell {
        int      x = 0;
        int      y = 0;
        int      z = 0;
        uint64_t key = 0;
    };

    // Fixed power-of-2 open-addressing set (zero heap allocations after init).
    class FlatKeySet {
    public:
        static constexpr size_t kCapacity = 8192; // power of 2
        static constexpr size_t kMask     = kCapacity - 1;
        static constexpr uint64_t kEmpty  = 0;
        static constexpr uint64_t kTomb   = 1;

        FlatKeySet() = default;

        void clear() {
            slots_.assign(kCapacity, kEmpty);
            count_ = 0;
        }

        bool insert(uint64_t key);
        void erase(uint64_t key);
        size_t size() const { return count_; }

    private:
        std::vector<uint64_t> slots_{kCapacity, kEmpty};
        size_t count_ = 0;

        static uint64_t sanitize(uint64_t key) {
            // Reserve 0 (empty) and 1 (tombstone).
            return (key < 2) ? (key + 2) : key;
        }
        static size_t hash(uint64_t key) {
            key ^= key >> 33;
            key *= 0xff51afd7ed558ccdULL;
            key ^= key >> 33;
            return static_cast<size_t>(key) & kMask;
        }
    };

    static constexpr float  kTickInterval     = 1.0f / 20.0f; // 20 TPS
    static constexpr float  kMaxDtAccum       = 0.10f;        // clamp stalls
    static constexpr int    kWheelSlots       = 64;           // up to 3.2s delay
    static constexpr int    kWheelMask        = kWheelSlots - 1;
    static constexpr int    kMaxEventsPerTick = 64;
    static constexpr size_t kMaxPending       = 4096;

    std::array<std::vector<Cell>, kWheelSlots> wheel_;
    std::vector<Cell> overflow_;
    FlatKeySet pending_;
    size_t     pendingCount_ = 0;
    uint32_t   currentTick_  = 0;
    float      accum_        = 0.0f;

    static uint64_t cellKey(int x, int y, int z);
    static int      delayToTicks(double seconds);

    void schedule(World &world, int x, int y, int z, double delaySeconds);
    void scheduleNeighborhood(World &world, int x, int y, int z, double delaySeconds);

    void process(World &world, int x, int y, int z);

    int  columnHeight(World &world, int x, int y, int z, LiquidType type) const;
    bool retainedBelow(World &world, int x, int y, int z,
                       LiquidType type, int count) const;
};
