#pragma once

#include "LiquidType.h"
#include "../../core/Setting.h"

#include <cstdint>
#include <memory>
#include <shared_mutex>

// Ultra-compact, thread-safe sparse vertical run storage (PhysEx-inspired).
//
// Memory footprint
// ----------------
// - Dry chunks (majority of the world): null unique_ptr (8 bytes + mutex).
// - Wet chunks: Run is ONLY 6 bytes (bottomY, topY, type, mass[1..16]).
//   Zero per-cell velocity/pressure/temperature bloat for static lakes.
// - kMaxRunsPerColumn = 8 -> ~12.8 KB per wet chunk (10x smaller than float cells).
// - Integer mass units (0..16) guarantee exact conservation and clean greedy meshing.
class LiquidStorage {
public:
    static constexpr int SIZE   = 16;
    static constexpr int HEIGHT = Setting::worldHeight;
    static constexpr int kMaxRunsPerColumn = 8;
    static constexpr uint8_t kFullMass = 16;

    struct Run {
        uint16_t bottomY = 0;
        uint16_t topY    = 0;
        uint8_t  type    = 0; // LiquidType
        uint8_t  mass    = kFullMass; // 1..16 (16 = full voxel)
    };

    struct Column {
        uint8_t runCount = 0;
        Run     runs[kMaxRunsPerColumn]{};
    };

    LiquidStorage() = default;
    ~LiquidStorage() = default;

    // Non-copyable, non-movable (owns shared_mutex; Chunk is held via shared_ptr).
    LiquidStorage(const LiquidStorage &) = delete;
    LiquidStorage &operator=(const LiquidStorage &) = delete;
    LiquidStorage(LiquidStorage &&) = delete;
    LiquidStorage &operator=(LiquidStorage &&) = delete;

    void reset();
    void clearColumn(int x, int z);

    // ── Queries (shared lock) ─────────────────────────────────────────────
    LiquidType get(int x, int y, int z) const;
    uint8_t    getMass(int x, int y, int z) const; // 0 = empty, 1..16 = mass
    float      getVolume(int x, int y, int z) const;
    uint8_t    getLevel(int x, int y, int z) const; // legacy 0..7 tier

    // ── Mutations (exclusive lock) ────────────────────────────────────────
    void set(int x, int y, int z, LiquidType type);
    void setMass(int x, int y, int z, LiquidType type, uint8_t mass);
    void setVolume(int x, int y, int z, LiquidType type, float volume);
    void setWithLevel(int x, int y, int z, LiquidType type, uint8_t level);

    // Terrain placement helper: fills with full mass (16). No infinite source blocks.
    void setSource(int x, int y, int z, LiquidType type);
    bool isSource(int x, int y, int z) const;

    // fillRun() fills a Y span with full mass (16).
    void fillRun(int x, int z, int bottomY, int topY, LiquidType type,
                 bool /*markTerrain*/ = false);

    // ── Metadata & diagnostics (shared lock) ──────────────────────────────
    int      runCount(int x, int z) const;
    Column   column(int x, int z)   const;
    bool     hasAny()               const;
    int      minY()                 const;
    int      maxY()                 const;
    uint64_t totalMass()            const;
    double   totalVolume()          const;

private:
    struct Data {
        Column columns[SIZE][SIZE]{};
        int    totalRuns = 0;
        int    minY      = HEIGHT;
        int    maxY      = -1;
    };

    mutable std::shared_mutex mutex_;
    std::unique_ptr<Data>     data_;

    static bool validColumn(int x, int z) {
        return x >= 0 && x < SIZE && z >= 0 && z < SIZE;
    }

    Data      &ensureDataUnlocked();
    void       updateBoundsAfterWriteUnlocked(int bottomY, int topY);
    const Run *findRunUnlocked(int x, int y, int z) const;
    void       setMassUnlocked(int x, int y, int z, LiquidType type, uint8_t mass);
};
